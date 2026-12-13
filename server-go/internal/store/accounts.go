package store

import (
	"context"
	"crypto/rand"
	"crypto/subtle"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
	"strconv"
	"strings"
	"time"

	"github.com/jackc/pgx/v5"
	"golang.org/x/crypto/argon2"

	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/savefmt"
)

const (
	argon2Time    uint32 = 1
	argon2Memory  uint32 = 64 * 1024 // 64 MiB
	argon2Threads uint8  = 4
	argon2KeyLen  uint32 = 32
	argon2SaltLen        = 16

	// Byte offset and length of STRUCT_ACCOUNTINFO::AccountPass inside STRUCT_ACCOUNTFILE.
	rawAccountPassOffset = 16
	rawAccountPassEnd    = 28

	// Byte offset and length of STRUCT_ACCOUNTINFO::NumericToken inside STRUCT_ACCOUNTFILE.
	rawNumericTokenOffset = 202
	rawNumericTokenEnd    = 208

	// Precomputed dummy Argon2id hash (m=65536, t=1, p=4, 16-byte salt, 32-byte key)
	// used to equalize failure latency when ChangePassword receives an unknown username.
	dummyArgon2idHash = "$argon2id$v=19$m=65536,t=1,p=4$AAAAAAAAAAAAAAAAAAAAAA$AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
)

// AccountRecord represents normalized account metadata stored in PostgreSQL.
type AccountRecord struct {
	ID               int64
	Username         string
	PasswordHash     string
	PasswordIsLegacy bool
	NumericTokenHash string
	RealName         string
	SSN1             int32
	SSN2             int32
	Email            string
	Telephone        string
	Address          string
	Year             int32
	YearDay          int32
	StorageCoin      int64
	DonateBalance    int32
	IsBlocked        bool
	ReceivedItem     bool
	LockedByServerID *int
	LockedAt         *time.Time
	CreatedAt        time.Time
	UpdatedAt        time.Time
}

// IsArgon2idHash reports whether s is encoded in Argon2id PHC string format.
func IsArgon2idHash(s string) bool {
	return strings.HasPrefix(s, "$argon2id$")
}

// HashPassword computes a salted Argon2id PHC string for plain.
func HashPassword(plain string) (string, error) {
	salt := make([]byte, argon2SaltLen)
	if _, err := rand.Read(salt); err != nil {
		return "", fmt.Errorf("store: generate argon2 salt: %w", err)
	}
	hash := argon2.IDKey([]byte(plain), salt, argon2Time, argon2Memory, argon2Threads, argon2KeyLen)
	b64Salt := base64.RawStdEncoding.EncodeToString(salt)
	b64Hash := base64.RawStdEncoding.EncodeToString(hash)
	return fmt.Sprintf("$argon2id$v=%d$m=%d,t=%d,p=%d$%s$%s",
		argon2.Version, argon2Memory, argon2Time, argon2Threads, b64Salt, b64Hash), nil
}

// VerifyArgon2idHash verifies plain against an Argon2id PHC-encoded hash using
// constant-time comparison.
func VerifyArgon2idHash(encoded, plain string) (bool, error) {
	parts := strings.Split(encoded, "$")
	if len(parts) != 6 || parts[1] != "argon2id" {
		return false, fmt.Errorf("%w: invalid argon2id hash format", ErrInvalidArgument)
	}

	var version int
	if _, err := fmt.Sscanf(parts[2], "v=%d", &version); err != nil || version != argon2.Version {
		return false, fmt.Errorf("%w: unsupported argon2 version", ErrInvalidArgument)
	}

	var memory, iterations uint32
	var threads uint8
	for _, kv := range strings.Split(parts[3], ",") {
		pair := strings.SplitN(kv, "=", 2)
		if len(pair) != 2 {
			return false, fmt.Errorf("%w: malformed argon2 params", ErrInvalidArgument)
		}
		val, err := strconv.ParseUint(pair[1], 10, 32)
		if err != nil {
			return false, fmt.Errorf("%w: malformed argon2 param %q", ErrInvalidArgument, kv)
		}
		switch pair[0] {
		case "m":
			memory = uint32(val)
		case "t":
			iterations = uint32(val)
		case "p":
			threads = uint8(val)
		}
	}
	if memory == 0 || iterations == 0 || threads == 0 {
		return false, fmt.Errorf("%w: incomplete argon2 params", ErrInvalidArgument)
	}

	salt, err := base64.RawStdEncoding.DecodeString(parts[4])
	if err != nil {
		return false, fmt.Errorf("%w: decode argon2 salt: %v", ErrInvalidArgument, err)
	}
	expectedHash, err := base64.RawStdEncoding.DecodeString(parts[5])
	if err != nil {
		return false, fmt.Errorf("%w: decode argon2 hash: %v", ErrInvalidArgument, err)
	}
	if len(salt) == 0 || len(expectedHash) == 0 {
		return false, fmt.Errorf("%w: empty argon2 salt or hash", ErrInvalidArgument)
	}

	derived := argon2.IDKey([]byte(plain), salt, iterations, memory, threads, uint32(len(expectedHash)))
	return subtle.ConstantTimeCompare(derived, expectedHash) == 1, nil
}

// HashPasswordArgon2id computes a salted Argon2id PHC string for plain.
func HashPasswordArgon2id(plain string) (string, error) {
	return HashPassword(plain)
}

