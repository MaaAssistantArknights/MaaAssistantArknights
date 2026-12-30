package db

import "testing"

func TestSetAfterClear(t *testing.T) {
	cache := New()
	cache.Set("Fight", 1)
	cache.Clear()
	if !cache.Empty() || len(cache.Values()) != 0 {
		t.Fatal("cleared cache still contains tasks")
	}

	cache.Set("Fight", 2)
	if id, ok := cache.Get("Fight"); !ok || id != 2 {
		t.Fatalf("expected task 2 after clear, got %v", id)
	}
}
