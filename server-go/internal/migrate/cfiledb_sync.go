package migrate

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"sort"
	"strings"

	"openwyd/server-go/internal/protocol"
	"openwyd/server-go/internal/savefmt"
	"openwyd/server-go/internal/store"
)

var (
	// ErrReservedWindowsName is returned when an account or character name matches a Windows reserved device name.
	ErrReservedWindowsName = errors.New("migrate: reserved Windows device name")
	// ErrPathTraversal is returned when a name or path attempts directory traversal outside its root.
	ErrPathTraversal = errors.New("migrate: path traversal detected")
	// ErrInvalidName is returned when an account or character name is empty or contains illegal characters.
	ErrInvalidName = errors.New("migrate: invalid account or character name")
	// ErrInvalidOption is returned when sync options contain an unsupported value.
	ErrInvalidOption = errors.New("migrate: invalid option")
	// ErrNilRepository is returned when a nil store.Repository is supplied.
	ErrNilRepository = errors.New("migrate: nil repository")
)

// ConflictPolicy controls how existing records or files are handled during import/export.
type ConflictPolicy string

const (
	// ConflictOverwrite replaces existing records/files with incoming snapshots.
	ConflictOverwrite ConflictPolicy = "overwrite"
	// ConflictSkip preserves existing records/files and skips incoming snapshots.
	ConflictSkip ConflictPolicy = "skip"
)

// Options configures ImportFromDir, ExportToDir, and VerifyDir.
type Options struct {
	DryRun     bool
	OnConflict ConflictPolicy
}

// Option is a functional option configuring sync behavior.
type Option func(*Options)

// WithDryRun toggles dry-run mode (no writes to PostgreSQL or disk).
func WithDryRun(dryRun bool) Option {
	return func(o *Options) {
		o.DryRun = dryRun
	}
}

// WithConflictPolicy sets the conflict resolution strategy ("skip" or "overwrite").
func WithConflictPolicy(policy ConflictPolicy) Option {
	return func(o *Options) {
		o.OnConflict = policy
	}
}

// WithOptions applies a complete Options struct.
func WithOptions(opts Options) Option {
	return func(o *Options) {
		*o = opts
	}
}

// ParseConflictPolicy parses a CLI conflict policy flag value.
// Empty string defaults to ConflictOverwrite.
func ParseConflictPolicy(raw string) (ConflictPolicy, error) {
	switch strings.ToLower(strings.TrimSpace(raw)) {
	case "", string(ConflictOverwrite):
		return ConflictOverwrite, nil
	case string(ConflictSkip):
		return ConflictSkip, nil
	default:
		return "", fmt.Errorf("%w: unsupported conflict policy %q (want skip|overwrite)", ErrInvalidOption, raw)
	}
}

// Validate validates Options and normalizes empty OnConflict to ConflictOverwrite.
func (o *Options) Validate() error {
	if o == nil {
		return nil
	}
	p, err := ParseConflictPolicy(string(o.OnConflict))
	if err != nil {
		return err
	}
	o.OnConflict = p
	return nil
}

func resolveOptions(opts []Option) (Options, error) {
	cfg := Options{
		OnConflict: ConflictOverwrite,
	}
	for _, fn := range opts {
		if fn != nil {
			fn(&cfg)
		}
	}
	if err := cfg.Validate(); err != nil {
		return Options{}, err
	}
	return cfg, nil
}

// FilteredEntry records a file or name rejected for safety (e.g. COM1/LPT1 or traversal).
type FilteredEntry struct {
	Path   string `json:"path"`
	Name   string `json:"name"`
	Reason string `json:"reason"`
}

// AccountSyncEntry records the sync result and SHA-256 checksum for a single account.
type AccountSyncEntry struct {
	AccountName  string `json:"account_name"`
	RelativePath string `json:"relative_path"`
	SHA256       string `json:"sha256"`
	Bytes        int    `json:"bytes"`
	Status       string `json:"status"`
}

// GuildInfoSyncResult records the sync result and SHA-256 checksum for Common/GuildInfo.
type GuildInfoSyncResult struct {
	Found          bool   `json:"found"`
	Path           string `json:"path,omitempty"`
	SHA256         string `json:"sha256,omitempty"`
	Bytes          int    `json:"bytes"`
	NonZeroEntries int    `json:"non_zero_entries"`
	Status         string `json:"status"`
}

// ImportReport summarizes an ImportFromDir run.
type ImportReport struct {
	DryRun              bool                `json:"dry_run"`
	OnConflict          ConflictPolicy      `json:"on_conflict"`
	AccountsImported    int                 `json:"accounts_imported"`
	AccountsOverwritten int                 `json:"accounts_overwritten"`
	AccountsSkipped     int                 `json:"accounts_skipped"`
	Accounts            []AccountSyncEntry  `json:"accounts"`
	Filtered            []FilteredEntry     `json:"filtered"`
	GuildInfo           GuildInfoSyncResult `json:"guild_info"`
}

