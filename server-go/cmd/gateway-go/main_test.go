package main

import (
	"reflect"
	"testing"
	"time"
)

func TestEnvCSV(t *testing.T) {
	t.Setenv("OPENWYD_TEST_ORIGINS", " https://a.example.com , , https://b.example.com:8443 ")
	got := envCSV("OPENWYD_TEST_ORIGINS")
	want := []string{"https://a.example.com", "https://b.example.com:8443"}
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("envCSV = %#v, want %#v", got, want)
	}

	t.Setenv("OPENWYD_TEST_ORIGINS_EMPTY", "   ")
	if got := envCSV("OPENWYD_TEST_ORIGINS_EMPTY"); got != nil {
		t.Fatalf("envCSV(blank) = %#v, want nil", got)
	}
}

func TestEnvDuration(t *testing.T) {
	t.Setenv("OPENWYD_TEST_DUR_VALID", "45s")
	if got := envDuration("OPENWYD_TEST_DUR_VALID", 30*time.Second); got != 45*time.Second {
		t.Fatalf("envDuration(45s) = %v, want 45s", got)
	}

	t.Setenv("OPENWYD_TEST_DUR_INVALID", "not-a-duration")
	if got := envDuration("OPENWYD_TEST_DUR_INVALID", 30*time.Second); got != 30*time.Second {
		t.Fatalf("envDuration(invalid) = %v, want default 30s", got)
	}
}
