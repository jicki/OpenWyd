package migrate_test

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"openwyd/server-go/internal/migrate"
	"openwyd/server-go/internal/savefmt"
	"openwyd/server-go/internal/store"
	"openwyd/server-go/migrations"
)

const testPGEnvVar = "OPENWYD_TEST_PG_DSN"

var activeTestPGDSN string

func TestMain(m *testing.M) {
	baseDSN := strings.TrimSpace(os.Getenv(testPGEnvVar))
	cleanup := func() {}
	if baseDSN != "" {
		ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
		activeTestPGDSN, cleanup = prepareIsolatedTestDB(ctx, baseDSN)
		cancel()
	}

	code := m.Run()
	cleanup()
	os.Exit(code)
}

func prepareIsolatedTestDB(ctx context.Context, baseDSN string) (string, func()) {
	u, err := url.Parse(baseDSN)
	if err != nil {
		return baseDSN, func() {}
	}
	adminRepo, err := store.Connect(ctx, baseDSN)
	if err != nil {
		return baseDSN, func() {}
	}
	defer adminRepo.Close()

	dbName := fmt.Sprintf("openwyd_migrate_test_%d", os.Getpid())
	if _, err := adminRepo.Pool().Exec(ctx, fmt.Sprintf(`DROP DATABASE IF EXISTS %s WITH (FORCE)`, dbName)); err != nil {
		return baseDSN, func() {}
	}
	if _, err := adminRepo.Pool().Exec(ctx, fmt.Sprintf(`CREATE DATABASE %s`, dbName)); err != nil {
		return baseDSN, func() {}
	}

	u.Path = "/" + dbName
	isoDSN := u.String()
	cleanup := func() {
		cctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
		defer cancel()
		r, err := store.Connect(cctx, baseDSN)
		if err != nil {
			return
		}
		defer r.Close()
		_, _ = r.Pool().Exec(cctx, fmt.Sprintf(`DROP DATABASE IF EXISTS %s WITH (FORCE)`, dbName))
	}
	return isoDSN, cleanup
}

func sha256Hex(b []byte) string {
	sum := sha256.Sum256(b)
	return hex.EncodeToString(sum[:])
}

func openTestRepo(t *testing.T) *store.Repository {
	t.Helper()
	dsn := activeTestPGDSN
	if dsn == "" {
		t.Skipf("skipping PostgreSQL integration test: %s is not set", testPGEnvVar)
	}

	ctx, cancel := context.WithTimeout(context.Background(), 20*time.Second)
	defer cancel()

	repo, err := store.Connect(ctx, dsn)
	if err != nil {
		t.Fatalf("store.Connect(%q): %v", dsn, err)
	}
	t.Cleanup(func() {
		repo.Close()
	})

	if err := migrations.ApplyDown(ctx, repo.Pool()); err != nil {
		t.Fatalf("migrations.ApplyDown (pre-reset): %v", err)
	}
	if err := migrations.ApplyUp(ctx, repo.Pool()); err != nil {
		t.Fatalf("migrations.ApplyUp (pre-setup): %v", err)
	}

	return repo
}

func copyFile(t *testing.T, src, dst string) []byte {
	t.Helper()
	data, err := os.ReadFile(src)
	if err != nil {
		t.Fatalf("read %s: %v", src, err)
	}
	if err := os.MkdirAll(filepath.Dir(dst), 0o755); err != nil {
		t.Fatalf("mkdir %s: %v", filepath.Dir(dst), err)
	}
	if err := os.WriteFile(dst, data, 0o644); err != nil {
		t.Fatalf("write %s: %v", dst, err)
	}
	return data
}

func TestIsReservedWindowsNameAndValidateSafeName(t *testing.T) {
	reserved := []string{
		"COM0", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
		"com0", "com1", "Com5", "cOm9",
		"LPT0", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
		"lpt0", "lpt1", "LpT7", "lPt9",
		"COM1.txt", "lpt1.bak", "COM2.", "LPT3 ",
		"CON", "con", "PRN", "prn", "AUX", "aux", "NUL", "nul",
	}
	for _, name := range reserved {
		if !migrate.IsReservedWindowsName(name) {
			t.Errorf("IsReservedWindowsName(%q) = false, want true", name)
		}
		err := migrate.ValidateSafeName(name)
		if !errors.Is(err, migrate.ErrReservedWindowsName) {
			t.Errorf("ValidateSafeName(%q) error = %v, want ErrReservedWindowsName", name, err)
		}
	}

	traversal := []string{
		"..",
		".",
		"../admin",
		"..\\admin",
		"A/admin",
		"A\\admin",
		"/etc/passwd",
		"foo/../bar",
		"admin\x00evil",
	}
	for _, name := range traversal {
		err := migrate.ValidateSafeName(name)
		if err == nil {
			t.Errorf("ValidateSafeName(%q) = nil, want error", name)
		}
		if !errors.Is(err, migrate.ErrPathTraversal) && !errors.Is(err, migrate.ErrInvalidName) {
			t.Errorf("ValidateSafeName(%q) = %v, want ErrPathTraversal or ErrInvalidName", name, err)
		}
	}

	for _, empty := range []string{"", "   ", "\t\n"} {
		if err := migrate.ValidateSafeName(empty); !errors.Is(err, migrate.ErrInvalidName) {
			t.Errorf("ValidateSafeName(%q) = %v, want ErrInvalidName", empty, err)
		}
	}

	valid := []string{
		"admin", "ADMIN", "COM10", "LPT10", "COMMANDER", "LPTX",
		"TKTeste", "FMTeste", "BMTeste", "HTTeste", "João", "user_01",
	}
	for _, name := range valid {
		if migrate.IsReservedWindowsName(name) {
			t.Errorf("IsReservedWindowsName(%q) = true, want false", name)
		}
		if err := migrate.ValidateSafeName(name); err != nil {
			t.Errorf("ValidateSafeName(%q) = %v, want nil", name, err)
		}
	}
}

