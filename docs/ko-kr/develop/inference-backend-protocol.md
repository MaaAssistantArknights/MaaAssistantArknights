---
order: 10
icon: mdi:api
---

# 추론 백엔드 프로토콜 (실험적)

이 페이지는 MAA 호스트와 네이티브 추론 백엔드 확장 사이의 최소 프로토콜을 정의합니다. 현재 범용 ABI 버전은 `1`이며 `MaaBackendApi.h`를 구현하는 Windows / Linux x64 확장에 적용됩니다. OpenVINO 확장은 현재 참조 구현이며 프로토콜 자체는 아닙니다.

설치 및 장치 선택은 [OpenVINO 가속](./openvino-acceleration.md)을 참고하세요.

## 목표와 경계

프로토콜은 다음 네 가지를 다룹니다.

1. 호스트가 백엔드 확장을 발견, 검증, 로드하는 방법;
2. 확장이 장치, 기능, 추론 세션을 노출하는 방법;
3. 입력 텐서, 출력 버퍼, 배타적 장치 잠금의 소유권;
4. 버전 불일치, 장치 사용 불가, 로드 실패 시 안전한 폴백.

모델 형식, 추론 엔진, GUI 문구, 백엔드별 설정은 규정하지 않습니다. 백엔드는 자체 런타임, 드라이버, 캐시 디렉터리를 사용할 수 있지만 엔진별 의존성을 메인 패키지에 포함해서는 안 됩니다.

## manifest v1

확장 루트의 `manifest.json`이 유일한 진입점입니다. 예:

```json
{
  "schema_version": 1,
  "backend_id": "openvino",
  "library": "MaaOpenVino.dll",
  "backend_abi_version": 1,
  "arch": "x64",
  "runtime_version": "2026.1.0",
  "capabilities": [
    "onnx",
    "ocr_det",
    "ocr_rec",
    "dynamic_batch",
    "device_info",
    "exclusive_lock",
    "model_introspection"
  ],
  "preload": [
    "tbb12.dll",
    "openvino.dll"
  ]
}
```

필수 필드:

- `backend_id`: `[A-Za-z0-9_-]`로 구성된 1~64자 안정 식별자. 호스트는 런타임 `maa_backend_id()`와 일치해야 합니다.
- `library`: 경로 구분자나 드라이브 문자 없이 확장 DLL / SO의 순수 파일 이름.

  플랫폼에 맞는 라이브러리 접미사를 사용합니다. Windows는 `.dll`, Linux는 `.so`이며 파일 이름에는 경로를 포함하지 않습니다.  

  OpenVINO 패키지의 플랫폼별 파일 이름은 다음과 같습니다. Windows는 `MaaOpenVino.dll`, `openvino.dll`, `openvino_onnx_frontend.dll`, `openvino_intel_cpu_plugin.dll`, `openvino_intel_npu_plugin.dll`, `openvino_intel_npu_compiler.dll`, `tbb12.dll`, `tbbbind_2_5.dll`을 사용하고, Linux는 `libMaaOpenVino.so`, `libopenvino.so*`, `libopenvino_onnx_frontend.so*`, `libopenvino_intel_cpu_plugin.so*`, `libopenvino_intel_npu_plugin.so*`, `libopenvino_intel_npu_compiler.so*`, `libtbb.so*`, `libtbbbind*.so*`를 사용합니다. Linux manifest에서는 공유 라이브러리를 확장 디렉터리에서 찾으므로 `preload`는 빈 배열로 둡니다.

Linux manifest에서는 library와 preload를 다음과 같이 설정합니다.

```json
{
  "library": "libMaaOpenVino.so",
  "preload": []
}
```

- `backend_abi_version`: `MAA_BACKEND_ABI_VERSION`과 같아야 하며 현재 `1`.
- `capabilities`: 기능 이름 배열. 런타임 `maa_backend_capabilities()`와 정확히 일치해야 합니다. ABI v1의 유효 이름은 `onnx`, `ocr_det`, `ocr_rec`, `dynamic_batch`, `device_info`, `exclusive_lock`, `model_introspection`입니다.

선택 필드:

- `schema_version`: 매니페스트 스키마 버전. 지정 시 `1`이어야 합니다.
- `arch`: `x64` 또는 `arm64`; 지정 시 호스트 아키텍처와 일치해야 합니다.

  이번 변경의 OpenVINO 패키지는 x64만 대상으로 합니다. `arm64`는 해당 arm64 바이너리를 실제로 제공하는 백엔드에서만 유효합니다.  
- `runtime_version`: 로그용 런타임 버전.
- `preload`: 메인 라이브러리 전에 순서대로 미리 로드할 순수 파일 이름. 파일 누락은 경고로 기록하며 메인 라이브러리 로드를 건너뛰지 않아야 합니다.

로더는 경로 traversal, 필수 필드 누락, 알 수 없는 기능, ABI 불일치, 아키텍처 불일치, 런타임 ID 불일치, 필수 내보내기 누락을 거부합니다.

## 필수 내보내기

모든 범용 백엔드는 다음 16개 C 심볼을 내보내야 합니다.