// ExportReport summarizes an ExportToDir run.
type ExportReport struct {
	DryRun              bool                `json:"dry_run"`
	OnConflict          ConflictPolicy      `json:"on_conflict"`
	AccountsExported    int                 `json:"accounts_exported"`
	AccountsOverwritten int                 `json:"accounts_overwritten"`
	AccountsSkipped     int                 `json:"accounts_skipped"`
	CharFilesWritten    int                 `json:"char_files_written"`
	Accounts            []AccountSyncEntry  `json:"accounts"`
	Filtered            []FilteredEntry     `json:"filtered"`
	GuildInfo           GuildInfoSyncResult `json:"guild_info"`
}

// AccountVerifyEntry records per-account SHA-256 comparison between CFileDB and PostgreSQL.
type AccountVerifyEntry struct {
	AccountName    string `json:"account_name"`
	RelativePath   string `json:"relative_path"`
	SourceSHA256   string `json:"source_sha256"`
	DatabaseSHA256 string `json:"database_sha256,omitempty"`
	Matched        bool   `json:"matched"`
	Error          string `json:"error,omitempty"`
}

// GuildInfoVerifyResult records GuildInfo SHA-256 comparison between Common/GuildInfo and PostgreSQL.
type GuildInfoVerifyResult struct {
	Checked        bool   `json:"checked"`
	Path           string `json:"path,omitempty"`
	SourceSHA256   string `json:"source_sha256,omitempty"`
	DatabaseSHA256 string `json:"database_sha256,omitempty"`
	SourceBytes    int    `json:"source_bytes"`
	DatabaseBytes  int    `json:"database_bytes"`
	Matched        bool   `json:"matched"`
	Error          string `json:"error,omitempty"`
}

// VerifyReport summarizes a VerifyDir run.
type VerifyReport struct {
	Matched         bool                  `json:"matched"`
	AccountsChecked int                   `json:"accounts_checked"`
	AccountsMatched int                   `json:"accounts_matched"`
	AccountsFailed  int                   `json:"accounts_failed"`
	Accounts        []AccountVerifyEntry  `json:"accounts"`
	ExtraInDatabase []string              `json:"extra_in_database,omitempty"`
	Filtered        []FilteredEntry       `json:"filtered"`
	GuildInfo       GuildInfoVerifyResult `json:"guild_info"`
}

// IsReservedWindowsName reports whether name (case-insensitive, ignoring extensions
// and trailing dots/spaces) matches a Windows reserved device name:
// COM0..COM9, LPT0..LPT9, CON, PRN, AUX, or NUL.
func IsReservedWindowsName(name string) bool {
	trimmed := strings.TrimRight(name, ". ")
	if trimmed == "" {
		return false
	}
	base := trimmed
	if idx := strings.IndexByte(base, '.'); idx >= 0 {
		base = base[:idx]
	}
	upper := asciiUpper(base)
	switch upper {
	case "CON", "PRN", "AUX", "NUL":
		return true
	}
	if len(upper) == 4 && upper[3] >= '0' && upper[3] <= '9' {
		prefix := upper[:3]
		if prefix == "COM" || prefix == "LPT" {
			return true
		}
	}
	return false
}

// ValidateSafeName rejects empty names, NUL bytes, path separators, traversal
// segments, and Windows reserved device names.
func ValidateSafeName(name string) error {
	if strings.TrimSpace(name) == "" {
		return fmt.Errorf("%w: empty name", ErrInvalidName)
	}
	if strings.ContainsRune(name, 0) {
		return fmt.Errorf("%w: NUL byte in name %q", ErrInvalidName, name)
	}
	if strings.ContainsAny(name, "/\\") {
		return fmt.Errorf("%w: path separator in name %q", ErrPathTraversal, name)
	}
	if name == "." || name == ".." || strings.Contains(name, "..") {
		return fmt.Errorf("%w: traversal segment in name %q", ErrPathTraversal, name)
	}
	if filepath.Base(name) != name {
		return fmt.Errorf("%w: non-base filename %q", ErrPathTraversal, name)
	}
	if IsReservedWindowsName(name) {
		return fmt.Errorf("%w: %q", ErrReservedWindowsName, name)
	}
	return nil
}

