package dbsrv

import (
	"context"
	"crypto/subtle"
	"encoding/binary"
	"errors"
	"strings"
	"time"
	"unicode/utf8"

	"openwyd/server-go/internal/migrate"
	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/savefmt"
	"openwyd/server-go/internal/store"
)

const (
	maxAccountNameLen = protocol.AccountNameLength - 1 // 15 (NUL-safe)
	maxCharNameLen    = protocol.NameLength - 1        // 15 (NUL-safe)
	maxPasswordLen    = protocol.AccountPassLength - 1 // 11 (NUL-safe)
)

func (s *Server) dispatchPacket(ctx context.Context, gc *gameConn, raw []byte) {
	start := time.Now()
	hdr, err := protocol.DecodeHeader(raw)
	if err != nil {
		s.RecordPacketMetric("invalid", "error", time.Since(start).Seconds())
		s.logger.Printf("[dbsrv] conn=%d decode header: %v", gc.id, err)
		return
	}

	status := "ok"
	defer func() {
		s.RecordPacketMetric(formatOpcode(hdr.Type), status, time.Since(start).Seconds())
	}()

	var handleErr error
	switch hdr.Type {
	case protocol.OpDBAccountLogin:
		handleErr = s.handleDBAccountLogin(ctx, gc, raw)
	case protocol.OpDBCreateCharacter:
		handleErr = s.handleDBCreateCharacter(ctx, gc, raw)
	case protocol.OpDBDeleteCharacter:
		handleErr = s.handleDBDeleteCharacter(ctx, gc, raw)
	case protocol.OpDBCharacterLogin:
		handleErr = s.handleDBCharacterLogin(ctx, gc, raw)
	case protocol.OpDBSaveMob:
		handleErr = s.handleDBSaveMob(ctx, gc, raw)
	case protocol.OpSavingQuit:
		handleErr = s.handleSavingQuit(ctx, gc, raw)
	case protocol.OpDBNoNeedSave:
		handleErr = s.handleDBNoNeedSave(ctx, gc, hdr)
	case protocol.OpAccountSecure:
		handleErr = s.handleAccountSecure(ctx, gc, raw)
	case protocol.OpGuildInfo:
		handleErr = s.handleGuildInfo(ctx, gc, raw)
	case protocol.OpGuildAlly:
		handleErr = s.handleGuildAlly(ctx, gc, raw)
	case protocol.OpWar:
		handleErr = s.handleWar(ctx, gc, raw)
	case protocol.OpGuildZoneReport:
		handleErr = s.handleGuildZoneReport(gc, raw)
	case protocol.OpUpdateExpRanking:
		handleErr = s.handleUpdateExpRanking(ctx, gc, raw)
	default:
		status = "unknown"
		return
	}

	if handleErr != nil {
		status = "error"
		s.logger.Printf("[dbsrv] conn=%d opcode=0x%04x id=%d error: %v", gc.id, hdr.Type, hdr.ID, handleErr)
	}
}