func TestFirstKey(t *testing.T) {
	cases := []struct {
		in   string
		want string
	}{
		{"admin", "A"},
		{"ADMIN", "A"},
		{"zoro", "Z"},
		{"TKTeste", "T"},
		{"12345", "etc"},
		{"-MAFIA-", "etc"},
		{"", "etc"},
		{"Águia", "etc"},
	}
	for _, tc := range cases {
		if got := migrate.FirstKey(tc.in); got != tc.want {
			t.Errorf("FirstKey(%q) = %q, want %q", tc.in, got, tc.want)
		}
	}
}

func TestConflictPolicyAndOptionsValidation(t *testing.T) {
	p, err := migrate.ParseConflictPolicy("skip")
	if err != nil || p != migrate.ConflictSkip {
		t.Fatalf("ParseConflictPolicy(skip) = (%q, %v), want (skip, nil)", p, err)
	}
	p, err = migrate.ParseConflictPolicy("OVERWRITE")
	if err != nil || p != migrate.ConflictOverwrite {
		t.Fatalf("ParseConflictPolicy(OVERWRITE) = (%q, %v), want (overwrite, nil)", p, err)
	}
	p, err = migrate.ParseConflictPolicy("")
	if err != nil || p != migrate.ConflictOverwrite {
		t.Fatalf("ParseConflictPolicy('') = (%q, %v), want (overwrite, nil)", p, err)
	}
	if _, err := migrate.ParseConflictPolicy("merge"); !errors.Is(err, migrate.ErrInvalidOption) {
		t.Fatalf("ParseConflictPolicy(merge) = %v, want ErrInvalidOption", err)
	}

	ctx := context.Background()
	if _, err := migrate.ImportFromDir(ctx, nil, "", ""); !errors.Is(err, migrate.ErrNilRepository) {
		t.Fatalf("ImportFromDir(nil repo) = %v, want ErrNilRepository", err)
	}
	if _, err := migrate.ExportToDir(ctx, nil, "", ""); !errors.Is(err, migrate.ErrNilRepository) {
		t.Fatalf("ExportToDir(nil repo) = %v, want ErrNilRepository", err)
	}
	if _, err := migrate.VerifyDir(ctx, nil, "", ""); !errors.Is(err, migrate.ErrNilRepository) {
		t.Fatalf("VerifyDir(nil repo) = %v, want ErrNilRepository", err)
	}

	badOpt := migrate.WithConflictPolicy(migrate.ConflictPolicy("explode"))
	if _, err := migrate.ImportFromDir(ctx, &store.Repository{}, "", "", badOpt); !errors.Is(err, migrate.ErrInvalidOption) {
		t.Fatalf("ImportFromDir(bad conflict policy) = %v, want ErrInvalidOption", err)
	}
}