// FirstKey returns the CFileDB first-letter bucket ("A".."Z" or "etc") matching
// Servidor/Source/Code/Basedef.cpp BASE_GetFirstKey for ASCII names.
func FirstKey(name string) string {
	if len(name) == 0 {
		return "etc"
	}
	c := name[0]
	if c >= 'a' && c <= 'z' {
		return string(c - ('a' - 'A'))
	}
	if c >= 'A' && c <= 'Z' {
		return string(c)
	}
	return "etc"
}

func asciiUpper(s string) string {
	b := []byte(s)
	for i, c := range b {
		if c >= 'a' && c <= 'z' {
			b[i] = c - ('a' - 'A')
		}
	}
	return string(b)
}

func sha256Hex(data []byte) string {
	sum := sha256.Sum256(data)
	return hex.EncodeToString(sum[:])
}

func ensureWithinRoot(rootDir, targetPath string) error {
	absRoot, err := filepath.Abs(rootDir)
	if err != nil {
		return fmt.Errorf("migrate: resolve root %q: %w", rootDir, err)
	}
	absTarget, err := filepath.Abs(targetPath)
	if err != nil {
		return fmt.Errorf("migrate: resolve target %q: %w", targetPath, err)
	}
	rel, err := filepath.Rel(absRoot, absTarget)
	if err != nil {
		return fmt.Errorf("%w: %v", ErrPathTraversal, err)
	}
	if rel == "." || rel == ".." || strings.HasPrefix(rel, ".."+string(filepath.Separator)) || filepath.IsAbs(rel) {
		return fmt.Errorf("%w: %q escapes %q", ErrPathTraversal, targetPath, rootDir)
	}
	return nil
}

func ensureExistingDir(dir string) error {
	info, err := os.Stat(dir)
	if err != nil {
		return err
	}
	if !info.IsDir() {
		return fmt.Errorf("%w: %q is not a directory", ErrInvalidOption, dir)
	}
	return nil
}

func isZeroBytes(b []byte) bool {
	for _, c := range b {
		if c != 0 {
			return false
		}
	}
	return true
}

func nonZeroGuildMap(entries []savefmt.GuildInfoEntry) (map[uint16]bool, int, error) {
	result := make(map[uint16]bool)
	count := 0
	for _, e := range entries {
		raw, err := e.MarshalBinary()
		if err != nil {
			return nil, 0, err
		}
		if !isZeroBytes(raw) {
			result[e.GuildID] = true
			count++
		}
	}
	return result, count, nil
}

func findExistingCaseInsensitive(dir, filename string) (string, bool, error) {
	exact := filepath.Join(dir, filename)
	if info, err := os.Lstat(exact); err == nil {
		if info.IsDir() {
			return "", false, fmt.Errorf("migrate: target %q is a directory", exact)
		}
		return exact, true, nil
	} else if !os.IsNotExist(err) {
		return "", false, err
	}

	entries, err := os.ReadDir(dir)
	if err != nil {
		if os.IsNotExist(err) {
			return "", false, nil
		}
		return "", false, err
	}
	for _, e := range entries {
		if e.IsDir() {
			continue
		}
		if strings.EqualFold(e.Name(), filename) {
			return filepath.Join(dir, e.Name()), true, nil
		}
	}
	return "", false, nil
}

func writeFileAtomic(path string, data []byte) error {
	dir := filepath.Dir(path)
	if err := os.MkdirAll(dir, 0o755); err != nil {
		return fmt.Errorf("migrate: create dir %q: %w", dir, err)
	}
	tmp, err := os.CreateTemp(dir, ".cfiledb-tmp-*")
	if err != nil {
		return fmt.Errorf("migrate: create temp file in %q: %w", dir, err)
	}
	tmpPath := tmp.Name()
	cleanup := true
	defer func() {
		if cleanup {
			_ = os.Remove(tmpPath)
		}
	}()

	if _, err := tmp.Write(data); err != nil {
		_ = tmp.Close()
		return fmt.Errorf("migrate: write temp file %q: %w", tmpPath, err)
	}
	if err := tmp.Sync(); err != nil {
		_ = tmp.Close()
		return fmt.Errorf("migrate: sync temp file %q: %w", tmpPath, err)
	}
	if err := tmp.Close(); err != nil {
		return fmt.Errorf("migrate: close temp file %q: %w", tmpPath, err)
	}
	if err := os.Chmod(tmpPath, 0o644); err != nil {
		return fmt.Errorf("migrate: chmod temp file %q: %w", tmpPath, err)
	}
	if err := os.Rename(tmpPath, path); err != nil {
		return fmt.Errorf("migrate: rename %q -> %q: %w", tmpPath, path, err)
	}
	cleanup = false
	return nil
}