func (s *Server) handleDBAccountLogin(ctx context.Context, gc *gameConn, raw []byte) error {
	pkt, err := protocol.DecodeDBAccountLogin(raw)
	if err != nil {
		return err
	}

	accName := strings.ToUpper(strings.TrimSpace(pkt.AccountName))
	password := truncateNULSafe(pkt.AccountPassword, maxPasswordLen)

	if accName == "" || len(accName) > maxAccountNameLen || migrate.IsReservedWindowsName(accName) {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBAccountLoginFailAccount, ID: pkt.Header.ID}))
	}

	accRec, err := s.store.GetAccountByUsername(ctx, accName)
	if errors.Is(err, store.ErrNotFound) && s.cfg.PublicDemo && isOpenWydPublicDemoAccount(accName) {
		demoAcc := &savefmt.AccountFile{
			Info: protocol.AccountInfo{
				AccountName: accName,
				AccountPass: password,
			},
		}
		if saveErr := s.store.SaveAccountSnapshot(ctx, demoAcc); saveErr != nil {
			_ = gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBAccountLoginFailAccount, ID: pkt.Header.ID}))
			return saveErr
		}
		accRec, err = s.store.GetAccountByUsername(ctx, accName)
	}
	if errors.Is(err, store.ErrNotFound) {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBAccountLoginFailAccount, ID: pkt.Header.ID}))
	}
	if err != nil {
		_ = gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBAccountLoginFailAccount, ID: pkt.Header.ID}))
		return err
	}

	if accRec.IsBlocked || isAccountDateBlocked(accRec.Year, accRec.YearDay, time.Now()) {
		return gc.sendRaw(protocol.EncodeStandardParm(protocol.Header{Type: protocol.OpDBAccountLoginFailBlock, ID: pkt.Header.ID}, 0))
	}

	ok, err := s.store.VerifyAndUpgradePassword(ctx, accName, password)
	if err != nil {
		_ = gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBAccountLoginFailPass, ID: pkt.Header.ID}))
		return err
	}
	if !ok {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBAccountLoginFailPass, ID: pkt.Header.ID}))
	}

	key := sessionKey{connID: gc.id, clientID: pkt.Header.ID}
	s.mu.RLock()
	existingKey, alreadyInMem := s.byAccount[accName]
	s.mu.RUnlock()
	if alreadyInMem && existingKey == key {
		return nil
	}

	acquired, err := s.store.AcquireLoginLock(ctx, accName, gc.id)
	if err != nil {
		_ = gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBAccountLoginFailAccount, ID: pkt.Header.ID}))
		return err
	}
	if !acquired {
		if pkt.DBNeedSave == 0 {
			return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBAlreadyPlaying, ID: pkt.Header.ID}))
		}
		if err := gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBStillPlaying, ID: pkt.Header.ID})); err != nil {
			return err
		}
		if alreadyInMem {
			s.mu.RLock()
			otherConn := s.conns[existingKey.connID]
			s.mu.RUnlock()
			if otherConn != nil {
				_ = otherConn.sendRaw(protocol.EncodeDBSavingQuit(protocol.DBSavingQuitPacket{
					Header:      protocol.Header{Type: protocol.OpDBSavingQuit, ID: existingKey.clientID},
					AccountName: accName,
					Mode:        0,
				}))
			}
		}
		return nil
	}

	accFile, err := s.store.LoadAccountSnapshot(ctx, accName)
	if err != nil {
		_ = s.store.ReleaseLoginLock(ctx, accName)
		_ = gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBAccountLoginFailAccount, ID: pkt.Header.ID}))
		return err
	}
	accFile.Info.AccountName = accName
	if accFile.Coin < 0 {
		accFile.Coin = 0
	}

	securePass := -1
	if isOpenWydPublicDemoAccount(accName) || strings.TrimSpace(accFile.Info.NumericToken) == "" {
		securePass = 1
	}

	var mac [4]uint32
	for i := 0; i < 4; i++ {
		mac[i] = uint32(pkt.AdapterName[i])
	}

	sess := &activeSession{
		connID:     gc.id,
		clientID:   pkt.Header.ID,
		account:    accFile,
		slot:       -1,
		securePass: securePass,
		mac:        mac,
	}

	var prevAccountToRelease string
	s.mu.Lock()
	if prev, hadPrev := s.sessions[key]; hadPrev {
		prevAcc := prev.account.Info.AccountName
		s.removeSessionLocked(key, prevAcc)
		if !strings.EqualFold(prevAcc, accName) {
			prevAccountToRelease = prevAcc
		}
	}
	s.sessions[key] = sess
	s.byAccount[accName] = key
	s.activeSessions.Set(float64(len(s.sessions)))
	macCount := 0
	for _, other := range s.sessions {
		if other.mac == mac {
			macCount++
		}
	}
	s.mu.Unlock()

	if prevAccountToRelease != "" {
		if relErr := s.store.ReleaseLoginLock(ctx, prevAccountToRelease); relErr != nil && !errors.Is(relErr, store.ErrNotFound) {
			s.logger.Printf("[dbsrv] release previous lock %q on clientID reuse: %v", prevAccountToRelease, relErr)
		}
	}

	var cnf protocol.DBCNFAccountLoginPacket
	cnf.Header = protocol.Header{Type: protocol.OpDBCNFAccountLogin, ID: pkt.Header.ID}
	cnf.AccountName = accName
	cnf.SelChar = buildSelChar(accFile)
	copy(cnf.Cargo[:protocol.MaxCargo], accFile.Cargo[:])
	cnf.Coin = accFile.Coin
	cnf.SSN1 = accFile.Info.SSN1
	cnf.SSN2 = accFile.Info.SSN2

	respRaw, err := protocol.EncodeDBCNFAccountLogin(cnf)
	if err != nil {
		s.mu.Lock()
		s.removeSessionLocked(key, accName)
		s.mu.Unlock()
		_ = s.store.ReleaseLoginLock(ctx, accName)
		return err
	}
	if err := gc.sendRaw(respRaw); err != nil {
		s.mu.Lock()
		s.removeSessionLocked(key, accName)
		s.mu.Unlock()
		_ = s.store.ReleaseLoginLock(ctx, accName)
		return err
	}

	if macCount <= 1 {
		s.broadcastRaw(protocol.EncodeDBCheckPrimaryAccount(protocol.DBCheckPrimaryAccountPacket{
			Header:      protocol.Header{Type: protocol.OpDBCheckPrimaryAccount, ID: 0},
			AccountName: accName,
			Mac:         mac,
		}))
	}
	if accRec != nil && accRec.ID > 0 {
		accID := accRec.ID
		_ = s.store.RecordFunnelEvent(ctx, store.FunnelEvent{
			AccountID: &accID,
			EventName: "account_login",
			Payload:   map[string]any{"account": accName},
		})
	}
	return nil
}