func TestImportExportRoundTripMatchesOriginalSha256(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	realDbsrvDir := filepath.Join("..", "..", "..", "Servidor", "Data", "DBSrv")
	realCommonDir := filepath.Join("..", "..", "..", "Servidor", "Data", "Common")
	realAdminPath := filepath.Join(realDbsrvDir, "account", "A", "admin")
	realGuildPath := filepath.Join(realCommonDir, "GuildInfo")

	if _, err := os.Stat(realAdminPath); err != nil {
		t.Fatalf("real admin fixture missing at %s: %v", realAdminPath, err)
	}
	if _, err := os.Stat(realGuildPath); err != nil {
		t.Fatalf("real GuildInfo fixture missing at %s: %v", realGuildPath, err)
	}

	// Stage a copy of real Servidor/Data/DBSrv + Common and inject Windows reserved device names.
	stageDbsrv := filepath.Join(t.TempDir(), "DBSrv")
	stageCommon := filepath.Join(t.TempDir(), "Common")

	origAdminBytes := copyFile(t, realAdminPath, filepath.Join(stageDbsrv, "account", "A", "admin"))
	if len(origAdminBytes) != savefmt.AccountFileSize {
		t.Fatalf("unexpected real admin size: got %d, want %d", len(origAdminBytes), savefmt.AccountFileSize)
	}
	origAdminSHA := sha256Hex(origAdminBytes)

	origGuildBytes := copyFile(t, realGuildPath, filepath.Join(stageCommon, "GuildInfo"))
	if len(origGuildBytes) != savefmt.GuildInfoTableSize {
		t.Fatalf("unexpected real GuildInfo size: got %d, want %d", len(origGuildBytes), savefmt.GuildInfoTableSize)
	}
	origGuildSHA := sha256Hex(origGuildBytes)

	// Inject Windows reserved device name decoys (must be filtered, never imported or exported).
	reservedFiles := []struct {
		bucket string
		name   string
	}{
		{"C", "COM1"},
		{"L", "LPT1"},
		{"C", "com9"},
		{"L", "lpt0"},
	}
	for _, rf := range reservedFiles {
		p := filepath.Join(stageDbsrv, "account", rf.bucket, rf.name)
		if err := os.MkdirAll(filepath.Dir(p), 0o755); err != nil {
			t.Fatalf("mkdir reserved dir: %v", err)
		}
		if err := os.WriteFile(p, origAdminBytes, 0o644); err != nil {
			t.Fatalf("write reserved decoy %s: %v", p, err)
		}
	}

	// Step 1: Import into PostgreSQL using exact 4-argument signature from task brief.
	impRep, err := migrate.ImportFromDir(ctx, repo, stageDbsrv, stageCommon)
	if err != nil {
		t.Fatalf("ImportFromDir: %v", err)
	}
	if impRep.AccountsImported != 1 {
		t.Fatalf("AccountsImported = %d, want 1 (report=%+v)", impRep.AccountsImported, impRep)
	}
	if len(impRep.Filtered) != len(reservedFiles) {
		t.Fatalf("len(Filtered) = %d, want %d (filtered=%+v)", len(impRep.Filtered), len(reservedFiles), impRep.Filtered)
	}
	if !impRep.GuildInfo.Found || impRep.GuildInfo.Bytes != savefmt.GuildInfoTableSize || impRep.GuildInfo.SHA256 != origGuildSHA {
		t.Fatalf("GuildInfo import report mismatch: %+v (want sha256=%s)", impRep.GuildInfo, origGuildSHA)
	}
	if len(impRep.Accounts) != 1 || impRep.Accounts[0].SHA256 != origAdminSHA {
		t.Fatalf("account import report mismatch: %+v (want sha256=%s)", impRep.Accounts, origAdminSHA)
	}

	// Confirm Windows reserved names were NOT persisted to PostgreSQL.
	for _, badName := range []string{"COM1", "LPT1", "com9", "lpt0"} {
		if _, err := repo.GetAccountByUsername(ctx, badName); !errors.Is(err, store.ErrNotFound) {
			t.Fatalf("GetAccountByUsername(%q) = %v, want ErrNotFound", badName, err)
		}
	}

	// Step 2: Verify PostgreSQL contents against staged CFileDB directory.
	verRep, err := migrate.VerifyDir(ctx, repo, stageDbsrv, stageCommon)
	if err != nil {
		t.Fatalf("VerifyDir: %v", err)
	}
	if !verRep.Matched || verRep.AccountsChecked != 1 || verRep.AccountsMatched != 1 || verRep.AccountsFailed != 0 {
		t.Fatalf("VerifyDir mismatch: %+v", verRep)
	}
	if !verRep.GuildInfo.Checked || !verRep.GuildInfo.Matched || verRep.GuildInfo.DatabaseSHA256 != origGuildSHA {
		t.Fatalf("VerifyDir GuildInfo mismatch: %+v", verRep.GuildInfo)
	}
	if len(verRep.ExtraInDatabase) != 0 {
		t.Fatalf("VerifyDir unexpected ExtraInDatabase: %v", verRep.ExtraInDatabase)
	}
	if len(verRep.Filtered) != len(reservedFiles) {
		t.Fatalf("VerifyDir filtered count = %d, want %d", len(verRep.Filtered), len(reservedFiles))
	}

	// Step 3: Export from PostgreSQL to a clean temporary directory.
	outDbsrv := filepath.Join(t.TempDir(), "DBSrv_out")
	outCommon := filepath.Join(t.TempDir(), "Common_out")

	expRep, err := migrate.ExportToDir(ctx, repo, outDbsrv, outCommon)
	if err != nil {
		t.Fatalf("ExportToDir: %v", err)
	}
	if expRep.AccountsExported != 1 {
		t.Fatalf("AccountsExported = %d, want 1", expRep.AccountsExported)
	}
	if expRep.CharFilesWritten != 4 {
		t.Fatalf("CharFilesWritten = %d, want 4", expRep.CharFilesWritten)
	}
	if expRep.GuildInfo.SHA256 != origGuildSHA || expRep.GuildInfo.Bytes != savefmt.GuildInfoTableSize {
		t.Fatalf("ExportToDir GuildInfo mismatch: %+v", expRep.GuildInfo)
	}

	// Step 4: Verify exported account file byte-for-byte + SHA-256 against original Servidor/Data/DBSrv/account/A/admin.
	exportedAdminPath := filepath.Join(outDbsrv, "account", "A", "ADMIN")
	exportedAdminBytes, err := os.ReadFile(exportedAdminPath)
	if err != nil {
		t.Fatalf("read exported admin %s: %v", exportedAdminPath, err)
	}
	if len(exportedAdminBytes) != savefmt.AccountFileSize {
		t.Fatalf("exported admin size = %d, want %d", len(exportedAdminBytes), savefmt.AccountFileSize)
	}
	if !bytes.Equal(origAdminBytes, exportedAdminBytes) || sha256Hex(exportedAdminBytes) != origAdminSHA {
		t.Fatalf("exported admin SHA-256 mismatch: got=%s want=%s", sha256Hex(exportedAdminBytes), origAdminSHA)
	}

	// Verify exported char index files match Servidor/Data/DBSrv/char/*/* byte-for-byte.
	charRelPaths := []string{
		filepath.Join("char", "B", "BMTESTE"),
		filepath.Join("char", "F", "FMTESTE"),
		filepath.Join("char", "H", "HTTESTE"),
		filepath.Join("char", "T", "TKTESTE"),
	}
	for _, rel := range charRelPaths {
		origChar, err := os.ReadFile(filepath.Join(realDbsrvDir, rel))
		if err != nil {
			t.Fatalf("read original char file %s: %v", rel, err)
		}
		gotChar, err := os.ReadFile(filepath.Join(outDbsrv, rel))
		if err != nil {
			t.Fatalf("read exported char file %s: %v", rel, err)
		}
		if !bytes.Equal(origChar, gotChar) {
			t.Fatalf("exported char file %s mismatch: got=%x want=%x", rel, gotChar, origChar)
		}
	}

	// Verify exported GuildInfo matches Servidor/Data/Common/GuildInfo byte-for-byte + SHA-256.
	exportedGuildPath := filepath.Join(outCommon, "GuildInfo")
	exportedGuildBytes, err := os.ReadFile(exportedGuildPath)
	if err != nil {
		t.Fatalf("read exported GuildInfo %s: %v", exportedGuildPath, err)
	}
	if len(exportedGuildBytes) != savefmt.GuildInfoTableSize {
		t.Fatalf("exported GuildInfo size = %d, want %d", len(exportedGuildBytes), savefmt.GuildInfoTableSize)
	}
	if !bytes.Equal(origGuildBytes, exportedGuildBytes) || sha256Hex(exportedGuildBytes) != origGuildSHA {
		t.Fatalf("exported GuildInfo SHA-256 mismatch: got=%s want=%s", sha256Hex(exportedGuildBytes), origGuildSHA)
	}

	// Confirm no reserved Windows device name files were exported.
	for _, rf := range reservedFiles {
		p := filepath.Join(outDbsrv, "account", rf.bucket, rf.name)
		if _, err := os.Stat(p); !os.IsNotExist(err) {
			t.Fatalf("reserved Windows file %s should not exist in exported dir", p)
		}
	}
}