// VerifyPasswordArgon2id verifies plain against an Argon2id PHC-encoded hash using
// constant-time comparison.
func VerifyPasswordArgon2id(encoded, plain string) (bool, error) {
	return VerifyArgon2idHash(encoded, plain)
}

// RegisterAccount creates a new account with an Argon2id password hash and optional
// Argon2id secondary/numeric password hash. Returns ErrAccountExists on duplicate username.
func (r *Repository) RegisterAccount(ctx context.Context, username, password, numericPassword string) (int64, error) {
	username = strings.TrimSpace(username)
	if username == "" {
		return 0, fmt.Errorf("%w: empty username", ErrInvalidArgument)
	}
	if password == "" {
		return 0, fmt.Errorf("%w: empty password", ErrInvalidArgument)
	}

	pwHash, err := HashPasswordArgon2id(password)
	if err != nil {
		return 0, err
	}

	var numericHash string
	if numericPassword != "" {
		numericHash, err = HashPasswordArgon2id(numericPassword)
		if err != nil {
			return 0, err
		}
	}

	var id int64
	err = r.pool.QueryRow(ctx, `
		INSERT INTO accounts (username, password_hash, password_is_legacy, numeric_token_hash)
		VALUES ($1, $2, FALSE, $3)
		RETURNING id
	`, username, pwHash, numericHash).Scan(&id)
	if err != nil {
		if isUniqueViolation(err) {
			return 0, fmt.Errorf("%w: account %q", ErrAccountExists, username)
		}
		return 0, fmt.Errorf("store: register account %q: %w", username, err)
	}
	return id, nil
}

// UpdateNumericTokenHash hashes numericPassword with Argon2id outside any DB transaction
// and atomically updates accounts.numeric_token_hash while scrubbing any plaintext numeric
// bytes from raw_compat_blob. Returns the newly stored Argon2id hash.
func (r *Repository) UpdateNumericTokenHash(ctx context.Context, username, numericPassword string) (string, error) {
	username = strings.TrimSpace(username)
	if username == "" {
		return "", fmt.Errorf("%w: empty username", ErrInvalidArgument)
	}
	if numericPassword == "" {
		return "", fmt.Errorf("%w: empty numeric password", ErrInvalidArgument)
	}
	if r == nil || r.pool == nil {
		return "", fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}

	numericHash, err := HashPasswordArgon2id(numericPassword)
	if err != nil {
		return "", err
	}

	err = r.withTx(ctx, func(tx pgx.Tx) error {
		var id int64
		var rawBlob []byte
		err := tx.QueryRow(ctx, `
			SELECT id, raw_compat_blob
			FROM accounts
			WHERE LOWER(username) = LOWER($1)
			FOR UPDATE
		`, username).Scan(&id, &rawBlob)
		if errors.Is(err, pgx.ErrNoRows) {
			return ErrNotFound
		}
		if err != nil {
			return fmt.Errorf("store: lock account %q for numeric token update: %w", username, err)
		}

		if len(rawBlob) == savefmt.AccountFileSize {
			scrubbed := make([]byte, len(rawBlob))
			copy(scrubbed, rawBlob)
			clear(scrubbed[rawNumericTokenOffset:rawNumericTokenEnd])
			rawBlob = scrubbed
		}

		if _, err := tx.Exec(ctx, `
			UPDATE accounts
			SET numeric_token_hash = $2,
			    raw_compat_blob = $3,
			    updated_at = NOW()
			WHERE id = $1
		`, id, numericHash, rawBlob); err != nil {
			return fmt.Errorf("store: update numeric token hash for %q: %w", username, err)
		}
		return nil
	})
	if err != nil {
		return "", err
	}
	return numericHash, nil
}