func (s *Server) handleDBCreateCharacter(ctx context.Context, gc *gameConn, raw []byte) error {
	pkt, err := protocol.DecodeDBCreateCharacter(raw)
	if err != nil {
		return err
	}

	sess := s.getSession(gc.id, pkt.Header.ID)
	if sess == nil {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBNewCharacterFail, ID: pkt.Header.ID}))
	}
	if sess.securePass == -1 {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBNewCharacterFail, ID: pkt.Header.ID}))
	}

	slot := int(pkt.Slot)
	cls := int(pkt.MobClass)
	if slot < 0 || slot >= protocol.MobPerAccount || cls < 0 || cls >= 5 {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBNewCharacterFail, ID: pkt.Header.ID}))
	}

	mobName := truncateNULSafe(strings.TrimSpace(pkt.MobName), maxCharNameLen)
	if !isValidCharName(mobName) {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBNewCharacterFail, ID: pkt.Header.ID}))
	}

	s.mu.Lock()
	occupied := strings.TrimSpace(sess.account.Char[slot].MobName) != ""
	s.mu.Unlock()
	if occupied {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBNewCharacterFail, ID: pkt.Header.ID}))
	}

	if _, err := s.store.GetCharacterByName(ctx, mobName); err == nil {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBNewCharacterFail, ID: pkt.Header.ID}))
	} else if !errors.Is(err, store.ErrNotFound) {
		_ = gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBNewCharacterFail, ID: pkt.Header.ID}))
		return err
	}

	s.mu.Lock()
	oldMob := sess.account.Char[slot]
	oldShort := sess.account.ShortSkill[slot]
	oldAffect := sess.account.Affect[slot]
	oldExtra := sess.account.MobExtra[slot]

	newMob := baseMobForClass(cls)
	newMob.MobName = mobName
	sess.account.Char[slot] = newMob
	sess.account.Affect[slot] = [protocol.MaxAffect]protocol.Affect{}
	for i := range sess.account.ShortSkill[slot] {
		sess.account.ShortSkill[slot][i] = 0xFF
	}
	sess.account.MobExtra[slot] = [protocol.MobExtraSize]byte{}
	sess.account.MobExtra[slot][0] = 2 // MORTAL

	snapClone := cloneAccountFile(sess.account)
	s.mu.Unlock()

	if err := s.store.SaveAccountSnapshot(ctx, snapClone); err != nil {
		s.mu.Lock()
		sess.account.Char[slot] = oldMob
		sess.account.ShortSkill[slot] = oldShort
		sess.account.Affect[slot] = oldAffect
		sess.account.MobExtra[slot] = oldExtra
		s.mu.Unlock()
		_ = gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBNewCharacterFail, ID: pkt.Header.ID}))
		return err
	}

	respRaw, err := protocol.EncodeDBCNFSelChar(protocol.DBCNFSelCharPacket{
		Header:  protocol.Header{Type: protocol.OpDBCNFNewCharacter, ID: pkt.Header.ID},
		SelChar: buildSelChar(snapClone),
	})
	if err != nil {
		return err
	}
	if err := gc.sendRaw(respRaw); err != nil {
		return err
	}
	_ = s.store.RecordFunnelEvent(ctx, store.FunnelEvent{
		EventName: "character_created",
		Payload:   map[string]any{"account": snapClone.Info.AccountName, "name": mobName, "class_id": cls, "slot": slot},
	})
	return nil
}