func TestImportExportDryRunAndConflictPolicies(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	realAdminPath := filepath.Join("..", "..", "..", "Servidor", "Data", "DBSrv", "account", "A", "admin")
	realGuildPath := filepath.Join("..", "..", "..", "Servidor", "Data", "Common", "GuildInfo")

	stageDbsrv := filepath.Join(t.TempDir(), "DBSrv")
	stageCommon := filepath.Join(t.TempDir(), "Common")
	origAdminBytes := copyFile(t, realAdminPath, filepath.Join(stageDbsrv, "account", "A", "admin"))
	copyFile(t, realGuildPath, filepath.Join(stageCommon, "GuildInfo"))

	// 1. Import with --dry-run must NOT write anything to PostgreSQL.
	dryImp, err := migrate.ImportFromDir(ctx, repo, stageDbsrv, stageCommon, migrate.WithDryRun(true))
	if err != nil {
		t.Fatalf("ImportFromDir(dry-run): %v", err)
	}
	if !dryImp.DryRun || dryImp.AccountsImported != 1 {
		t.Fatalf("unexpected dry-run import report: %+v", dryImp)
	}
	usernames, err := repo.ListAccountUsernames(ctx)
	if err != nil {
		t.Fatalf("ListAccountUsernames after dry-run: %v", err)
	}
	if len(usernames) != 0 {
		t.Fatalf("expected 0 accounts in DB after dry-run, got %v", usernames)
	}

	// 2. Real import succeeds.
	if _, err := migrate.ImportFromDir(ctx, repo, stageDbsrv, stageCommon); err != nil {
		t.Fatalf("ImportFromDir(initial): %v", err)
	}

	// Prepare mutated account file on disk (different Coin & Donate).
	af, err := savefmt.ParseAccountFile(origAdminBytes)
	if err != nil {
		t.Fatalf("ParseAccountFile: %v", err)
	}
	origCoin := af.Coin
	af.Coin = origCoin + 77777
	af.Donate = 9999
	mutBytes, err := af.MarshalBinary()
	if err != nil {
		t.Fatalf("MarshalBinary(mutated): %v", err)
	}
	if err := os.WriteFile(filepath.Join(stageDbsrv, "account", "A", "admin"), mutBytes, 0o644); err != nil {
		t.Fatalf("write mutated admin: %v", err)
	}

	// 3. Re-import with --on-conflict skip must keep original DB record.
	skipImp, err := migrate.ImportFromDir(ctx, repo, stageDbsrv, stageCommon, migrate.WithConflictPolicy(migrate.ConflictSkip))
	if err != nil {
		t.Fatalf("ImportFromDir(skip): %v", err)
	}
	if skipImp.AccountsSkipped != 1 || skipImp.AccountsImported != 0 || skipImp.AccountsOverwritten != 0 {
		t.Fatalf("unexpected skip import report: %+v", skipImp)
	}
	loaded, err := repo.LoadAccountSnapshot(ctx, "ADMIN")
	if err != nil {
		t.Fatalf("LoadAccountSnapshot after skip: %v", err)
	}
	if loaded.Coin != origCoin {
		t.Fatalf("DB Coin changed despite ConflictSkip: got %d, want %d", loaded.Coin, origCoin)
	}

	// 4. Re-import with --on-conflict overwrite must update DB record.
	owImp, err := migrate.ImportFromDir(ctx, repo, stageDbsrv, stageCommon, migrate.WithConflictPolicy(migrate.ConflictOverwrite))
	if err != nil {
		t.Fatalf("ImportFromDir(overwrite): %v", err)
	}
	if owImp.AccountsOverwritten != 1 || owImp.AccountsSkipped != 0 {
		t.Fatalf("unexpected overwrite import report: %+v", owImp)
	}
	loaded, err = repo.LoadAccountSnapshot(ctx, "ADMIN")
	if err != nil {
		t.Fatalf("LoadAccountSnapshot after overwrite: %v", err)
	}
	if loaded.Coin != origCoin+77777 || loaded.Donate != 9999 {
		t.Fatalf("DB record not overwritten: coin=%d donate=%d", loaded.Coin, loaded.Donate)
	}

	// 5. Export with --dry-run must NOT create files on disk.
	outDbsrv := filepath.Join(t.TempDir(), "out_dbsrv")
	outCommon := filepath.Join(t.TempDir(), "out_common")
	dryExp, err := migrate.ExportToDir(ctx, repo, outDbsrv, outCommon, migrate.WithDryRun(true))
	if err != nil {
		t.Fatalf("ExportToDir(dry-run): %v", err)
	}
	if !dryExp.DryRun || dryExp.AccountsExported != 1 {
		t.Fatalf("unexpected dry-run export report: %+v", dryExp)
	}
	if _, err := os.Stat(filepath.Join(outDbsrv, "account", "A", "ADMIN")); !os.IsNotExist(err) {
		t.Fatalf("expected no exported admin file during dry-run")
	}
	if _, err := os.Stat(filepath.Join(outCommon, "GuildInfo")); !os.IsNotExist(err) {
		t.Fatalf("expected no exported GuildInfo during dry-run")
	}

	// 6. Export real files, then mutate DB and verify export skip vs overwrite.
	if _, err := migrate.ExportToDir(ctx, repo, outDbsrv, outCommon); err != nil {
		t.Fatalf("ExportToDir(initial): %v", err)
	}
	beforeSkip, err := os.ReadFile(filepath.Join(outDbsrv, "account", "A", "ADMIN"))
	if err != nil {
		t.Fatalf("read exported ADMIN: %v", err)
	}

	loaded.Coin = origCoin + 123456
	if err := repo.SaveAccountSnapshot(ctx, loaded); err != nil {
		t.Fatalf("SaveAccountSnapshot(mutated2): %v", err)
	}

	skipExp, err := migrate.ExportToDir(ctx, repo, outDbsrv, outCommon, migrate.WithConflictPolicy(migrate.ConflictSkip))
	if err != nil {
		t.Fatalf("ExportToDir(skip): %v", err)
	}
	if skipExp.AccountsSkipped != 1 || skipExp.AccountsOverwritten != 0 || skipExp.GuildInfo.Status != "skipped" {
		t.Fatalf("unexpected skip export report: %+v", skipExp)
	}
	afterSkip, err := os.ReadFile(filepath.Join(outDbsrv, "account", "A", "ADMIN"))
	if err != nil {
		t.Fatalf("read exported ADMIN after skip: %v", err)
	}
	if !bytes.Equal(beforeSkip, afterSkip) {
		t.Fatalf("exported ADMIN was modified despite ConflictSkip")
	}

	owExp, err := migrate.ExportToDir(ctx, repo, outDbsrv, outCommon, migrate.WithConflictPolicy(migrate.ConflictOverwrite))
	if err != nil {
		t.Fatalf("ExportToDir(overwrite): %v", err)
	}
	if owExp.AccountsOverwritten != 1 || owExp.AccountsSkipped != 0 {
		t.Fatalf("unexpected overwrite export report: %+v", owExp)
	}
	afterOW, err := os.ReadFile(filepath.Join(outDbsrv, "account", "A", "ADMIN"))
	if err != nil {
		t.Fatalf("read exported ADMIN after overwrite: %v", err)
	}
	parsedOW, err := savefmt.ParseAccountFile(afterOW)
	if err != nil {
		t.Fatalf("ParseAccountFile(afterOW): %v", err)
	}
	if parsedOW.Coin != origCoin+123456 {
		t.Fatalf("exported ADMIN not overwritten: coin=%d, want %d", parsedOW.Coin, origCoin+123456)
	}
}