// ChangePassword verifies oldPassword and atomically replaces the account's password_hash
// with a new Argon2id hash (and optionally updates numeric_token_hash when numericPassword != "").
// Argon2id verification and hashing run outside DB transactions to avoid holding row locks
// during CPU/memory-intensive KDF work, and unknown accounts run a dummy Argon2id check to
// equalize failure latency. Returns ErrInvalidCredentials on unknown account, wrong oldPassword,
// or concurrent password modification race.
func (r *Repository) ChangePassword(ctx context.Context, username, oldPassword, newPassword, numericPassword string) error {
	username = strings.TrimSpace(username)
	if username == "" {
		return fmt.Errorf("%w: empty username", ErrInvalidArgument)
	}
	if oldPassword == "" || newPassword == "" {
		return fmt.Errorf("%w: old and new passwords are required", ErrInvalidArgument)
	}
	if r == nil || r.pool == nil {
		return fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}

	// Step 1: Read stored hash without holding a transaction/row lock.
	var id int64
	var storedHash string
	var isLegacy bool
	err := r.pool.QueryRow(ctx, `
		SELECT id, password_hash, password_is_legacy
		FROM accounts
		WHERE LOWER(username) = LOWER($1)
	`, username).Scan(&id, &storedHash, &isLegacy)
	if errors.Is(err, pgx.ErrNoRows) {
		// Equalize failure timing with a full Argon2id derivation.
		_, _ = VerifyPasswordArgon2id(dummyArgon2idHash, oldPassword)
		return ErrInvalidCredentials
	}
	if err != nil {
		return fmt.Errorf("store: query account %q for password change: %w", username, err)
	}

	// Step 2: Verify oldPassword and compute new Argon2id hash(es) outside any DB transaction.
	var matched bool
	if !isLegacy && IsArgon2idHash(storedHash) {
		matched, err = VerifyPasswordArgon2id(storedHash, oldPassword)
		if err != nil {
			return err
		}
	} else {
		_, _ = VerifyPasswordArgon2id(dummyArgon2idHash, oldPassword)
		matched = subtle.ConstantTimeCompare([]byte(storedHash), []byte(oldPassword)) == 1
	}
	if !matched {
		return ErrInvalidCredentials
	}

	newHash, err := HashPasswordArgon2id(newPassword)
	if err != nil {
		return err
	}

	var newNumericHash string
	if numericPassword != "" {
		newNumericHash, err = HashPasswordArgon2id(numericPassword)
		if err != nil {
			return err
		}
	}

	// Step 3: Short atomic CAS update guarding against concurrent password changes.
	return r.withTx(ctx, func(tx pgx.Tx) error {
		var rawBlob []byte
		err := tx.QueryRow(ctx, `
			SELECT raw_compat_blob
			FROM accounts
			WHERE id = $1 AND password_hash = $2
			FOR UPDATE
		`, id, storedHash).Scan(&rawBlob)
		if errors.Is(err, pgx.ErrNoRows) {
			return ErrInvalidCredentials
		}
		if err != nil {
			return fmt.Errorf("store: lock account %q for password update: %w", username, err)
		}

		if len(rawBlob) == savefmt.AccountFileSize {
			scrubbed := make([]byte, len(rawBlob))
			copy(scrubbed, rawBlob)
			clear(scrubbed[rawAccountPassOffset:rawAccountPassEnd])
			if newNumericHash != "" {
				clear(scrubbed[rawNumericTokenOffset:rawNumericTokenEnd])
			}
			rawBlob = scrubbed
		}

		tag, err := tx.Exec(ctx, `
			UPDATE accounts
			SET password_hash = $2,
			    password_is_legacy = FALSE,
			    raw_compat_blob = $3,
			    numeric_token_hash = CASE WHEN $4 <> '' THEN $4 ELSE numeric_token_hash END,
			    updated_at = NOW()
			WHERE id = $1 AND password_hash = $5
		`, id, newHash, rawBlob, newNumericHash, storedHash)
		if err != nil {
			return fmt.Errorf("store: update password hash for %q: %w", username, err)
		}
		if tag.RowsAffected() == 0 {
			return ErrInvalidCredentials
		}
		return nil
	})
}

// GetAccountByUsername fetches normalized account metadata case-insensitively.
func (r *Repository) GetAccountByUsername(ctx context.Context, username string) (*AccountRecord, error) {
	if strings.TrimSpace(username) == "" {
		return nil, fmt.Errorf("%w: empty username", ErrInvalidArgument)
	}
	var rec AccountRecord
	err := r.pool.QueryRow(ctx, `
		SELECT id, username, password_hash, password_is_legacy, numeric_token_hash,
		       real_name, ssn1, ssn2, email, telephone, address, year, year_day,
		       storage_coin, donate_balance, is_blocked, received_item,
		       locked_by_server_id, locked_at, created_at, updated_at
		FROM accounts
		WHERE LOWER(username) = LOWER($1)
	`, username).Scan(
		&rec.ID, &rec.Username, &rec.PasswordHash, &rec.PasswordIsLegacy, &rec.NumericTokenHash,
		&rec.RealName, &rec.SSN1, &rec.SSN2, &rec.Email, &rec.Telephone, &rec.Address, &rec.Year, &rec.YearDay,
		&rec.StorageCoin, &rec.DonateBalance, &rec.IsBlocked, &rec.ReceivedItem,
		&rec.LockedByServerID, &rec.LockedAt, &rec.CreatedAt, &rec.UpdatedAt,
	)
	if errors.Is(err, pgx.ErrNoRows) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("store: get account %q: %w", username, err)
	}
	return &rec, nil
}

// ListAccountUsernames returns all account usernames ordered by id.
func (r *Repository) ListAccountUsernames(ctx context.Context) ([]string, error) {
	rows, err := r.pool.Query(ctx, `SELECT username FROM accounts ORDER BY id ASC`)
	if err != nil {
		return nil, fmt.Errorf("store: list account usernames: %w", err)
	}
	defer rows.Close()

	var names []string
	for rows.Next() {
		var u string
		if err := rows.Scan(&u); err != nil {
			return nil, fmt.Errorf("store: scan account username: %w", err)
		}
		names = append(names, u)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("store: iterate account usernames: %w", err)
	}
	return names, nil
}

// AcquireLoginLock atomically acquires the single-session login lock for username
// on behalf of serverID using row-level locking (SELECT ... FOR UPDATE).
// Returns (true, nil) if this caller acquired the lock, (false, nil) if another
// session already holds it, or (false, ErrNotFound) if the account does not exist.
func (r *Repository) AcquireLoginLock(ctx context.Context, username string, serverID int) (bool, error) {
	if strings.TrimSpace(username) == "" {
		return false, fmt.Errorf("%w: empty username", ErrInvalidArgument)
	}
	var acquired bool
	err := r.withTx(ctx, func(tx pgx.Tx) error {
		var id int64
		var lockedBy *int
		err := tx.QueryRow(ctx, `
			SELECT id, locked_by_server_id
			FROM accounts
			WHERE LOWER(username) = LOWER($1)
			FOR UPDATE
		`, username).Scan(&id, &lockedBy)
		if errors.Is(err, pgx.ErrNoRows) {
			return ErrNotFound
		}
		if err != nil {
			return fmt.Errorf("store: lock account row %q: %w", username, err)
		}
		if lockedBy != nil {
			acquired = false
			return nil
		}
		if _, err := tx.Exec(ctx, `
			UPDATE accounts
			SET locked_by_server_id = $2,
			    locked_at = NOW(),
			    updated_at = NOW()
			WHERE id = $1
		`, id, serverID); err != nil {
			return fmt.Errorf("store: set login lock for %q: %w", username, err)
		}
		acquired = true
		return nil
	})
	if err != nil {
		return false, err
	}
	return acquired, nil
}