func (s *Server) handleDBDeleteCharacter(ctx context.Context, gc *gameConn, raw []byte) error {
	pkt, err := protocol.DecodeDBDeleteCharacter(raw)
	if err != nil {
		return err
	}

	sess := s.getSession(gc.id, pkt.Header.ID)
	if sess == nil || sess.securePass == -1 {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBDeleteCharacterFail, ID: pkt.Header.ID}))
	}

	slot := int(pkt.Slot)
	if slot < 0 || slot >= protocol.MobPerAccount {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBDeleteCharacterFail, ID: pkt.Header.ID}))
	}

	s.mu.RLock()
	accName := sess.account.Info.AccountName
	s.mu.RUnlock()

	ok, err := s.store.VerifyAndUpgradePassword(ctx, accName, truncateNULSafe(pkt.Password, maxPasswordLen))
	if err != nil || !ok {
		_ = gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBDeleteCharacterFail, ID: pkt.Header.ID}))
		return err
	}

	s.mu.Lock()
	oldMob := sess.account.Char[slot]
	oldShort := sess.account.ShortSkill[slot]
	oldAffect := sess.account.Affect[slot]
	oldExtra := sess.account.MobExtra[slot]

	sess.account.Char[slot] = protocol.Mob{}
	sess.account.ShortSkill[slot] = [protocol.ShortSkillLength]byte{}
	sess.account.Affect[slot] = [protocol.MaxAffect]protocol.Affect{}
	sess.account.MobExtra[slot] = [protocol.MobExtraSize]byte{}
	snapClone := cloneAccountFile(sess.account)
	s.mu.Unlock()

	if err := s.store.SaveAccountSnapshot(ctx, snapClone); err != nil {
		s.mu.Lock()
		sess.account.Char[slot] = oldMob
		sess.account.ShortSkill[slot] = oldShort
		sess.account.Affect[slot] = oldAffect
		sess.account.MobExtra[slot] = oldExtra
		s.mu.Unlock()
		_ = gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBDeleteCharacterFail, ID: pkt.Header.ID}))
		return err
	}

	respRaw, err := protocol.EncodeDBCNFSelChar(protocol.DBCNFSelCharPacket{
		Header:  protocol.Header{Type: protocol.OpDBCNFDeleteCharacter, ID: pkt.Header.ID},
		SelChar: buildSelChar(snapClone),
	})
	if err != nil {
		return err
	}
	return gc.sendRaw(respRaw)
}

func (s *Server) handleDBCharacterLogin(ctx context.Context, gc *gameConn, raw []byte) error {
	pkt, err := protocol.DecodeDBCharacterLogin(raw)
	if err != nil {
		return err
	}

	sess := s.getSession(gc.id, pkt.Header.ID)
	if sess == nil || sess.securePass == -1 {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBCharacterLoginFail, ID: pkt.Header.ID}))
	}

	slot := int(pkt.Slot)
	if slot < 0 || slot >= protocol.MobPerAccount {
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBCharacterLoginFail, ID: pkt.Header.ID}))
	}

	s.mu.Lock()
	mob := sess.account.Char[slot]
	if strings.TrimSpace(mob.MobName) == "" {
		s.mu.Unlock()
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBCharacterLoginFail, ID: pkt.Header.ID}))
	}
	sess.slot = slot
	shortSkill := sess.account.ShortSkill[slot]
	affects := sess.account.Affect[slot]
	mobExtra := sess.account.MobExtra[slot]
	s.mu.Unlock()

	classMaster := binary.LittleEndian.Uint16(mobExtra[0:2])
	if classMaster < 1 || classMaster > 5 {
		classMaster = 2 // MORTAL fallback for legacy/zeroed MobExtra
	}
	citizen := mobExtra[2]
	mortalFace := uint8(binary.LittleEndian.Uint16(mobExtra[14:16]))
	if mortalFace == 0 {
		mortalFace = uint8(mob.Equip[0].Index)
	}

	respPkt := protocol.DBCNFCharacterLoginPacket{
		Header:     protocol.Header{Type: protocol.OpDBCNFCharacterLogin, ID: pkt.Header.ID},
		PosX:       int16(mob.SPX),
		PosY:       int16(mob.SPY),
		Mob:        mob,
		Slot:       uint16(slot),
		ClientID:   pkt.Header.ID,
		ShortSkill: shortSkill,
		Affect:     affects,
	}
	respPkt.SetExt2WydeExtra(uint8(classMaster), citizen, mortalFace)

	respRaw, err := protocol.EncodeDBCNFCharacterLogin(respPkt)
	if err != nil {
		return err
	}
	if err := gc.sendRaw(respRaw); err != nil {
		return err
	}
	_ = s.store.RecordFunnelEvent(ctx, store.FunnelEvent{
		EventName: "enter_world",
		Payload:   map[string]any{"name": mob.MobName, "slot": slot, "class_id": mob.Class, "class_master": classMaster},
	})
	return nil
}