// ImportFromDir reads CFileDB account files from <dbsrvRunDir>/account and
// <commonDir>/GuildInfo and imports them into PostgreSQL via repo.
//
// Windows reserved device names (COM0..COM9, LPT0..LPT9, CON, PRN, AUX, NUL)
// and unsafe paths/symlinks are filtered and recorded in ImportReport.Filtered.
func ImportFromDir(ctx context.Context, repo *store.Repository, dbsrvRunDir, commonDir string, opts ...Option) (ImportReport, error) {
	if repo == nil {
		return ImportReport{}, ErrNilRepository
	}
	cfg, err := resolveOptions(opts)
	if err != nil {
		return ImportReport{}, err
	}

	report := ImportReport{
		DryRun:     cfg.DryRun,
		OnConflict: cfg.OnConflict,
		GuildInfo:  GuildInfoSyncResult{Status: "not-configured"},
	}

	if dbsrvRunDir != "" {
		if err := ensureExistingDir(dbsrvRunDir); err != nil {
			return report, fmt.Errorf("migrate: dbsrv dir %q: %w", dbsrvRunDir, err)
		}
		accountRoot := filepath.Join(dbsrvRunDir, "account")
		if info, err := os.Stat(accountRoot); err == nil && info.IsDir() {
			if err := filepath.WalkDir(accountRoot, func(path string, d fs.DirEntry, walkErr error) error {
				if walkErr != nil {
					return walkErr
				}
				if err := ctx.Err(); err != nil {
					return err
				}
				if path == accountRoot {
					return nil
				}
				rel, err := filepath.Rel(dbsrvRunDir, path)
				if err != nil {
					return err
				}
				if d.Type()&os.ModeSymlink != 0 {
					report.Filtered = append(report.Filtered, FilteredEntry{
						Path:   rel,
						Name:   d.Name(),
						Reason: "symlink rejected for path safety",
					})
					if d.IsDir() {
						return filepath.SkipDir
					}
					return nil
				}
				if d.IsDir() {
					if err := ValidateSafeName(d.Name()); err != nil {
						report.Filtered = append(report.Filtered, FilteredEntry{
							Path:   rel,
							Name:   d.Name(),
							Reason: err.Error(),
						})
						return filepath.SkipDir
					}
					return nil
				}
				if !d.Type().IsRegular() {
					return nil
				}
				if err := ValidateSafeName(d.Name()); err != nil {
					report.Filtered = append(report.Filtered, FilteredEntry{
						Path:   rel,
						Name:   d.Name(),
						Reason: err.Error(),
					})
					return nil
				}
				if err := ensureWithinRoot(accountRoot, path); err != nil {
					report.Filtered = append(report.Filtered, FilteredEntry{
						Path:   rel,
						Name:   d.Name(),
						Reason: err.Error(),
					})
					return nil
				}

				raw, err := os.ReadFile(path)
				if err != nil {
					return fmt.Errorf("migrate: read account file %q: %w", path, err)
				}
				acc, err := savefmt.ParseAccountFile(raw)
				if err != nil {
					return fmt.Errorf("migrate: parse account file %q: %w", path, err)
				}
				if err := ValidateSafeName(acc.Info.AccountName); err != nil {
					report.Filtered = append(report.Filtered, FilteredEntry{
						Path:   rel,
						Name:   acc.Info.AccountName,
						Reason: err.Error(),
					})
					return nil
				}

				sum := sha256Hex(raw)
				_, getErr := repo.GetAccountByUsername(ctx, acc.Info.AccountName)
				exists := false
				switch {
				case getErr == nil:
					exists = true
				case errors.Is(getErr, store.ErrNotFound):
					exists = false
				default:
					return fmt.Errorf("migrate: lookup existing account %q: %w", acc.Info.AccountName, getErr)
				}

				entry := AccountSyncEntry{
					AccountName:  acc.Info.AccountName,
					RelativePath: rel,
					SHA256:       sum,
					Bytes:        len(raw),
				}

				if exists && cfg.OnConflict == ConflictSkip {
					entry.Status = "skipped"
					report.AccountsSkipped++
					report.Accounts = append(report.Accounts, entry)
					return nil
				}

				if !cfg.DryRun {
					if err := repo.SaveAccountSnapshot(ctx, acc); err != nil {
						return fmt.Errorf("migrate: save account %q (%s): %w", acc.Info.AccountName, rel, err)
					}
				}

				if exists {
					report.AccountsOverwritten++
					if cfg.DryRun {
						entry.Status = "dry-run"
					} else {
						entry.Status = "overwritten"
					}
				} else {
					report.AccountsImported++
					if cfg.DryRun {
						entry.Status = "dry-run"
					} else {
						entry.Status = "imported"
					}
				}
				report.Accounts = append(report.Accounts, entry)
				return nil
			}); err != nil {
				return report, err
			}
		} else if err != nil && !os.IsNotExist(err) {
			return report, fmt.Errorf("migrate: stat account dir %q: %w", accountRoot, err)
		}
	}

	if commonDir != "" {
		if err := ensureExistingDir(commonDir); err != nil {
			return report, fmt.Errorf("migrate: common dir %q: %w", commonDir, err)
		}
		guildPath := filepath.Join(commonDir, "GuildInfo")
		info, err := os.Lstat(guildPath)
		if err != nil {
			if os.IsNotExist(err) {
				report.GuildInfo = GuildInfoSyncResult{
					Found:  false,
					Path:   guildPath,
					Status: "not-found",
				}
				return report, nil
			}
			return report, fmt.Errorf("migrate: stat GuildInfo %q: %w", guildPath, err)
		}
		if info.Mode()&os.ModeSymlink != 0 {
			report.Filtered = append(report.Filtered, FilteredEntry{
				Path:   "GuildInfo",
				Name:   "GuildInfo",
				Reason: "symlink rejected for path safety",
			})
			report.GuildInfo = GuildInfoSyncResult{
				Found:  false,
				Path:   guildPath,
				Status: "skipped",
			}
			return report, nil
		}

		raw, err := os.ReadFile(guildPath)
		if err != nil {
			return report, fmt.Errorf("migrate: read GuildInfo %q: %w", guildPath, err)
		}
		entries, err := savefmt.ParseGuildInfoTable(raw)
		if err != nil {
			return report, fmt.Errorf("migrate: parse GuildInfo %q: %w", guildPath, err)
		}
		srcNonZero, nonZeroCount, err := nonZeroGuildMap(entries)
		if err != nil {
			return report, fmt.Errorf("migrate: inspect GuildInfo entries: %w", err)
		}

		existingEntries, err := repo.LoadGuildTable(ctx)
		if err != nil {
			return report, fmt.Errorf("migrate: load existing guild table: %w", err)
		}
		existingNonZero, _, err := nonZeroGuildMap(existingEntries)
		if err != nil {
			return report, fmt.Errorf("migrate: inspect existing guild table: %w", err)
		}

		hasConflict := false
		for gid := range srcNonZero {
			if existingNonZero[gid] {
				hasConflict = true
				break
			}
		}

		guildRes := GuildInfoSyncResult{
			Found:          true,
			Path:           guildPath,
			SHA256:         sha256Hex(raw),
			Bytes:          len(raw),
			NonZeroEntries: nonZeroCount,
		}

		if cfg.OnConflict == ConflictSkip {
			toSave := make([]savefmt.GuildInfoEntry, 0, nonZeroCount)
			for _, e := range entries {
				if !srcNonZero[e.GuildID] || existingNonZero[e.GuildID] {
					continue
				}
				toSave = append(toSave, e)
			}
			if len(toSave) == 0 && hasConflict {
				guildRes.Status = "skipped"
			} else {
				if !cfg.DryRun && len(toSave) > 0 {
					if err := repo.SaveGuildTable(ctx, toSave); err != nil {
						return report, fmt.Errorf("migrate: save new guild entries: %w", err)
					}
				}
				if cfg.DryRun {
					guildRes.Status = "dry-run"
				} else {
					guildRes.Status = "imported"
				}
			}
		} else {
			if !cfg.DryRun {
				if err := repo.ReplaceGuildTable(ctx, entries); err != nil {
					return report, fmt.Errorf("migrate: replace guild table: %w", err)
				}
			}
			switch {
			case cfg.DryRun:
				guildRes.Status = "dry-run"
			case hasConflict || len(existingNonZero) > 0:
				guildRes.Status = "overwritten"
			default:
				guildRes.Status = "imported"
			}
		}
		report.GuildInfo = guildRes
	}

	return report, nil
}