// ReleaseLoginLock releases any active login lock held on username.
func (r *Repository) ReleaseLoginLock(ctx context.Context, username string) error {
	if strings.TrimSpace(username) == "" {
		return fmt.Errorf("%w: empty username", ErrInvalidArgument)
	}
	tag, err := r.pool.Exec(ctx, `
		UPDATE accounts
		SET locked_by_server_id = NULL,
		    locked_at = NULL,
		    updated_at = NOW()
		WHERE LOWER(username) = LOWER($1)
	`, username)
	if err != nil {
		return fmt.Errorf("store: release login lock for %q: %w", username, err)
	}
	if tag.RowsAffected() == 0 {
		return ErrNotFound
	}
	return nil
}

// VerifyAndUpgradePassword verifies plain against the stored credential for username.
// If the account still holds a legacy CFileDB plaintext password, a successful
// verification transparently upgrades it to Argon2id and scrubs the plaintext
// password bytes from raw_compat_blob within the same ACID transaction.
func (r *Repository) VerifyAndUpgradePassword(ctx context.Context, username, plain string) (bool, error) {
	if strings.TrimSpace(username) == "" {
		return false, fmt.Errorf("%w: empty username", ErrInvalidArgument)
	}
	var verified bool
	err := r.withTx(ctx, func(tx pgx.Tx) error {
		var id int64
		var storedHash string
		var isLegacy bool
		var rawBlob []byte

		err := tx.QueryRow(ctx, `
			SELECT id, password_hash, password_is_legacy, raw_compat_blob
			FROM accounts
			WHERE LOWER(username) = LOWER($1)
			FOR UPDATE
		`, username).Scan(&id, &storedHash, &isLegacy, &rawBlob)
		if errors.Is(err, pgx.ErrNoRows) {
			return ErrNotFound
		}
		if err != nil {
			return fmt.Errorf("store: query password for %q: %w", username, err)
		}

		if !isLegacy && IsArgon2idHash(storedHash) {
			ok, err := VerifyArgon2idHash(storedHash, plain)
			if err != nil {
				return err
			}
			verified = ok
			return nil
		}

		// Legacy plaintext verification using constant-time comparison.
		if subtle.ConstantTimeCompare([]byte(storedHash), []byte(plain)) != 1 {
			verified = false
			return nil
		}

		newHash, err := HashPassword(plain)
		if err != nil {
			return err
		}
		if len(rawBlob) == savefmt.AccountFileSize {
			scrubbed := make([]byte, len(rawBlob))
			copy(scrubbed, rawBlob)
			clear(scrubbed[rawAccountPassOffset:rawAccountPassEnd])
			rawBlob = scrubbed
		}

		if _, err := tx.Exec(ctx, `
			UPDATE accounts
			SET password_hash = $2,
			    password_is_legacy = FALSE,
			    raw_compat_blob = $3,
			    updated_at = NOW()
			WHERE id = $1
		`, id, newHash, rawBlob); err != nil {
			return fmt.Errorf("store: upgrade password hash for %q: %w", username, err)
		}
		verified = true
		return nil
	})
	if err != nil {
		return false, err
	}
	return verified, nil
}

func itemHasNonZeroBytes(it protocol.Item) bool {
	return it.Index != 0 ||
		it.Effects[0].Effect != 0 || it.Effects[0].Value != 0 ||
		it.Effects[1].Effect != 0 || it.Effects[1].Value != 0 ||
		it.Effects[2].Effect != 0 || it.Effects[2].Value != 0
}

func affectHasNonZeroBytes(a protocol.Affect) bool {
	return a.Type != 0 || a.Value != 0 || a.Level != 0 || a.Time != 0
}