func (s *Server) handleDBSaveMob(ctx context.Context, gc *gameConn, raw []byte) error {
	pkt, err := protocol.DecodeDBSaveMob(raw)
	if err != nil {
		return err
	}

	sess := s.getSession(gc.id, pkt.Header.ID)
	if sess == nil {
		return nil
	}

	s.mu.Lock()
	slot := sess.slot
	if slot < 0 || slot >= protocol.MobPerAccount {
		s.mu.Unlock()
		return nil
	}
	sess.account.Char[slot] = pkt.Mob
	sess.account.Char[slot].MobName = truncateNULSafe(pkt.Mob.MobName, maxCharNameLen)
	sess.account.Cargo = pkt.Cargo
	sess.account.Coin = pkt.Coin
	sess.account.ShortSkill[slot] = pkt.ShortSkill
	sess.account.MobExtra[slot] = pkt.Extra
	sess.account.Affect[slot] = pkt.Affect
	sess.account.Donate = pkt.Donate
	sess.account.VemProEternal = pkt.VemProEternal
	sess.account.PartyPassword = pkt.PartyPassword
	sess.account.QuestDiaria.IndexQuest = pkt.QuestDiaria.IndexQuest
	sess.account.QuestDiaria.LastTimeQuest = pkt.QuestDiaria.LastTimeQuest
	sess.account.QuestDiaria.MobCount1 = pkt.QuestDiaria.MobCount1
	sess.account.QuestDiaria.MobCount2 = pkt.QuestDiaria.MobCount2
	sess.account.QuestDiaria.MobCount3 = pkt.QuestDiaria.MobCount3
	snapClone := cloneAccountFile(sess.account)
	s.mu.Unlock()

	return s.store.SaveAccountSnapshot(ctx, snapClone)
}

func (s *Server) handleSavingQuit(ctx context.Context, gc *gameConn, raw []byte) error {
	pkt, err := protocol.DecodeSavingQuit(raw)
	if err != nil {
		return err
	}

	key := sessionKey{connID: gc.id, clientID: pkt.Header.ID}
	sess := s.getSession(gc.id, pkt.Header.ID)
	if sess == nil {
		return nil
	}

	s.mu.Lock()
	accName := sess.account.Info.AccountName
	slot := sess.slot
	if !strings.EqualFold(strings.TrimSpace(pkt.AccountName), accName) || slot < 0 || slot >= protocol.MobPerAccount || slot != int(pkt.Slot) {
		s.removeSessionLocked(key, accName)
		s.mu.Unlock()
		_ = s.store.ReleaseLoginLock(ctx, accName)
		return nil
	}

	sess.account.ReceivedItem = pkt.IsNewbieRe == 1
	sess.account.Char[slot] = pkt.Mob
	sess.account.Char[slot].MobName = truncateNULSafe(pkt.Mob.MobName, maxCharNameLen)
	sess.account.Cargo = pkt.Cargo
	sess.account.ShortSkill[slot] = pkt.ShortSkill
	sess.account.MobExtra[slot] = pkt.Extra
	sess.account.Affect[slot] = pkt.Affect
	sess.account.Coin = pkt.Coin
	sess.account.Donate = pkt.Donate
	sess.account.VemProEternal = pkt.VemProEternal
	sess.account.PartyPassword = pkt.PartyPassword
	sess.account.QuestDiaria.IndexQuest = pkt.QuestDiaria.IndexQuest
	sess.account.QuestDiaria.LastTimeQuest = pkt.QuestDiaria.LastTimeQuest
	sess.account.QuestDiaria.MobCount1 = pkt.QuestDiaria.MobCount1
	sess.account.QuestDiaria.MobCount2 = pkt.QuestDiaria.MobCount2
	sess.account.QuestDiaria.MobCount3 = pkt.QuestDiaria.MobCount3
	sess.account.BlockPass = truncateNULSafe(pkt.BlockPass, maxAccountNameLen)
	sess.account.IsBlocked = pkt.IsBlocked
	snapClone := cloneAccountFile(sess.account)
	s.removeSessionLocked(key, accName)
	s.mu.Unlock()

	saveErr := s.store.SaveAccountSnapshot(ctx, snapClone)
	if relErr := s.store.ReleaseLoginLock(ctx, accName); relErr != nil && !errors.Is(relErr, store.ErrNotFound) {
		s.logger.Printf("[dbsrv] release lock %q on SavingQuit: %v", accName, relErr)
	}
	if err := gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpDBCNFAccountLogOut, ID: pkt.Header.ID})); err != nil {
		return err
	}
	return saveErr
}

func (s *Server) handleDBNoNeedSave(ctx context.Context, gc *gameConn, hdr protocol.Header) error {
	key := sessionKey{connID: gc.id, clientID: hdr.ID}
	s.mu.Lock()
	sess, ok := s.sessions[key]
	if !ok {
		s.mu.Unlock()
		return nil
	}
	accName := sess.account.Info.AccountName
	s.removeSessionLocked(key, accName)
	s.mu.Unlock()

	if err := s.store.ReleaseLoginLock(ctx, accName); err != nil && !errors.Is(err, store.ErrNotFound) {
		return err
	}
	return nil
}