```text
maa_backend_abi_version
maa_backend_id
maa_backend_capabilities
maa_backend_init
maa_backend_shutdown
maa_backend_devices
maa_backend_probe
maa_backend_device_info
maa_backend_device_unavailable
maa_backend_mark_device_unavailable
maa_backend_lock_acquire
maa_backend_lock_release
maa_backend_session_create
maa_backend_session_infer
maa_backend_session_release
maa_backend_output_free
```

`model_introspection` 기능을 선언한 경우 `maa_backend_session_input_shape`와 `maa_backend_session_metadata`도 함께 내보내야 합니다.

호스트는 `MaaBackendApi.h`에 선언된 시그니처로만 호출하며 파일 이름, 디렉터리 이름, 백엔드별 설정으로 동작을 추측하지 않습니다.

## 수명 주기

1. 로더는 manifest를 읽고 필드와 경로를 검증하고 `preload`를 미리 로드한 뒤 `library`를 로드합니다.
2. 로더는 16개 심볼을 확인하고 `maa_backend_abi_version()`과 `maa_backend_id()`로 ID를 재확인합니다.
3. 로드 성공 후 호스트는 `maa_backend_init()`을 한 번 호출합니다. 확장은 이때 런타임을 초기화합니다.
4. 장치 열거, 프로브, 장치 정보, 잠금, 세션 작업은 `init` 성공 후에만 호출됩니다.
5. MAA는 스레드가 종료될 때 출력 버퍼를 해제할 수 있도록 라이브러리를 유지합니다. 독립 호스트는 모든 호출을 마치고 버퍼와 세션을 해제한 뒤 `maa_backend_shutdown()`을 호출해야 합니다.
6. 로드 실패, ID 불일치, 기능 불일치 시 호스트는 라이브러리를 닫고 다른 사용 가능한 백엔드로 폴백합니다. 확장은 실패 경로에서 호스트를 종료해서는 안 됩니다.

## 메모리와 스레드

- `MaaBackendTensorView.data`는 호출자가 소유하며 확장은 해당 `session_infer` 호출 동안만 읽을 수 있습니다.
- `MaaBackendOutputBuffer`는 호출자가 0으로 초기화해야 합니다. 출력 `data`는 확장이 할당하고 소유하며 호출자는 `maa_backend_output_free()`로만 해제할 수 있습니다.
- `maa_backend_output_free()`는 null 포인터와 0 초기화 구조를 허용하고 반복 호출 가능해야 합니다. 해제 후 `data`, `element_count`, `capacity`, `rank`를 지웁니다.
- 동일 세션 핸들의 `session_infer`는 확장이 직렬화합니다. 다른 세션은 병렬 실행할 수 있습니다. 장치 수준 배타 잠금은 백엔드가 구현하며 호출자는 `lock_acquire` / `lock_release`로 소유를 표현합니다.
- 서로 다른 세션은 동시에 만들고 해제할 수 있습니다. 확장에서 공유 상태를 동기화해야 합니다.

## 오류 의미

- 실패 가능한 내보내기는 `MaaBackendStatus`를 반환합니다. `MAA_BACKEND_OK`는 성공이며 다른 값은 헤더 정의를 따릅니다.
- `err_buf` / `err_cap`은 선택적 UTF-8 진단 버퍼입니다. 구현은 안전하게 잘라내고 `\0`으로 종료하며 민감 정보를 쓰지 않아야 합니다.
- 어떤 예외도 C ABI 경계를 넘으면 안 됩니다. 각 내보내기는 함수 내부에서 예외를 잡아 상태 코드로 변환해야 합니다. `void` 내보내기는 잡은 뒤 그대로 반환합니다.
- 실패 시 반초기화 세션, 해제되지 않은 출력 포인터, 해제되지 않은 장치 잠금을 남겨서는 안 됩니다.

## 버전과 호환성

- `MAA_BACKEND_ABI_VERSION`은 프로토콜 버전이며 MAA 패키지 버전이 아닙니다. 현재는 `1`만 동결되어 있습니다.
- 구조체 레이아웃, 함수 시그니처, 필수 내보내기 집합, 호출 의미를 바꾸면 비호환이며 ABI 버전을 올리고 호스트가 명시적으로 수용해야 합니다.
- 비호환 버전은 로드를 거부하고 이유를 기록해야 하며 이전 해석으로 조용히 강등해서는 안 됩니다.
- 확장 패키지는 범용 `maa_backend_*` 심볼만 내보냅니다.
- 확장 패키지 버전은 프로토콜 버전과 독립적으로 기록합니다.

## 적합성 검사

저장소는 `tools/BackendAbiCheck/backend_abi_check.py`를 제공합니다. 검사기는 manifest를 읽고 필수 필드, 경로 안전, 기능 이름, 내보내기 표를 검증하며 선택적으로 기능, 장치 열거, 프로브를 호출합니다.

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir <확장-디렉터리> --device CPU
```

종료 코드 `0`은 프로토콜 검사 통과, 0이 아니면 manifest, 내보내기, 프로브 실패를 뜻합니다. 검사기는 게임 내 체인 테스트를 대체하지 않으며 호스트의 프로덕션 폴백 정책도 바꾸지 않습니다.