func TestVerifyDetectsByteDrift(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	realAdminPath := filepath.Join("..", "..", "..", "Servidor", "Data", "DBSrv", "account", "A", "admin")
	realGuildPath := filepath.Join("..", "..", "..", "Servidor", "Data", "Common", "GuildInfo")

	stageDbsrv := filepath.Join(t.TempDir(), "DBSrv")
	stageCommon := filepath.Join(t.TempDir(), "Common")
	copyFile(t, realAdminPath, filepath.Join(stageDbsrv, "account", "A", "admin"))
	copyFile(t, realGuildPath, filepath.Join(stageCommon, "GuildInfo"))

	if _, err := migrate.ImportFromDir(ctx, repo, stageDbsrv, stageCommon); err != nil {
		t.Fatalf("ImportFromDir: %v", err)
	}

	// Mutate DB account so SHA-256 diverges from staged file.
	acc, err := repo.LoadAccountSnapshot(ctx, "ADMIN")
	if err != nil {
		t.Fatalf("LoadAccountSnapshot: %v", err)
	}
	acc.Coin += 42
	if err := repo.SaveAccountSnapshot(ctx, acc); err != nil {
		t.Fatalf("SaveAccountSnapshot(drift): %v", err)
	}

	verRep, err := migrate.VerifyDir(ctx, repo, stageDbsrv, stageCommon)
	if err != nil {
		t.Fatalf("VerifyDir: %v", err)
	}
	if verRep.Matched {
		t.Fatalf("expected VerifyDir Matched=false after DB drift, got true")
	}
	if verRep.AccountsChecked != 1 || verRep.AccountsFailed != 1 || verRep.AccountsMatched != 0 {
		t.Fatalf("unexpected VerifyDir counts after drift: %+v", verRep)
	}
	if verRep.Accounts[0].SourceSHA256 == verRep.Accounts[0].DatabaseSHA256 {
		t.Fatalf("expected differing SourceSHA256 and DatabaseSHA256 after drift")
	}
	if !verRep.GuildInfo.Matched {
		t.Fatalf("expected GuildInfo to still match, got %+v", verRep.GuildInfo)
	}
}