// SaveAccountSnapshot persists a full 8,792-byte savefmt.AccountFile into the
// normalized relational tables (accounts, characters, character_items,
// character_affects) plus raw_compat_blob within a single ACID transaction.
//
// If the account has already upgraded its password to Argon2id, SaveAccountSnapshot
// preserves the Argon2id hash and scrubs plaintext bytes from raw_compat_blob so
// subsequent saves never downgrade password security.
func (r *Repository) SaveAccountSnapshot(ctx context.Context, acc *savefmt.AccountFile) error {
	if acc == nil {
		return fmt.Errorf("%w: nil account file", ErrInvalidArgument)
	}
	username := strings.TrimSpace(acc.Info.AccountName)
	if username == "" {
		return fmt.Errorf("%w: empty account username", ErrInvalidArgument)
	}

	rawBlob, err := acc.MarshalBinary()
	if err != nil {
		return fmt.Errorf("store: marshal account snapshot: %w", err)
	}

	pwHash := acc.Info.AccountPass
	pwIsLegacy := !IsArgon2idHash(pwHash)

	return r.withTx(ctx, func(tx pgx.Tx) error {
		// Check whether an existing account already upgraded to Argon2id so we never
		// leak plaintext back into raw_compat_blob on subsequent saves.
		var existingLegacy bool
		var existingNumericHash string
		err := tx.QueryRow(ctx, `
			SELECT password_is_legacy, numeric_token_hash
			FROM accounts
			WHERE LOWER(username) = LOWER($1)
			FOR UPDATE
		`, username).Scan(&existingLegacy, &existingNumericHash)
		if err != nil && !errors.Is(err, pgx.ErrNoRows) {
			return fmt.Errorf("store: check existing account %q: %w", username, err)
		}
		needScrubPass := (err == nil && !existingLegacy) || !pwIsLegacy
		needScrubNumeric := (err == nil && IsArgon2idHash(existingNumericHash)) || IsArgon2idHash(acc.Info.NumericToken)
		if (needScrubPass || needScrubNumeric) && len(rawBlob) == savefmt.AccountFileSize {
			scrubbed := make([]byte, len(rawBlob))
			copy(scrubbed, rawBlob)
			if needScrubPass {
				clear(scrubbed[rawAccountPassOffset:rawAccountPassEnd])
			}
			if needScrubNumeric {
				clear(scrubbed[rawNumericTokenOffset:rawNumericTokenEnd])
			}
			rawBlob = scrubbed
		}

		var accountID int64
		err = tx.QueryRow(ctx, `
			INSERT INTO accounts (
				username, password_hash, password_is_legacy, numeric_token_hash,
				real_name, ssn1, ssn2, email, telephone, address, year, year_day,
				storage_coin, donate_balance, is_blocked, received_item, raw_compat_blob
			) VALUES (
				$1, $2, $3, $4,
				$5, $6, $7, $8, $9, $10, $11, $12,
				$13, $14, $15, $16, $17
			)
			ON CONFLICT (LOWER(username)) DO UPDATE SET
				password_hash = CASE
					WHEN accounts.password_is_legacy = FALSE THEN accounts.password_hash
					WHEN EXCLUDED.password_hash <> '' THEN EXCLUDED.password_hash
					ELSE accounts.password_hash
				END,
				password_is_legacy = CASE
					WHEN accounts.password_is_legacy = FALSE THEN FALSE
					ELSE EXCLUDED.password_is_legacy
				END,
				numeric_token_hash = CASE
					WHEN accounts.numeric_token_hash LIKE '$argon2id$%' THEN accounts.numeric_token_hash
					WHEN EXCLUDED.numeric_token_hash <> '' THEN EXCLUDED.numeric_token_hash
					ELSE accounts.numeric_token_hash
				END,
				real_name          = EXCLUDED.real_name,
				ssn1               = EXCLUDED.ssn1,
				ssn2               = EXCLUDED.ssn2,
				email              = EXCLUDED.email,
				telephone          = EXCLUDED.telephone,
				address            = EXCLUDED.address,
				year               = EXCLUDED.year,
				year_day           = EXCLUDED.year_day,
				storage_coin       = EXCLUDED.storage_coin,
				donate_balance     = EXCLUDED.donate_balance,
				is_blocked         = accounts.is_blocked OR EXCLUDED.is_blocked,
				received_item      = EXCLUDED.received_item,
				raw_compat_blob    = EXCLUDED.raw_compat_blob,
				updated_at         = NOW()
			RETURNING id
		`,
			acc.Info.AccountName, pwHash, pwIsLegacy, acc.Info.NumericToken,
			acc.Info.RealName, acc.Info.SSN1, acc.Info.SSN2, acc.Info.Email, acc.Info.Telephone, acc.Info.Address, acc.Info.Year, acc.Info.YearDay,
			int64(acc.Coin), acc.Donate, acc.IsBlocked, acc.ReceivedItem, rawBlob,
		).Scan(&accountID)
		if err != nil {
			return fmt.Errorf("store: upsert account %q: %w", username, err)
		}

		// Sync 4 character slots (0..3).
		for slot := 0; slot < protocol.MobPerAccount; slot++ {
			mob := acc.Char[slot]
			charName := strings.TrimSpace(mob.MobName)
			if charName == "" {
				if _, err := tx.Exec(ctx, `
					UPDATE characters
					SET deleted_at = NOW(), updated_at = NOW()
					WHERE account_id = $1 AND slot = $2 AND deleted_at IS NULL
				`, accountID, slot); err != nil {
					return fmt.Errorf("store: clear character slot %d: %w", slot, err)
				}
				continue
			}

			baseScoreJSON, err := json.Marshal(mob.BaseScore)
			if err != nil {
				return fmt.Errorf("store: marshal base_score: %w", err)
			}
			currScoreJSON, err := json.Marshal(mob.CurrentScore)
			if err != nil {
				return fmt.Errorf("store: marshal current_score: %w", err)
			}

			classID := int16(mob.Class)
			if classID < 0 || classID > 4 {
				return fmt.Errorf("%w: character %q has unsupported class_id %d (valid 0..4)", ErrInvalidArgument, mob.MobName, classID)
			}
			classMaster := int16(binary.LittleEndian.Uint16(acc.MobExtra[slot][0:2]))
			if classMaster < 1 || classMaster > 5 {
				classMaster = 2 // MORTAL default
			}
			learned := int64((uint64(mob.Learned[1]) << 32) | uint64(mob.Learned[0]))

			var charID int64
			err = tx.QueryRow(ctx, `
				INSERT INTO characters (
					account_id, server_id, slot, name, class_id, class_master, clan, merchant,
					guild_id, guild_level, level, exp, coin, pos_x, pos_y,
					base_score, current_score, learned_skills, short_skills, mob_extra,
					current_kill, total_kill
				) VALUES (
					$1, 0, $2, $3, $4, $5, $6, $7,
					$8, $9, $10, $11, $12, $13, $14,
					$15, $16, $17, $18, $19,
					$20, $21
				)
				ON CONFLICT (account_id, slot) WHERE deleted_at IS NULL DO UPDATE SET
					name           = EXCLUDED.name,
					class_id       = EXCLUDED.class_id,
					class_master   = EXCLUDED.class_master,
					clan           = EXCLUDED.clan,
					merchant       = EXCLUDED.merchant,
					guild_id       = EXCLUDED.guild_id,
					guild_level    = EXCLUDED.guild_level,
					level          = EXCLUDED.level,
					exp            = EXCLUDED.exp,
					coin           = EXCLUDED.coin,
					pos_x          = EXCLUDED.pos_x,
					pos_y          = EXCLUDED.pos_y,
					base_score     = EXCLUDED.base_score,
					current_score  = EXCLUDED.current_score,
					learned_skills = EXCLUDED.learned_skills,
					short_skills   = EXCLUDED.short_skills,
					mob_extra      = EXCLUDED.mob_extra,
					current_kill   = EXCLUDED.current_kill,
					total_kill     = EXCLUDED.total_kill,
					updated_at     = NOW()
				RETURNING id
			`,
				accountID, slot, mob.MobName, classID, classMaster, int16(mob.Clan), int16(mob.Merchant),
				int32(mob.Guild), int16(mob.GuildLevel), mob.BaseScore.Level, mob.Exp, int64(mob.Coin), int32(mob.SPX), int32(mob.SPY),
				baseScoreJSON, currScoreJSON, learned, acc.ShortSkill[slot][:], acc.MobExtra[slot][:],
				int32(mob.CurrentKill), int32(mob.TotalKill),
			).Scan(&charID)
			if err != nil {
				if isUniqueViolation(err) {
					return fmt.Errorf("%w: character name %q", ErrAlreadyExists, mob.MobName)
				}
				return fmt.Errorf("store: upsert character slot %d (%q): %w", slot, mob.MobName, err)
			}

			// Replace equip & carry items for this character.
			if _, err := tx.Exec(ctx, `
				DELETE FROM character_items
				WHERE owner_type IN ('equip', 'carry') AND owner_id = $1
			`, charID); err != nil {
				return fmt.Errorf("store: clear character %d items: %w", charID, err)
			}
			for eq := 0; eq < protocol.MaxEquip; eq++ {
				if !itemHasNonZeroBytes(mob.Equip[eq]) {
					continue
				}
				if err := insertItemTx(ctx, tx, OwnerTypeEquip, charID, int16(eq), mob.Equip[eq]); err != nil {
					return err
				}
			}
			for cy := 0; cy < protocol.MaxCarry; cy++ {
				if !itemHasNonZeroBytes(mob.Carry[cy]) {
					continue
				}
				if err := insertItemTx(ctx, tx, OwnerTypeCarry, charID, int16(cy), mob.Carry[cy]); err != nil {
					return err
				}
			}

			// Replace affects for this character.
			if _, err := tx.Exec(ctx, `DELETE FROM character_affects WHERE character_id = $1`, charID); err != nil {
				return fmt.Errorf("store: clear character %d affects: %w", charID, err)
			}
			for af := 0; af < protocol.MaxAffect; af++ {
				a := acc.Affect[slot][af]
				if !affectHasNonZeroBytes(a) {
					continue
				}
				if _, err := tx.Exec(ctx, `
					INSERT INTO character_affects (character_id, slot, affect_type, value, level, remaining_ms)
					VALUES ($1, $2, $3, $4, $5, $6)
				`, charID, af, int16(a.Type), int16(a.Value), int32(a.Level), int64(a.Time)); err != nil {
					return fmt.Errorf("store: insert affect slot %d: %w", af, err)
				}
			}
		}

		// Replace cargo items for this account.
		if _, err := tx.Exec(ctx, `
			DELETE FROM character_items
			WHERE owner_type = 'cargo' AND owner_id = $1
		`, accountID); err != nil {
			return fmt.Errorf("store: clear cargo for account %d: %w", accountID, err)
		}
		for cg := 0; cg < protocol.MaxCargo; cg++ {
			if !itemHasNonZeroBytes(acc.Cargo[cg]) {
				continue
			}
			if err := insertItemTx(ctx, tx, OwnerTypeCargo, accountID, int16(cg), acc.Cargo[cg]); err != nil {
				return err
			}
		}

		return nil
	})
}