func (s *Server) handleAccountSecure(ctx context.Context, gc *gameConn, raw []byte) error {
	pkt, err := protocol.DecodeAccountSecure(raw)
	if err != nil {
		return err
	}
	sess := s.getSession(gc.id, pkt.Header.ID)
	if sess == nil {
		return nil
	}

	s.mu.Lock()
	accName := sess.account.Info.AccountName
	curToken := sess.account.Info.NumericToken
	secure := sess.securePass
	s.mu.Unlock()

	if pkt.ChangeNumeric != 0 && secure == -1 {
		return nil
	}

	// Initial numeric token definition (CFileDB checks NumericToken[0] == -1 / 0xFF or empty).
	if curToken == "" || curToken[0] == 0xFF {
		if strings.TrimSpace(pkt.NumericToken) == "" {
			return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpAccountSecureFail, ID: pkt.Header.ID}))
		}
		hashedToken, err := s.store.UpdateNumericTokenHash(ctx, accName, pkt.NumericToken)
		if err != nil {
			_ = gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpAccountSecureFail, ID: pkt.Header.ID}))
			return err
		}
		s.mu.Lock()
		sess.account.Info.NumericToken = hashedToken
		sess.securePass = 1
		s.mu.Unlock()
		if err := gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpAccountSecure, ID: pkt.Header.ID})); err != nil {
			return err
		}
		return gc.sendRaw(protocol.EncodeDBClientMessage(protocol.DBClientMessagePacket{
			Header: protocol.Header{Type: protocol.OpDBClientMessage, ID: pkt.Header.ID},
			String: "二级密码设置成功。",
		}))
	}

	if pkt.ChangeNumeric == 0 && secure == -1 && verifyNumericToken(curToken, pkt.NumericToken) {
		s.mu.Lock()
		sess.securePass = 1
		s.mu.Unlock()
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpAccountSecure, ID: pkt.Header.ID}))
	}

	if pkt.ChangeNumeric == 1 && secure == 1 {
		if strings.TrimSpace(pkt.NumericToken) == "" {
			return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpAccountSecureFail, ID: pkt.Header.ID}))
		}
		hashedToken, err := s.store.UpdateNumericTokenHash(ctx, accName, pkt.NumericToken)
		if err != nil {
			_ = gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpAccountSecureFail, ID: pkt.Header.ID}))
			return err
		}
		s.mu.Lock()
		sess.account.Info.NumericToken = hashedToken
		s.mu.Unlock()
		return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpAccountSecure, ID: pkt.Header.ID}))
	}

	s.mu.Lock()
	sess.securePass = -1
	s.mu.Unlock()
	return gc.sendRaw(protocol.EncodeStandard(protocol.Header{Type: protocol.OpAccountSecureFail, ID: pkt.Header.ID}))
}

func (s *Server) handleGuildInfo(ctx context.Context, _ *gameConn, raw []byte) error {
	pkt, err := protocol.DecodeGuildInfo(raw)
	if err != nil {
		return err
	}
	if pkt.Guild <= 0 || pkt.Guild >= savefmt.GuildInfoTableCount {
		return nil
	}
	gid := uint16(pkt.Guild)

	s.mu.Lock()
	s.guildInfo[gid] = pkt.GuildInfo
	s.mu.Unlock()

	entry := savefmt.GuildInfoEntry{
		GuildID:       gid,
		Fame:          pkt.GuildInfo.Fame,
		SubLeaderName: pkt.GuildInfo.SubLeaderName,
		Clan:          pkt.GuildInfo.Clan,
		Citizen:       pkt.GuildInfo.Citizen,
		Sub1:          pkt.GuildInfo.Sub1,
		Sub2:          pkt.GuildInfo.Sub2,
		Sub3:          pkt.GuildInfo.Sub3,
		Nivel:         pkt.GuildInfo.Nivel,
	}
	if err := s.store.UpsertGuild(ctx, entry, ""); err != nil {
		return err
	}

	bcastRaw, err := protocol.EncodeGuildInfo(protocol.GuildInfoPacket{
		Header:    protocol.Header{Type: protocol.OpGuildInfo, ID: 0},
		Guild:     pkt.Guild,
		GuildInfo: pkt.GuildInfo,
	})
	if err != nil {
		return err
	}
	s.broadcastRaw(bcastRaw)
	return nil
}

func (s *Server) handleGuildAlly(ctx context.Context, _ *gameConn, raw []byte) error {
	pkt, err := protocol.DecodeStandardParm2(raw)
	if err != nil {
		return err
	}
	if pkt.Parm1 <= 0 || pkt.Parm1 >= savefmt.GuildInfoTableCount {
		return nil
	}
	gid := uint16(pkt.Parm1)
	ally := uint16(pkt.Parm2)

	s.mu.Lock()
	s.guildAlly[gid] = ally
	s.mu.Unlock()

	if err := s.store.UpsertGuildRelation(ctx, gid, ally, "ally", nil); err != nil {
		return err
	}
	s.broadcastRaw(protocol.EncodeStandardParm2(protocol.Header{Type: protocol.OpGuildAlly, ID: 0}, pkt.Parm1, pkt.Parm2))
	return nil
}