func TestImportFiltersSymlinksAndRejectsCorruptAccountFile(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	realAdminPath := filepath.Join("..", "..", "..", "Servidor", "Data", "DBSrv", "account", "A", "admin")
	stageDbsrv := filepath.Join(t.TempDir(), "DBSrv")
	copyFile(t, realAdminPath, filepath.Join(stageDbsrv, "account", "A", "admin"))

	// Create a symlink inside account/B pointing outside the root.
	outsideFile := filepath.Join(t.TempDir(), "secret")
	if err := os.WriteFile(outsideFile, []byte("outside"), 0o644); err != nil {
		t.Fatalf("write outside file: %v", err)
	}
	symDir := filepath.Join(stageDbsrv, "account", "B")
	if err := os.MkdirAll(symDir, 0o755); err != nil {
		t.Fatalf("mkdir symDir: %v", err)
	}
	if err := os.Symlink(outsideFile, filepath.Join(symDir, "BADLINK")); err != nil {
		t.Fatalf("create symlink: %v", err)
	}

	impRep, err := migrate.ImportFromDir(ctx, repo, stageDbsrv, "")
	if err != nil {
		t.Fatalf("ImportFromDir with symlink: %v", err)
	}
	if impRep.AccountsImported != 1 {
		t.Fatalf("AccountsImported = %d, want 1", impRep.AccountsImported)
	}
	if len(impRep.Filtered) != 1 || impRep.Filtered[0].Name != "BADLINK" {
		t.Fatalf("expected symlink BADLINK to be filtered, got %+v", impRep.Filtered)
	}

	// Add a truncated (corrupt) regular account file and confirm ImportFromDir fails explicitly.
	corruptPath := filepath.Join(stageDbsrv, "account", "C", "CORRUPTACC")
	if err := os.MkdirAll(filepath.Dir(corruptPath), 0o755); err != nil {
		t.Fatalf("mkdir corrupt dir: %v", err)
	}
	if err := os.WriteFile(corruptPath, make([]byte, 128), 0o644); err != nil {
		t.Fatalf("write corrupt account: %v", err)
	}
	if _, err := migrate.ImportFromDir(ctx, repo, stageDbsrv, ""); !errors.Is(err, savefmt.ErrInvalidAccountFileSize) {
		t.Fatalf("ImportFromDir(corrupt) error = %v, want ErrInvalidAccountFileSize", err)
	}
}

