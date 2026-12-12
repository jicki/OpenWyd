package main

import "testing"

func TestEnvBool(t *testing.T) {
	cases := []struct {
		raw  string
		def  bool
		want bool
	}{
		{raw: "", def: false, want: false},
		{raw: "", def: true, want: true},
		{raw: "1", def: false, want: true},
		{raw: "true", def: false, want: true},
		{raw: "TRUE", def: false, want: true},
		{raw: "0", def: true, want: false},
		{raw: "false", def: true, want: false},
	}
	for _, tc := range cases {
		t.Setenv("TEST_OPENWYD_BOOL", tc.raw)
		if got := envBool("TEST_OPENWYD_BOOL", tc.def); got != tc.want {
			t.Fatalf("envBool(%q, %v) = %v, want %v", tc.raw, tc.def, got, tc.want)
		}
	}
}

func TestValidateProductionConfig(t *testing.T) {
	cases := []struct {
		name       string
		env        string
		publicDemo bool
		pgDSN      string
		wantErr    bool
	}{
		{
			name:       "non-production allows public demo and openwyd_dev",
			env:        "development",
			publicDemo: true,
			pgDSN:      "postgres://openwyd:openwyd_dev@localhost:5432/openwyd?sslmode=disable",
			wantErr:    false,
		},
		{
			name:       "production rejects public demo",
			env:        "production",
			publicDemo: true,
			pgDSN:      "postgres://openwyd:Str0ngProdSecret!2026@postgres:5432/openwyd?sslmode=require",
			wantErr:    true,
		},
		{
			name:       "production rejects openwyd_dev in URL DSN",
			env:        "Production",
			publicDemo: false,
			pgDSN:      "postgres://openwyd:openwyd_dev@postgres:5432/openwyd?sslmode=disable",
			wantErr:    true,
		},
		{
			name:       "production rejects openwyd_dev in key-value DSN",
			env:        "production",
			publicDemo: false,
			pgDSN:      "host=postgres user=openwyd password=openwyd_dev dbname=openwyd",
			wantErr:    true,
		},
		{
			name:       "production rejects empty password",
			env:        "production",
			publicDemo: false,
			pgDSN:      "postgres://openwyd@postgres:5432/openwyd?sslmode=require",
			wantErr:    true,
		},
		{
			name:       "production accepts hardened config",
			env:        "production",
			publicDemo: false,
			pgDSN:      "postgres://openwyd:Str0ngProdSecret!2026@postgres:5432/openwyd?sslmode=require",
			wantErr:    false,
		},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			err := validateProductionConfig(tc.env, tc.publicDemo, tc.pgDSN)
			if tc.wantErr && err == nil {
				t.Fatalf("validateProductionConfig(%q, %v, %q) = nil, want error", tc.env, tc.publicDemo, tc.pgDSN)
			}
			if !tc.wantErr && err != nil {
				t.Fatalf("validateProductionConfig(%q, %v, %q) = %v, want nil", tc.env, tc.publicDemo, tc.pgDSN, err)
			}
		})
	}
}