func (s *Server) handleWar(ctx context.Context, _ *gameConn, raw []byte) error {
	pkt, err := protocol.DecodeStandardParm2(raw)
	if err != nil {
		return err
	}
	if pkt.Parm1 <= 0 || pkt.Parm1 >= savefmt.GuildInfoTableCount {
		return nil
	}
	gid := uint16(pkt.Parm1)
	target := uint16(pkt.Parm2)

	s.mu.Lock()
	s.guildWar[gid] = target
	s.mu.Unlock()

	if err := s.store.UpsertGuildRelation(ctx, gid, target, "war", nil); err != nil {
		return err
	}
	s.broadcastRaw(protocol.EncodeStandardParm2(protocol.Header{Type: protocol.OpWar, ID: 0}, pkt.Parm1, pkt.Parm2))
	return nil
}

func (s *Server) handleGuildZoneReport(gc *gameConn, raw []byte) error {
	pkt, err := protocol.DecodeGuildZoneReport(raw)
	if err != nil {
		return err
	}
	srvIdx := gc.id % protocol.MaxServer
	s.mu.Lock()
	s.chargedGuild[srvIdx] = pkt.Guild
	report := s.chargedGuild
	s.mu.Unlock()

	s.broadcastRaw(protocol.EncodeGuildReport(protocol.GuildReportPacket{
		Header:           protocol.Header{Type: protocol.OpGuildReport, ID: 0},
		ChargedGuildList: report,
	}))
	return nil
}

func (s *Server) handleUpdateExpRanking(ctx context.Context, gc *gameConn, raw []byte) error {
	pkt, err := protocol.DecodeUpdateExpRanking(raw)
	if err != nil {
		return err
	}
	name := strings.TrimSpace(pkt.RankInfo.Name)
	if name == "" {
		return nil
	}
	var charID *int64
	if ch, err := s.store.GetCharacterByName(ctx, name); err == nil && ch != nil {
		id := ch.ID
		charID = &id
	}
	return s.store.UpsertRanking(ctx, store.RankingEntry{
		Category:      "exp",
		ServerID:      gc.id % protocol.MaxServer,
		CharacterID:   charID,
		CharacterName: name,
		ClassID:       int16(pkt.RankInfo.Class),
		Level:         int16(pkt.RankInfo.Level),
		Score:         pkt.RankInfo.Value,
	})
}

func (s *Server) getSession(connID int, clientID uint16) *activeSession {
	s.mu.RLock()
	defer s.mu.RUnlock()
	return s.sessions[sessionKey{connID: connID, clientID: clientID}]
}

func (s *Server) removeSessionLocked(key sessionKey, accName string) {
	delete(s.sessions, key)
	if cur, ok := s.byAccount[accName]; ok && cur == key {
		delete(s.byAccount, accName)
	}
	s.activeSessions.Set(float64(len(s.sessions)))
}

func buildSelChar(acc *savefmt.AccountFile) protocol.SelChar {
	var sc protocol.SelChar
	for i := 0; i < protocol.MobPerAccount; i++ {
		mob := acc.Char[i]
		sc.SPX[i] = mob.SPX
		sc.SPY[i] = mob.SPY
		sc.MobName[i] = truncateNULSafe(mob.MobName, maxCharNameLen)
		sc.Score[i] = mob.BaseScore
		sc.Equip[i] = mob.Equip
		sc.Guild[i] = mob.Guild
		sc.Coin[i] = mob.Coin
		sc.Exp[i] = mob.Exp
	}
	return sc
}

func verifyNumericToken(stored, candidate string) bool {
	if store.IsArgon2idHash(stored) {
		ok, err := store.VerifyPasswordArgon2id(stored, candidate)
		return err == nil && ok
	}
	return subtle.ConstantTimeCompare([]byte(stored), []byte(candidate)) == 1
}

func cloneAccountFile(acc *savefmt.AccountFile) *savefmt.AccountFile {
	raw, err := acc.MarshalBinary()
	if err != nil {
		cp := *acc
		return &cp
	}
	cloned, err := savefmt.ParseAccountFile(raw)
	if err != nil {
		cp := *acc
		return &cp
	}
	if store.IsArgon2idHash(acc.Info.NumericToken) {
		cloned.Info.NumericToken = acc.Info.NumericToken
	}
	return cloned
}

func truncateNULSafe(s string, maxBytes int) string {
	if idx := strings.IndexByte(s, 0); idx >= 0 {
		s = s[:idx]
	}
	if len(s) <= maxBytes {
		return s
	}
	if utf8.ValidString(s) {
		end := 0
		for i := range s {
			if i > maxBytes {
				break
			}
			end = i
		}
		return s[:end]
	}
	return s[:maxBytes]
}

