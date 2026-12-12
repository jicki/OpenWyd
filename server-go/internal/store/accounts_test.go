package store

import "testing"

func TestDummyArgon2idHashIsValidPHC(t *testing.T) {
	ok, err := VerifyPasswordArgon2id(dummyArgon2idHash, "any-candidate")
	if err != nil {
		t.Fatalf("VerifyPasswordArgon2id(dummyArgon2idHash) returned error: %v", err)
	}
	if ok {
		t.Fatalf("VerifyPasswordArgon2id(dummyArgon2idHash) unexpectedly matched")
	}
}