func TestVerifyDirFailsWhenGuildInfoMissing(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	realAdminPath := filepath.Join("..", "..", "..", "Servidor", "Data", "DBSrv", "account", "A", "admin")
	stageDbsrv := filepath.Join(t.TempDir(), "DBSrv")
	emptyCommon := filepath.Join(t.TempDir(), "Common")
	copyFile(t, realAdminPath, filepath.Join(stageDbsrv, "account", "A", "admin"))
	if err := os.MkdirAll(emptyCommon, 0o755); err != nil {
		t.Fatalf("mkdir emptyCommon: %v", err)
	}

	if _, err := migrate.ImportFromDir(ctx, repo, stageDbsrv, ""); err != nil {
		t.Fatalf("ImportFromDir(accounts only): %v", err)
	}

	// Verify with both dbsrvDir (matching account) and commonDir missing GuildInfo.
	verRep, err := migrate.VerifyDir(ctx, repo, stageDbsrv, emptyCommon)
	if err != nil {
		t.Fatalf("VerifyDir(dbsrv + emptyCommon): %v", err)
	}
	if verRep.Matched {
		t.Fatalf("VerifyDir Matched = true when GuildInfo is missing, want false (report=%+v)", verRep)
	}
	if verRep.GuildInfo.Checked || verRep.GuildInfo.Error == "" {
		t.Fatalf("expected GuildInfo Checked=false with non-empty Error, got %+v", verRep.GuildInfo)
	}

	// Verify with only commonDir set and GuildInfo missing.
	verCommonOnly, err := migrate.VerifyDir(ctx, repo, "", emptyCommon)
	if err != nil {
		t.Fatalf("VerifyDir(common only, missing GuildInfo): %v", err)
	}
	if verCommonOnly.Matched {
		t.Fatalf("VerifyDir(common only) Matched = true when GuildInfo is missing, want false (report=%+v)", verCommonOnly)
	}
	if verCommonOnly.GuildInfo.Checked || verCommonOnly.GuildInfo.Error == "" {
		t.Fatalf("expected GuildInfo Checked=false with non-empty Error, got %+v", verCommonOnly.GuildInfo)
	}
}