// isOpenWydPublicDemoAccount mirrors IsOpenWydPublicDemoAccount in CFileDB.cpp:41-62.
func isOpenWydPublicDemoAccount(acc string) bool {
	if len(acc) < 8 || len(acc) > maxAccountNameLen {
		return false
	}
	if !strings.HasPrefix(acc, "DEMO") {
		return false
	}
	for i := 4; i < len(acc); i++ {
		c := acc[i]
		if !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
			return false
		}
	}
	return true
}

func isAccountDateBlocked(year, yearDay int32, now time.Time) bool {
	if year == 0 || yearDay == 0 {
		return false
	}
	tmYear := int32(now.Year() - 1900)
	tmYDay := int32(now.YearDay() - 1)
	return year > tmYear || (year == tmYear && yearDay >= tmYDay)
}

func isValidCharName(name string) bool {
	if name == "" || len(name) > maxCharNameLen {
		return false
	}
	if migrate.IsReservedWindowsName(name) {
		return false
	}
	upper := strings.ToUpper(name)
	switch upper {
	case "KING", "KINGDOM", "GRITAR", "RELO":
		return false
	}
	for i := 0; i+1 < len(name); i++ {
		if name[i] == 0xED && name[i+1] == 0xED {
			return false
		}
	}
	return true
}

// baseMobForClass returns the starter Mortal character template matching
// Servidor/Data/DBSrv/Config/baseMob.json for classes 0..3 (TK, FM, BM, HT).
func baseMobForClass(cls int) protocol.Mob {
	mob := protocol.Mob{
		Class:    int8(cls),
		SPX:      2096,
		SPY:      2096,
		Critical: -1,
		SaveMana: -1,
		SkillBar: [4]int8{-1, -1, -1, -1},
		Resist:   [4]int8{-11, -11, -11, -11},
	}
	switch cls {
	case 0: // TK
		mob.BaseScore = protocol.Score{Level: 0, Ac: 4, Damage: 5, AttackRun: 82, MaxHp: 80, MaxMp: 45, Hp: 80, Mp: 45, Str: 8, Int: 4, Dex: 7, Con: 6}
		mob.Equip[0].Index = 1
		mob.Equip[1].Index = 1103
		mob.Equip[2].Index = 1115
		mob.Equip[3].Index = 1127
		mob.Equip[4].Index = 1139
		mob.Equip[5].Index = 1151
		mob.Equip[6].Index = 861
	case 1: // FM
		mob.BaseScore = protocol.Score{Level: 0, Ac: 4, Damage: 6, AttackRun: 82, MaxHp: 60, MaxMp: 65, Hp: 60, Mp: 65, Str: 5, Int: 10, Dex: 5, Con: 5}
		mob.Equip[0].Index = 11
		mob.Equip[1].Index = 1253
		mob.Equip[2].Index = 1265
		mob.Equip[3].Index = 1277
		mob.Equip[4].Index = 1289
		mob.Equip[5].Index = 1301
		mob.Equip[6].Index = 816
	case 2: // BM
		mob.BaseScore = protocol.Score{Level: 0, Ac: 4, Damage: 5, AttackRun: 82, MaxHp: 70, MaxMp: 55, Hp: 70, Mp: 55, Str: 6, Int: 6, Dex: 9, Con: 5}
		mob.Equip[0].Index = 21
		mob.Equip[1].Index = 1403
		mob.Equip[2].Index = 1406
		mob.Equip[3].Index = 1409
		mob.Equip[4].Index = 1412
		mob.Equip[5].Index = 1415
		mob.Equip[6].Index = 861
	case 3: // HT
		mob.BaseScore = protocol.Score{Level: 0, Ac: 4, Damage: 9, AttackRun: 82, MaxHp: 70, MaxMp: 55, Hp: 70, Mp: 55, Str: 8, Int: 9, Dex: 13, Con: 6}
		mob.Equip[0].Index = 31
		mob.Equip[1].Index = 1553
		mob.Equip[2].Index = 1556
		mob.Equip[3].Index = 1559
		mob.Equip[4].Index = 1562
		mob.Equip[5].Index = 1565
		mob.Equip[6].Index = 816
	case 4: // WR (WYD M 5th class Warrior)
		mob.BaseScore = protocol.Score{Level: 0, Ac: 6, Damage: 7, AttackRun: 82, MaxHp: 95, MaxMp: 35, Hp: 95, Mp: 35, Str: 10, Int: 3, Dex: 6, Con: 8}
		mob.Equip[0].Index = 45
		mob.Equip[1].Index = 1103
		mob.Equip[2].Index = 1115
		mob.Equip[3].Index = 1127
		mob.Equip[4].Index = 1139
		mob.Equip[5].Index = 1151
		mob.Equip[6].Index = 861
	}
	mob.CurrentScore = mob.BaseScore
	return mob
}