// ExportToDir exports all accounts (8,792 B snapshots + 16 B char index files)
// to outDbsrvDir and Common/GuildInfo (3,932,160 B) to outCommonDir.
func ExportToDir(ctx context.Context, repo *store.Repository, outDbsrvDir, outCommonDir string, opts ...Option) (ExportReport, error) {
	if repo == nil {
		return ExportReport{}, ErrNilRepository
	}
	cfg, err := resolveOptions(opts)
	if err != nil {
		return ExportReport{}, err
	}

	report := ExportReport{
		DryRun:     cfg.DryRun,
		OnConflict: cfg.OnConflict,
		GuildInfo:  GuildInfoSyncResult{Status: "not-configured"},
	}

	if outDbsrvDir != "" {
		usernames, err := repo.ListAccountUsernames(ctx)
		if err != nil {
			return report, fmt.Errorf("migrate: list account usernames: %w", err)
		}
		sort.Slice(usernames, func(i, j int) bool {
			li, lj := strings.ToLower(usernames[i]), strings.ToLower(usernames[j])
			if li != lj {
				return li < lj
			}
			return usernames[i] < usernames[j]
		})

		accountRoot := filepath.Join(outDbsrvDir, "account")
		charRoot := filepath.Join(outDbsrvDir, "char")

		for _, username := range usernames {
			if err := ctx.Err(); err != nil {
				return report, err
			}
			if err := ValidateSafeName(username); err != nil {
				report.Filtered = append(report.Filtered, FilteredEntry{
					Path:   filepath.Join("account", FirstKey(username), asciiUpper(username)),
					Name:   username,
					Reason: err.Error(),
				})
				continue
			}

			acc, err := repo.LoadAccountSnapshot(ctx, username)
			if err != nil {
				return report, fmt.Errorf("migrate: load account %q: %w", username, err)
			}
			raw, err := acc.MarshalBinary()
			if err != nil {
				return report, fmt.Errorf("migrate: marshal account %q: %w", username, err)
			}

			bucket := FirstKey(username)
			fileName := asciiUpper(username)
			bucketDir := filepath.Join(accountRoot, bucket)
			targetPath := filepath.Join(bucketDir, fileName)
			if err := ensureWithinRoot(accountRoot, targetPath); err != nil {
				report.Filtered = append(report.Filtered, FilteredEntry{
					Path:   filepath.Join("account", bucket, fileName),
					Name:   username,
					Reason: err.Error(),
				})
				continue
			}

			existingPath, exists, err := findExistingCaseInsensitive(bucketDir, fileName)
			if err != nil {
				return report, fmt.Errorf("migrate: check existing account file %q: %w", targetPath, err)
			}
			if exists {
				targetPath = existingPath
			}
			rel, err := filepath.Rel(outDbsrvDir, targetPath)
			if err != nil {
				rel = filepath.Join("account", bucket, fileName)
			}

			entry := AccountSyncEntry{
				AccountName:  acc.Info.AccountName,
				RelativePath: rel,
				SHA256:       sha256Hex(raw),
				Bytes:        len(raw),
			}

			if exists && cfg.OnConflict == ConflictSkip {
				entry.Status = "skipped"
				report.AccountsSkipped++
				report.Accounts = append(report.Accounts, entry)
				continue
			}

			if !cfg.DryRun {
				if err := writeFileAtomic(targetPath, raw); err != nil {
					return report, err
				}
			}

			if exists {
				report.AccountsOverwritten++
				if cfg.DryRun {
					entry.Status = "dry-run"
				} else {
					entry.Status = "overwritten"
				}
			} else {
				report.AccountsExported++
				if cfg.DryRun {
					entry.Status = "dry-run"
				} else {
					entry.Status = "exported"
				}
			}
			report.Accounts = append(report.Accounts, entry)

			// Export 16-byte char/<FirstKey>/<UPPER_MOBNAME> lookup files matching CFileDB::CreateCharacter.
			var charAccountBuf [protocol.AccountNameLength]byte
			protocol.EncodeWin1252CString(charAccountBuf[:], acc.Info.AccountName)
			for slot := 0; slot < protocol.MobPerAccount; slot++ {
				mobName := strings.TrimSpace(acc.Char[slot].MobName)
				if mobName == "" {
					continue
				}
				if err := ValidateSafeName(mobName); err != nil {
					report.Filtered = append(report.Filtered, FilteredEntry{
						Path:   filepath.Join("char", FirstKey(mobName), asciiUpper(mobName)),
						Name:   mobName,
						Reason: err.Error(),
					})
					continue
				}
				charBucket := FirstKey(mobName)
				charFile := asciiUpper(mobName)
				charBucketDir := filepath.Join(charRoot, charBucket)
				charPath := filepath.Join(charBucketDir, charFile)
				if err := ensureWithinRoot(charRoot, charPath); err != nil {
					report.Filtered = append(report.Filtered, FilteredEntry{
						Path:   filepath.Join("char", charBucket, charFile),
						Name:   mobName,
						Reason: err.Error(),
					})
					continue
				}
				existingCharPath, charExists, err := findExistingCaseInsensitive(charBucketDir, charFile)
				if err != nil {
					return report, fmt.Errorf("migrate: check existing char file %q: %w", charPath, err)
				}
				if charExists && cfg.OnConflict == ConflictSkip {
					continue
				}
				if charExists {
					charPath = existingCharPath
				}
				if !cfg.DryRun {
					if err := writeFileAtomic(charPath, charAccountBuf[:]); err != nil {
						return report, err
					}
				}
				report.CharFilesWritten++
			}
		}
	}

	if outCommonDir != "" {
		entries, err := repo.LoadGuildTable(ctx)
		if err != nil {
			return report, fmt.Errorf("migrate: load guild table: %w", err)
		}
		raw, err := savefmt.MarshalGuildInfoTable(entries)
		if err != nil {
			return report, fmt.Errorf("migrate: marshal guild table: %w", err)
		}
		_, nonZeroCount, err := nonZeroGuildMap(entries)
		if err != nil {
			return report, fmt.Errorf("migrate: count non-zero guilds: %w", err)
		}

		guildPath := filepath.Join(outCommonDir, "GuildInfo")
		_, statErr := os.Lstat(guildPath)
		exists := statErr == nil
		if statErr != nil && !os.IsNotExist(statErr) {
			return report, fmt.Errorf("migrate: stat %q: %w", guildPath, statErr)
		}

		guildRes := GuildInfoSyncResult{
			Found:          true,
			Path:           guildPath,
			SHA256:         sha256Hex(raw),
			Bytes:          len(raw),
			NonZeroEntries: nonZeroCount,
		}

		if exists && cfg.OnConflict == ConflictSkip {
			guildRes.Status = "skipped"
		} else {
			if !cfg.DryRun {
				if err := writeFileAtomic(guildPath, raw); err != nil {
					return report, err
				}
			}
			switch {
			case cfg.DryRun:
				guildRes.Status = "dry-run"
			case exists:
				guildRes.Status = "overwritten"
			default:
				guildRes.Status = "exported"
			}
		}
		report.GuildInfo = guildRes
	}

	return report, nil
}