func TestImportOverwritePrunesStaleGuildRows(t *testing.T) {
	repo := openTestRepo(t)
	ctx := context.Background()

	realGuildPath := filepath.Join("..", "..", "..", "Servidor", "Data", "Common", "GuildInfo")
	origRaw, err := os.ReadFile(realGuildPath)
	if err != nil {
		t.Fatalf("read real GuildInfo: %v", err)
	}
	entries, err := savefmt.ParseGuildInfoTable(origRaw)
	if err != nil {
		t.Fatalf("ParseGuildInfoTable: %v", err)
	}

	// Locate the first populated guild slot so we can zero it out on re-import.
	var targetGuildID uint16
	foundTarget := false
	for _, e := range entries {
		rec, err := e.MarshalBinary()
		if err != nil {
			t.Fatalf("MarshalBinary(guild %d): %v", e.GuildID, err)
		}
		allZero := true
		for _, b := range rec {
			if b != 0 {
				allZero = false
				break
			}
		}
		if !allZero {
			targetGuildID = e.GuildID
			foundTarget = true
			break
		}
	}
	if !foundTarget {
		t.Fatalf("expected at least one non-zero guild in real GuildInfo")
	}

	stageCommon := filepath.Join(t.TempDir(), "Common")
	stagedGuildPath := filepath.Join(stageCommon, "GuildInfo")
	copyFile(t, realGuildPath, stagedGuildPath)

	// 1. Initial import of full real GuildInfo.
	if _, err := migrate.ImportFromDir(ctx, repo, "", stageCommon); err != nil {
		t.Fatalf("ImportFromDir(initial GuildInfo): %v", err)
	}
	if _, err := repo.GetGuild(ctx, targetGuildID); err != nil {
		t.Fatalf("expected guild %d to exist after initial import: %v", targetGuildID, err)
	}

	// 2. Zero out targetGuildID in the staged GuildInfo file.
	modifiedRaw := append([]byte(nil), origRaw...)
	startOff := int(targetGuildID) * savefmt.GuildInfoRecordSize
	for i := startOff; i < startOff+savefmt.GuildInfoRecordSize; i++ {
		modifiedRaw[i] = 0
	}
	if err := os.WriteFile(stagedGuildPath, modifiedRaw, 0o644); err != nil {
		t.Fatalf("write modified GuildInfo: %v", err)
	}
	modifiedHash := sha256HexBytes(modifiedRaw)

	// 3. Dry-run overwrite must NOT prune the stale guild row in PostgreSQL.
	dryRep, err := migrate.ImportFromDir(ctx, repo, "", stageCommon,
		migrate.WithDryRun(true),
		migrate.WithConflictPolicy(migrate.ConflictOverwrite),
	)
	if err != nil {
		t.Fatalf("ImportFromDir(dry-run overwrite): %v", err)
	}
	if dryRep.GuildInfo.Status != "dry-run" {
		t.Fatalf("dry-run GuildInfo status = %q, want dry-run", dryRep.GuildInfo.Status)
	}
	if _, err := repo.GetGuild(ctx, targetGuildID); err != nil {
		t.Fatalf("dry-run overwrite unexpectedly removed guild %d: %v", targetGuildID, err)
	}

	// 4. Real overwrite import must prune targetGuildID and achieve byte-exact parity.
	owRep, err := migrate.ImportFromDir(ctx, repo, "", stageCommon,
		migrate.WithConflictPolicy(migrate.ConflictOverwrite),
	)
	if err != nil {
		t.Fatalf("ImportFromDir(overwrite): %v", err)
	}
	if owRep.GuildInfo.Status != "overwritten" {
		t.Fatalf("overwrite GuildInfo status = %q, want overwritten", owRep.GuildInfo.Status)
	}
	if _, err := repo.GetGuild(ctx, targetGuildID); !errors.Is(err, store.ErrNotFound) {
		t.Fatalf("GetGuild(%d) after overwrite = %v, want store.ErrNotFound", targetGuildID, err)
	}

	verRep, err := migrate.VerifyDir(ctx, repo, "", stageCommon)
	if err != nil {
		t.Fatalf("VerifyDir(after guild overwrite): %v", err)
	}
	if !verRep.Matched || !verRep.GuildInfo.Matched {
		t.Fatalf("VerifyDir after guild overwrite failed: %+v", verRep)
	}
	if verRep.GuildInfo.SourceSHA256 != modifiedHash || verRep.GuildInfo.DatabaseSHA256 != modifiedHash {
		t.Fatalf("VerifyDir SHA-256 mismatch: src=%s db=%s want=%s",
			verRep.GuildInfo.SourceSHA256, verRep.GuildInfo.DatabaseSHA256, modifiedHash)
	}

	outCommon := filepath.Join(t.TempDir(), "ExportCommon")
	expRep, err := migrate.ExportToDir(ctx, repo, "", outCommon)
	if err != nil {
		t.Fatalf("ExportToDir(after guild overwrite): %v", err)
	}
	if expRep.GuildInfo.SHA256 != modifiedHash {
		t.Fatalf("ExportToDir GuildInfo SHA256 = %s, want %s", expRep.GuildInfo.SHA256, modifiedHash)
	}
	exportedRaw, err := os.ReadFile(filepath.Join(outCommon, "GuildInfo"))
	if err != nil {
		t.Fatalf("read exported GuildInfo: %v", err)
	}
	if !bytes.Equal(exportedRaw, modifiedRaw) {
		t.Fatalf("exported GuildInfo bytes differ from modified source")
	}

	// 5. Overwriting with an all-zero GuildInfo must prune all remaining guild rows.
	allZeroRaw := make([]byte, savefmt.GuildInfoTableSize)
	if err := os.WriteFile(stagedGuildPath, allZeroRaw, 0o644); err != nil {
		t.Fatalf("write all-zero GuildInfo: %v", err)
	}
	allZeroHash := sha256HexBytes(allZeroRaw)
	owZeroRep, err := migrate.ImportFromDir(ctx, repo, "", stageCommon,
		migrate.WithConflictPolicy(migrate.ConflictOverwrite),
	)
	if err != nil {
		t.Fatalf("ImportFromDir(all-zero overwrite): %v", err)
	}
	if owZeroRep.GuildInfo.Status != "overwritten" {
		t.Fatalf("all-zero overwrite GuildInfo status = %q, want overwritten", owZeroRep.GuildInfo.Status)
	}
	verZeroRep, err := migrate.VerifyDir(ctx, repo, "", stageCommon)
	if err != nil {
		t.Fatalf("VerifyDir(all-zero): %v", err)
	}
	if !verZeroRep.Matched || !verZeroRep.GuildInfo.Matched || verZeroRep.GuildInfo.DatabaseSHA256 != allZeroHash {
		t.Fatalf("VerifyDir(all-zero) failed: %+v", verZeroRep)
	}
}

func sha256HexBytes(b []byte) string {
	sum := sha256.Sum256(b)
	return hex.EncodeToString(sum[:])
}