func insertItemTx(ctx context.Context, tx pgx.Tx, ownerType string, ownerID int64, slot int16, it protocol.Item) error {
	_, err := tx.Exec(ctx, `
		INSERT INTO character_items (
			owner_type, owner_id, slot, item_index,
			ef1, efv1, ef2, efv2, ef3, efv3
		) VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10)
	`,
		ownerType, ownerID, slot, it.Index,
		int16(it.Effects[0].Effect), int16(it.Effects[0].Value),
		int16(it.Effects[1].Effect), int16(it.Effects[1].Value),
		int16(it.Effects[2].Effect), int16(it.Effects[2].Value),
	)
	if err != nil {
		return fmt.Errorf("store: insert item %s/%d/%d: %w", ownerType, ownerID, slot, err)
	}
	return nil
}

// LoadAccountSnapshot reconstructs a savefmt.AccountFile from PostgreSQL.
// When raw_compat_blob is present (8,792 bytes), it seeds the struct from the
// lossless blob and overlays live normalized state (coins, items, affects) so
// both byte-exact round-trips and post-transfer mutations remain consistent.
func (r *Repository) LoadAccountSnapshot(ctx context.Context, username string) (*savefmt.AccountFile, error) {
	if strings.TrimSpace(username) == "" {
		return nil, fmt.Errorf("%w: empty username", ErrInvalidArgument)
	}

	var acc *savefmt.AccountFile
	err := r.withReadOnlyTx(ctx, func(tx pgx.Tx) error {
		var (
			accountID        int64
			uname            string
			pwHash           string
			pwIsLegacy       bool
			numericTokenHash string
			realName         string
			ssn1             int32
			ssn2             int32
			email            string
			telephone        string
			address          string
			year             int32
			yearDay          int32
			storageCoin      int64
			donateBalance    int32
			isBlocked        bool
			receivedItem     bool
			rawBlob          []byte
		)

		err := tx.QueryRow(ctx, `
			SELECT id, username, password_hash, password_is_legacy, numeric_token_hash,
			       real_name, ssn1, ssn2, email, telephone, address, year, year_day,
			       storage_coin, donate_balance, is_blocked, received_item, raw_compat_blob
			FROM accounts
			WHERE LOWER(username) = LOWER($1)
		`, username).Scan(
			&accountID, &uname, &pwHash, &pwIsLegacy, &numericTokenHash,
			&realName, &ssn1, &ssn2, &email, &telephone, &address, &year, &yearDay,
			&storageCoin, &donateBalance, &isBlocked, &receivedItem, &rawBlob,
		)
		if errors.Is(err, pgx.ErrNoRows) {
			return ErrNotFound
		}
		if err != nil {
			return fmt.Errorf("store: load account %q: %w", username, err)
		}

		if len(rawBlob) == savefmt.AccountFileSize {
			acc, err = savefmt.ParseAccountFile(rawBlob)
			if err != nil {
				return fmt.Errorf("store: parse raw_compat_blob for %q: %w", username, err)
			}
			if numericTokenHash != "" {
				acc.Info.NumericToken = numericTokenHash
			}
		} else {
			acc = &savefmt.AccountFile{
				Info: protocol.AccountInfo{
					AccountName:  uname,
					RealName:     realName,
					SSN1:         ssn1,
					SSN2:         ssn2,
					Email:        email,
					Telephone:    telephone,
					Address:      address,
					NumericToken: numericTokenHash,
					Year:         year,
					YearDay:      yearDay,
				},
			}
			if pwIsLegacy {
				acc.Info.AccountPass = pwHash
			}
		}

		acc.Coin = int32(storageCoin)
		acc.Donate = donateBalance
		acc.IsBlocked = isBlocked
		acc.ReceivedItem = receivedItem

		// Overlay cargo items from normalized character_items.
		acc.Cargo = [protocol.MaxCargo]protocol.Item{}
		cargoItems, err := listItemsByOwner(ctx, tx, OwnerTypeCargo, accountID)
		if err != nil {
			return err
		}
		for _, it := range cargoItems {
			if it.Slot >= 0 && int(it.Slot) < protocol.MaxCargo {
				acc.Cargo[it.Slot] = it.Item
			}
		}

		// Overlay active characters (slots 0..3) + their normalized items and affects.
		chars, err := listCharactersByAccount(ctx, tx, accountID)
		if err != nil {
			return err
		}
		var activeSlots [protocol.MobPerAccount]bool
		for _, ch := range chars {
			if ch.Slot < 0 || int(ch.Slot) >= protocol.MobPerAccount {
				continue
			}
			s := int(ch.Slot)
			activeSlots[s] = true
			if len(rawBlob) != savefmt.AccountFileSize || !strings.EqualFold(acc.Char[s].MobName, ch.Name) {
				acc.Char[s] = protocol.Mob{
					MobName:      ch.Name,
					Clan:         int8(ch.Clan),
					Merchant:     int8(ch.Merchant),
					Guild:        uint16(ch.GuildID),
					Class:        int8(ch.ClassID),
					Coin:         int32(ch.Coin),
					Exp:          ch.Exp,
					SPX:          uint16(ch.PosX),
					SPY:          uint16(ch.PosY),
					BaseScore:    ch.BaseScore,
					CurrentScore: ch.CurrentScore,
					Learned:      ch.Learned,
					GuildLevel:   int8(ch.GuildLevel),
					CurrentKill:  uint16(ch.CurrentKill),
					TotalKill:    uint16(ch.TotalKill),
				}
				acc.ShortSkill[s] = ch.ShortSkills
				if len(ch.MobExtra) == protocol.MobExtraSize {
					copy(acc.MobExtra[s][:], ch.MobExtra)
				}
			}

			// Overlay equip items.
			acc.Char[s].Equip = [protocol.MaxEquip]protocol.Item{}
			equipItems, err := listItemsByOwner(ctx, tx, OwnerTypeEquip, ch.ID)
			if err != nil {
				return err
			}
			for _, it := range equipItems {
				if it.Slot >= 0 && int(it.Slot) < protocol.MaxEquip {
					acc.Char[s].Equip[it.Slot] = it.Item
				}
			}

			// Overlay carry items.
			acc.Char[s].Carry = [protocol.MaxCarry]protocol.Item{}
			carryItems, err := listItemsByOwner(ctx, tx, OwnerTypeCarry, ch.ID)
			if err != nil {
				return err
			}
			for _, it := range carryItems {
				if it.Slot >= 0 && int(it.Slot) < protocol.MaxCarry {
					acc.Char[s].Carry[it.Slot] = it.Item
				}
			}

			// Overlay affects.
			acc.Affect[s] = [protocol.MaxAffect]protocol.Affect{}
			aRows, err := tx.Query(ctx, `
				SELECT slot, affect_type, value, level, remaining_ms
				FROM character_affects
				WHERE character_id = $1
			`, ch.ID)
			if err != nil {
				return fmt.Errorf("store: query affects for char %d: %w", ch.ID, err)
			}
			for aRows.Next() {
				var afSlot int16
				var afType, afVal int16
				var afLevel int32
				var afTime int64
				if err := aRows.Scan(&afSlot, &afType, &afVal, &afLevel, &afTime); err != nil {
					aRows.Close()
					return fmt.Errorf("store: scan affect: %w", err)
				}
				if afSlot >= 0 && int(afSlot) < protocol.MaxAffect {
					acc.Affect[s][afSlot] = protocol.Affect{
						Type:  byte(afType),
						Value: byte(afVal),
						Level: uint16(afLevel),
						Time:  uint32(afTime),
					}
				}
			}
			aRows.Close()
			if err := aRows.Err(); err != nil {
				return fmt.Errorf("store: iterate affects: %w", err)
			}
		}

		// Clear any slots from raw_compat_blob that were soft-deleted in characters.
		for s := 0; s < protocol.MobPerAccount; s++ {
			if !activeSlots[s] && strings.TrimSpace(acc.Char[s].MobName) != "" {
				acc.Char[s] = protocol.Mob{}
				acc.ShortSkill[s] = [protocol.ShortSkillLength]byte{}
				acc.Affect[s] = [protocol.MaxAffect]protocol.Affect{}
				acc.MobExtra[s] = [protocol.MobExtraSize]byte{}
			}
		}

		return nil
	})
	if err != nil {
		return nil, err
	}
	return acc, nil
}