// VerifyDir compares every valid account file in <dbsrvRunDir>/account and
// <commonDir>/GuildInfo byte-for-byte (with SHA-256 checksums) against PostgreSQL.
func VerifyDir(ctx context.Context, repo *store.Repository, dbsrvRunDir, commonDir string, opts ...Option) (VerifyReport, error) {
	if repo == nil {
		return VerifyReport{}, ErrNilRepository
	}
	if _, err := resolveOptions(opts); err != nil {
		return VerifyReport{}, err
	}

	report := VerifyReport{
		Matched: true,
	}

	if dbsrvRunDir != "" {
		if err := ensureExistingDir(dbsrvRunDir); err != nil {
			return report, fmt.Errorf("migrate: dbsrv dir %q: %w", dbsrvRunDir, err)
		}
		seen := make(map[string]bool)
		accountRoot := filepath.Join(dbsrvRunDir, "account")
		if info, err := os.Stat(accountRoot); err == nil && info.IsDir() {
			if err := filepath.WalkDir(accountRoot, func(path string, d fs.DirEntry, walkErr error) error {
				if walkErr != nil {
					return walkErr
				}
				if err := ctx.Err(); err != nil {
					return err
				}
				if path == accountRoot {
					return nil
				}
				rel, err := filepath.Rel(dbsrvRunDir, path)
				if err != nil {
					return err
				}
				if d.Type()&os.ModeSymlink != 0 {
					report.Filtered = append(report.Filtered, FilteredEntry{
						Path:   rel,
						Name:   d.Name(),
						Reason: "symlink rejected for path safety",
					})
					if d.IsDir() {
						return filepath.SkipDir
					}
					return nil
				}
				if d.IsDir() {
					if err := ValidateSafeName(d.Name()); err != nil {
						report.Filtered = append(report.Filtered, FilteredEntry{
							Path:   rel,
							Name:   d.Name(),
							Reason: err.Error(),
						})
						return filepath.SkipDir
					}
					return nil
				}
				if !d.Type().IsRegular() {
					return nil
				}
				if err := ValidateSafeName(d.Name()); err != nil {
					report.Filtered = append(report.Filtered, FilteredEntry{
						Path:   rel,
						Name:   d.Name(),
						Reason: err.Error(),
					})
					return nil
				}
				if err := ensureWithinRoot(accountRoot, path); err != nil {
					report.Filtered = append(report.Filtered, FilteredEntry{
						Path:   rel,
						Name:   d.Name(),
						Reason: err.Error(),
					})
					return nil
				}

				raw, err := os.ReadFile(path)
				if err != nil {
					return fmt.Errorf("migrate: read account file %q: %w", path, err)
				}
				srcHash := sha256Hex(raw)
				acc, err := savefmt.ParseAccountFile(raw)
				if err != nil {
					report.AccountsChecked++
					report.AccountsFailed++
					report.Matched = false
					report.Accounts = append(report.Accounts, AccountVerifyEntry{
						AccountName:  d.Name(),
						RelativePath: rel,
						SourceSHA256: srcHash,
						Matched:      false,
						Error:        err.Error(),
					})
					return nil
				}
				if err := ValidateSafeName(acc.Info.AccountName); err != nil {
					report.Filtered = append(report.Filtered, FilteredEntry{
						Path:   rel,
						Name:   acc.Info.AccountName,
						Reason: err.Error(),
					})
					return nil
				}

				seen[strings.ToLower(acc.Info.AccountName)] = true
				report.AccountsChecked++

				loaded, err := repo.LoadAccountSnapshot(ctx, acc.Info.AccountName)
				if err != nil {
					report.AccountsFailed++
					report.Matched = false
					report.Accounts = append(report.Accounts, AccountVerifyEntry{
						AccountName:  acc.Info.AccountName,
						RelativePath: rel,
						SourceSHA256: srcHash,
						Matched:      false,
						Error:        err.Error(),
					})
					return nil
				}

				dbRaw, err := loaded.MarshalBinary()
				if err != nil {
					report.AccountsFailed++
					report.Matched = false
					report.Accounts = append(report.Accounts, AccountVerifyEntry{
						AccountName:  acc.Info.AccountName,
						RelativePath: rel,
						SourceSHA256: srcHash,
						Matched:      false,
						Error:        err.Error(),
					})
					return nil
				}
				dbHash := sha256Hex(dbRaw)
				matched := bytes.Equal(raw, dbRaw) && srcHash == dbHash
				entry := AccountVerifyEntry{
					AccountName:    acc.Info.AccountName,
					RelativePath:   rel,
					SourceSHA256:   srcHash,
					DatabaseSHA256: dbHash,
					Matched:        matched,
				}
				if matched {
					report.AccountsMatched++
				} else {
					entry.Error = "byte content / SHA-256 mismatch"
					report.AccountsFailed++
					report.Matched = false
				}
				report.Accounts = append(report.Accounts, entry)
				return nil
			}); err != nil {
				return report, err
			}
		} else if err != nil && !os.IsNotExist(err) {
			return report, fmt.Errorf("migrate: stat account dir %q: %w", accountRoot, err)
		}

		dbUsers, err := repo.ListAccountUsernames(ctx)
		if err != nil {
			return report, fmt.Errorf("migrate: list account usernames for verify: %w", err)
		}
		for _, u := range dbUsers {
			if !seen[strings.ToLower(u)] {
				report.ExtraInDatabase = append(report.ExtraInDatabase, u)
			}
		}
		sort.Strings(report.ExtraInDatabase)
	}

	if commonDir != "" {
		if err := ensureExistingDir(commonDir); err != nil {
			return report, fmt.Errorf("migrate: common dir %q: %w", commonDir, err)
		}
		guildPath := filepath.Join(commonDir, "GuildInfo")
		info, err := os.Lstat(guildPath)
		if err != nil {
			if os.IsNotExist(err) {
				report.GuildInfo = GuildInfoVerifyResult{
					Checked: false,
					Path:    guildPath,
					Error:   "GuildInfo not found",
				}
				report.Matched = false
				return report, nil
			}
			return report, fmt.Errorf("migrate: stat GuildInfo %q: %w", guildPath, err)
		}
		if info.Mode()&os.ModeSymlink != 0 {
			report.Filtered = append(report.Filtered, FilteredEntry{
				Path:   "GuildInfo",
				Name:   "GuildInfo",
				Reason: "symlink rejected for path safety",
			})
			report.GuildInfo = GuildInfoVerifyResult{
				Checked: false,
				Path:    guildPath,
				Error:   "symlink rejected",
			}
			report.Matched = false
			return report, nil
		}

		srcRaw, err := os.ReadFile(guildPath)
		if err != nil {
			return report, fmt.Errorf("migrate: read GuildInfo %q: %w", guildPath, err)
		}
		entries, err := repo.LoadGuildTable(ctx)
		if err != nil {
			return report, fmt.Errorf("migrate: load guild table: %w", err)
		}
		dbRaw, err := savefmt.MarshalGuildInfoTable(entries)
		if err != nil {
			return report, fmt.Errorf("migrate: marshal guild table: %w", err)
		}
		srcHash := sha256Hex(srcRaw)
		dbHash := sha256Hex(dbRaw)
		matched := bytes.Equal(srcRaw, dbRaw) && srcHash == dbHash
		res := GuildInfoVerifyResult{
			Checked:        true,
			Path:           guildPath,
			SourceSHA256:   srcHash,
			DatabaseSHA256: dbHash,
			SourceBytes:    len(srcRaw),
			DatabaseBytes:  len(dbRaw),
			Matched:        matched,
		}
		if !matched {
			res.Error = "GuildInfo byte content / SHA-256 mismatch"
			report.Matched = false
		}
		report.GuildInfo = res
	}

	return report, nil
}
