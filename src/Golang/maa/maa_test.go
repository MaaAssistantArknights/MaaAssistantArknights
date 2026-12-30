package maa

import "testing"

type stubTask struct{}

func (stubTask) Serialize() string {
	return "{}"
}

func TestAsstDestroyClearsHandleAndBlocksSubsequentCalls(t *testing.T) {
	origDestroy := asstDestroy
	origStart := asstStart
	origStop := asstStop
	origRunning := asstRunning
	origAppend := asstAppendTask
	origSetParams := asstSetTaskParams
	origConnect := asstConnect
	defer func() {
		asstDestroy = origDestroy
		asstStart = origStart
		asstStop = origStop
		asstRunning = origRunning
		asstAppendTask = origAppend
		asstSetTaskParams = origSetParams
		asstConnect = origConnect
	}()

	var destroyCalls int
	var destroyedHandle uintptr
	var postDestroyCalls int

	asstDestroy = func(a ...uintptr) (uintptr, uintptr, error) {
		destroyCalls++
		if len(a) > 0 {
			destroyedHandle = a[0]
		}
		return 0, 0, nil
	}
	failIfCalled := func(a ...uintptr) (uintptr, uintptr, error) {
		postDestroyCalls++
		return 1, 0, nil
	}
	asstStart = failIfCalled
	asstStop = failIfCalled
	asstRunning = failIfCalled
	asstAppendTask = failIfCalled
	asstSetTaskParams = failIfCalled
	asstConnect = failIfCalled

	m := &Maa{asstHandle: 0x1234}

	if err := m.AsstDestroy(); err != nil {
		t.Fatalf("first AsstDestroy returned error: %v", err)
	}
	if destroyCalls != 1 || destroyedHandle != 0x1234 {
		t.Fatalf("unexpected destroy calls=%d handle=%#x", destroyCalls, destroyedHandle)
	}
	if m.asstHandle != 0 {
		t.Fatalf("expected asstHandle to be cleared, got %#x", m.asstHandle)
	}

	if err := m.AsstDestroy(); err != nil {
		t.Fatalf("second AsstDestroy returned error: %v", err)
	}
	if destroyCalls != 1 {
		t.Fatalf("expected idempotent AsstDestroy, got %d calls", destroyCalls)
	}

	if m.AsstStart() {
		t.Fatal("expected AsstStart to fail after destroy")
	}
	if m.AsstStop() {
		t.Fatal("expected AsstStop to fail after destroy")
	}
	if m.AsstRunning() {
		t.Fatal("expected AsstRunning to be false after destroy")
	}
	if _, err := m.AsstAppendTask(StartUp, stubTask{}); err != ErrorAsstAppendTask {
		t.Fatalf("expected ErrorAsstAppendTask after destroy, got %v", err)
	}
	if m.AsstSetTaskParams(1, stubTask{}) {
		t.Fatal("expected AsstSetTaskParams to fail after destroy")
	}
	if err := m.AsstConnect("adb", "127.0.0.1:5555", "General"); err != ErrorAsstConnect {
		t.Fatalf("expected ErrorAsstConnect after destroy, got %v", err)
	}
	if postDestroyCalls != 0 {
		t.Fatalf("expected zero native calls after destroy, got %d", postDestroyCalls)
	}
}