// AdminSummaryCounts holds aggregate account and active character counts for GM monitoring.
type AdminSummaryCounts struct {
	TotalAccounts   int64
	TotalCharacters int64
}

// GetAdminSummaryCounts returns total accounts and non-deleted characters atomically.
func (r *Repository) GetAdminSummaryCounts(ctx context.Context) (AdminSummaryCounts, error) {
	if r == nil || r.pool == nil {
		return AdminSummaryCounts{}, fmt.Errorf("%w: repository pool is nil", ErrInvalidArgument)
	}
	var counts AdminSummaryCounts
	err := r.pool.QueryRow(ctx, `
		SELECT
			(SELECT COUNT(*) FROM accounts),
			(SELECT COUNT(*) FROM characters WHERE deleted_at IS NULL)
	`).Scan(&counts.TotalAccounts, &counts.TotalCharacters)
	if err != nil {
		return AdminSummaryCounts{}, fmt.Errorf("store: get admin summary counts: %w", err)
	}
	return counts, nil
}

// SetAccountBlocked updates accounts.is_blocked for username and records an entry
// in admin_audit_logs within the same ACID transaction.
func (r *Repository) SetAccountBlocked(ctx context.Context, username string, blocked bool, reason, actor string) (*AccountRecord, error) {
	username = strings.TrimSpace(username)
	if username == "" {
		return nil, fmt.Errorf("%w: empty username", ErrInvalidArgument)
	}
	actor = strings.TrimSpace(actor)
	if actor == "" {
		actor = "admin"
	}
	reason = strings.TrimSpace(reason)

	action := "account_unban"
	if blocked {
		action = "account_ban"
	}

	var rec AccountRecord
	err := r.withTx(ctx, func(tx pgx.Tx) error {
		err := tx.QueryRow(ctx, `
			UPDATE accounts
			SET is_blocked = $2,
			    updated_at = NOW()
			WHERE LOWER(username) = LOWER($1)
			RETURNING id, username, is_blocked, updated_at
		`, username, blocked).Scan(&rec.ID, &rec.Username, &rec.IsBlocked, &rec.UpdatedAt)
		if errors.Is(err, pgx.ErrNoRows) {
			return ErrNotFound
		}
		if err != nil {
			return fmt.Errorf("store: update is_blocked for %q: %w", username, err)
		}

		detailsJSON, err := json.Marshal(map[string]any{
			"account_id": rec.ID,
			"is_blocked": rec.IsBlocked,
		})
		if err != nil {
			return fmt.Errorf("store: marshal admin audit details: %w", err)
		}

		if _, err := tx.Exec(ctx, `
			INSERT INTO admin_audit_logs (actor, action, target, reason, details)
			VALUES ($1, $2, $3, $4, $5)
		`, actor, action, rec.Username, reason, detailsJSON); err != nil {
			return fmt.Errorf("store: insert admin audit log for %q: %w", rec.Username, err)
		}
		return nil
	})
	if err != nil {
		return nil, err
	}
	return &rec, nil
}
