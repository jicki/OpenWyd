package dbsrv

import (
	"context"
	"errors"
	"net"
	"strings"
	"testing"
	"time"

	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/savefmt"
	"openwyd/server-go/internal/store"
)

type failingWriteConn struct {
	net.Conn
	writeErr error
}

func (f *failingWriteConn) Write([]byte) (int, error) { return 0, f.writeErr }
func (f *failingWriteConn) Close() error              { return nil }
func (f *failingWriteConn) LocalAddr() net.Addr       { return &net.TCPAddr{} }
func (f *failingWriteConn) RemoteAddr() net.Addr      { return &net.TCPAddr{} }
func (f *failingWriteConn) SetDeadline(time.Time) error      { return nil }
func (f *failingWriteConn) SetReadDeadline(time.Time) error  { return nil }
func (f *failingWriteConn) SetWriteDeadline(time.Time) error { return nil }

type rollbackStubStore struct {
	Store
	account *savefmt.AccountFile
	locked  bool
}

func (r *rollbackStubStore) GetAccountByUsername(_ context.Context, username string) (*store.AccountRecord, error) {
	if !strings.EqualFold(username, r.account.Info.AccountName) {
		return nil, store.ErrNotFound
	}
	return &store.AccountRecord{ID: 1, Username: r.account.Info.AccountName}, nil
}

func (r *rollbackStubStore) VerifyAndUpgradePassword(_ context.Context, _, plain string) (bool, error) {
	return plain == r.account.Info.AccountPass, nil
}

func (r *rollbackStubStore) AcquireLoginLock(_ context.Context, _ string, _ int) (bool, error) {
	if r.locked {
		return false, nil
	}
	r.locked = true
	return true, nil
}

func (r *rollbackStubStore) ReleaseLoginLock(_ context.Context, _ string) error {
	r.locked = false
	return nil
}

func (r *rollbackStubStore) RecordFunnelEvent(_ context.Context, _ store.FunnelEvent) error {
	return nil
}

func (r *rollbackStubStore) LoadAccountSnapshot(_ context.Context, _ string) (*savefmt.AccountFile, error) {
	cp := *r.account
	return &cp, nil
}

func TestHandleDBAccountLoginSendFailureRollsBackLockAndSession(t *testing.T) {
	st := &rollbackStubStore{
		account: &savefmt.AccountFile{
			Info: protocol.AccountInfo{
				AccountName: "ROLLBACK",
				AccountPass: "pw",
			},
		},
	}
	srv := NewServer(st, Config{})
	gc := &gameConn{
		id:   1,
		conn: &failingWriteConn{writeErr: errors.New("broken pipe")},
	}

	loginRaw, err := protocol.EncodeAccountLogin(protocol.AccountLoginPacket{
		Header:          protocol.Header{Type: protocol.OpDBAccountLogin, ID: 9},
		AccountName:     "ROLLBACK",
		AccountPassword: "pw",
	})
	if err != nil {
		t.Fatalf("EncodeAccountLogin: %v", err)
	}

	err = srv.handleDBAccountLogin(context.Background(), gc, loginRaw)
	if err == nil {
		t.Fatalf("expected send failure error, got nil")
	}
	if st.locked {
		t.Fatalf("expected login lock to be rolled back on send failure")
	}
	if sess := srv.getSession(gc.id, 9); sess != nil {
		t.Fatalf("expected session to be removed on send failure, got %+v", sess)
	}
	srv.mu.RLock()
	_, existsByAcc := srv.byAccount["ROLLBACK"]
	srv.mu.RUnlock()
	if existsByAcc {
		t.Fatalf("expected byAccount entry to be removed on send failure")
	}
}
