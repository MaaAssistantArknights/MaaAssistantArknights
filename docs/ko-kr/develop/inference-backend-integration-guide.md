---
order: 11
icon: mdi:book-open-variant
---

# 추론 백엔드 연결 가이드 (실험적)

이 가이드는 네이티브 추론 백엔드를 추가하는 개발자를 위해, 엔진 의존성을 MAA 메인 패키지로 가져오지 않고 `MaaBackendApi.h`의 범용 C ABI를 구현하고 확장을 패키징하여 프로토콜 검사를 통과하는 방법을 설명합니다. 함수별 계약은[추론 백엔드 ABI 참조](./inference-backend-abi-reference.md), 프로토콜 요약은[추론 백엔드 프로토콜](./inference-backend-protocol.md)을 참조하세요.

::: tip  
범용 ABI의 현재 버전은 `1`이며 실험적 인터페이스입니다. 새 백엔드는 `MaaBackendApi.h`에 정의된 범용 C ABI를 직접 구현해야 합니다. OpenVINO 확장은 범용 심볼만 내보냅니다.  
:::

## 대상 독자

- 자체 네이티브 추론 런타임을 MAA의 독립 확장으로 제공하려는 개발자.
- MAA 메인 패키지를 수정하거나 엔진 동적 라이브러리 의존성을 추가하지 않고 CPU / NPU / GPU 추론을 교체하려는 프로젝트.
- 현재 테스트 대상은 Windows x64와 Linux x64입니다. 로더는 `arm64`도 인식하지만 ARM64는 현재 지원 보장 범위가 아닙니다.

호스트는 확장 로드, 장치 열거, 세션 스케줄만 담당합니다. 모델 형식, 실행 공급자, 장치 선택, 캐시 배치, 런타임 의존성은 백엔드가 소유합니다.

## 현재 연결 지점

범용 로더 `BackendPlugin`은 manifest에 따라 모든 준수 네이티브 라이브러리를 로드할 수 있지만, 현재 브랜치에서 이를 호출하는 호스트 진입점은 OpenVINO의 `OpenVinoPlugin`뿐입니다. 새 백엔드의 ABI와 확장 패키지는 독립적으로 개발하고 검증할 수 있지만, GUI 설정이나 작업 체인에서 자동 선택하려면 호스트 측 레지스트리, 설정 항목, 구성 마이그레이션도 필요합니다. 확장 라이브러리 하나로 완결되지 않습니다.

디렉터리 이름을 `extensions/<backend_id>`로 만든다고 현재 호스트가 자동으로 발견한다고 가정하지 마세요. 해당 호스트 진입점이 이미 있는지 확인하거나 호스트 변경도 같은 기여에 포함하세요.

## 확장 디렉터리

권장 구조:

```text
extensions/
└── example/
    ├── manifest.json
    ├── MaaExampleBackend.dll
    ├── example_runtime.dll
    └── plugins.xml          # 선택 사항, 백엔드 전용 설정
```

Linux에서는 `.dll`을 `.so`로 바꿉니다. `manifest.json`, 메인 라이브러리, `preload`에 나열한 파일은 모두 같은 디렉터리에 있어야 합니다. `library`와 `preload`는 경로 구분자, 드라이브 문자, `..`가 없는 순수 파일 이름만 사용합니다.

## manifest v1

manifest는 로더가 백엔드를 식별하는 유일한 진입점입니다. 최소 예:

```json
{
  "backend_id": "example",
  "library": "MaaExampleBackend.dll",
  "backend_abi_version": 1,
  "arch": "x64",
  "runtime_version": "1.0.0",
  "capabilities": [
    "onnx",
    "device_info"
  ],
  "preload": [
    "example_runtime.dll"
  ]
}
```

필드 규칙:

| 필드 | 필수 | 설명 |
| --- | --- | --- |
| `backend_id` | 예 | `[A-Za-z0-9_-]`로 구성된 1~64자 안정 ID. `maa_backend_id()`와 일치해야 함 |
| `library` | 예 | 메인 라이브러리 순수 파일 이름. Windows는 `.dll`, Linux는 `.so` |
| `backend_abi_version` | 예 | `MAA_BACKEND_ABI_VERSION`과 같아야 하며 현재 `1` |
| `capabilities` | 예 | 기능 이름 배열. `maa_backend_capabilities()`와 정확히 일치해야 함 |
| `schema_version` | 아니요 | 매니페스트 스키마 버전. 지정 시 `1`이어야 함 |
| `arch` | 아니요 | `x64` 또는 `arm64`. 지정 시 호스트와 일치해야 함 |
| `runtime_version` | 아니요 | 로그용 런타임 버전 문자열 |
| `preload` | 아니요 | 메인 라이브러리 전에 순서대로 로드할 순수 파일 이름 |

기능 이름과 비트:

| 이름 | 비트 | 의미 |
| --- | --- | --- |
| `onnx` | `1 << 0` | ONNX 모델 세션 |
| `ocr_det` | `1 << 1` | OCR 검출 |
| `ocr_rec` | `1 << 2` | OCR 인식 |
| `dynamic_batch` | `1 << 3` | 동적 batch / 동적 차원 |
| `device_info` | `1 << 4` | 장치 정보 조회 |
| `exclusive_lock` | `1 << 5` | 장치 배타 잠금 |
| `model_introspection` | `1 << 6` | 모델 기본 입력 형상 추론 및 메타데이터 조회(`maa_backend_session_input_shape`, `maa_backend_session_metadata` 내보내기 필수) |

실제로 구현한 기능만 선언하세요. manifest 기능과 런타임 반환값이 다르면 로더가 로드를 거부합니다. 런타임에 기능을 추측하는 것보다 안전합니다.

## 16개 내보내기

모든 백엔드는 다음 16개 C 심볼을 내보내야 합니다. 시그니처와 인자는 `MaaBackendApi.h`를 따르며 참조 문서에서 각각 설명합니다.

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

구현 요점:

- `extern "C"`로 내보내 C++ 이름 맹글링을 피합니다. Linux에서는 기본 가시성을 보장합니다.
- 실패 가능한 함수는 `MaaBackendStatus`를 반환합니다. `void` 함수는 내부에서 예외를 잡고 반환합니다.
- C++ 예외가 ABI 경계를 넘지 않아야 합니다. `std::string`, `std::vector` 등은 구현 내부에만 사용합니다.
- `maa_backend_id()`는 프로세스 수명 동안 유효한 정적 문자열을 반환합니다. 호출마다 임시 `std::string`을 만들지 마세요.
- `maa_backend_abi_version()`은 컴파일 상수를 반환하며 런타임 설정에 의존하지 않습니다.
- 장치 ID, 모델 경로, 캐시 디렉터리, 오류 텍스트는 UTF-8 C 문자열입니다.

## 빌드와 심볼

독립 CMake 타깃으로 빌드하고 범용 헤더 디렉터리를 include path에 추가합니다:

```cmake
add_library(MaaExampleBackend SHARED
    MaaExampleBackend.cpp
)

target_compile_definitions(MaaExampleBackend PRIVATE MAA_BACKEND_EXPORTS)
target_include_directories(MaaExampleBackend PRIVATE
    ${CMAKE_SOURCE_DIR}/src/MaaBackendApi/include
)
```

`MAA_BACKEND_EXPORTS`는 Windows에서 `MaaBackendApi.h`가 `__declspec(dllexport)`를 사용하게 합니다. 확장에 `MaaCore`를 링크하지 마세요. 범용 ABI는 순수 C 계약이며 확장은 표준 C/C++ 런타임과 자체 추론 런타임만 필요로 합니다.

빌드 후 내보내기 표를 확인합니다:

```powershell
dumpbin /exports build\bin\RelWithDebInfo\extensions\example\MaaExampleBackend.dll
```

Linux에서는:

```bash
nm -D --defined-only libMaaExampleBackend.so
```

16개 `maa_backend_*`가 모두 존재하고 `extern "C"` 누락으로 인한 이름 맹글링이 없는지 확인합니다.

## 수명 주기와 호출 순서

1. 로더가 manifest를 읽고 필드, 경로, 아키텍처, preload를 검증합니다.
2. `preload`를 순서대로 로드한 뒤 메인 라이브러리를 로드합니다.
3. 16개 심볼을 확인하고 ABI 버전, `backend_id`, 기능 비트를 재검증합니다.
4. 로드 성공 후 호스트가 `maa_backend_init()`을 한 번 호출합니다. 확장은 여기서 런타임을 초기화하고 `backend_config_utf8`을 읽고 장치를 준비합니다.
5. 장치 열거, 장치 정보, probe, 잠금, 세션 작업은 `init` 성공 후에만 호출됩니다.
6. 백엔드 중지 시 호스트가 `maa_backend_shutdown()`을 한 번 호출합니다. 확장은 세션, 런타임, 캐시 핸들을 해제합니다.

`init`의 `cache_root_utf8`은 호스트가 제공하는 쓰기 가능한 캐시 루트이며 디스크 캐시를 쓰지 않을 때는 `NULL`이거나 비어 있을 수 있습니다. `backend_config_utf8`은 비어 있을 수 있고 기본 설정을 의미합니다. 캐시는 백엔드 전용 하위 디렉터리에 구성하고 MAA 설치 루트에 쓰지 마세요.

범용 로더 자체는 `init`을 호출하지 않습니다. OpenVINO 참조 구현은 `OpenVinoPlugin`이 로드 성공 후 호출합니다. 새 백엔드는 호스트 진입점이 이 단계를 명시적으로 수행해야 하며, 그렇지 않으면 이후 장치 작업이 실패합니다.

## 장치와 probe

`maa_backend_devices()`는 고정 용량 `MaaBackendDeviceList`를 채우고 최대 `MAA_BACKEND_MAX_DEVICES`개를 반환합니다. 각 ID는 끝의 `\0`을 포함해 64바이트 용량을 가지며, 유효 문자는 최대 63자입니다. 반환한 ID는 `probe`, `device_info`, 잠금 함수, `session_create`에서 다시 허용되어야 합니다.

`maa_backend_probe()`는 작은 실제 추론을 실행해 장치가 실제로 동작하는지 확인합니다. 드라이버 파일 존재만 확인해서는 안 됩니다. 실패 시 `MAA_BACKEND_ERR_PROBE_FAILED`, 장치 비활성 시 `MAA_BACKEND_ERR_DEVICE_DISABLED`를 반환합니다. 호스트가 CPU / NPU를 병렬 probe할 수 있으므로 전역 직렬 잠금에 의존하지 마세요.

`maa_backend_device_info()`는 `MaaBackendDeviceInfo`를 채웁니다. `name`, `driver_version`, `available`은 진단용입니다. 정보 조회를 구현하지 않는 백엔드는 `device_info` 기능을 선언하지 않아도 되지만 함수는 반드시 내보내야 합니다.

`maa_backend_mark_device_unavailable()`는 프로세스 내 회로 차단기이며 디스크에 영속화하지 않습니다. 하드웨어 또는 드라이버 장애 후 호스트나 백엔드가 표시합니다. `maa_backend_device_unavailable()`이 0이 아니면 해당 장치는 이 프로세스에서 더 이상 사용하지 않습니다.

## 세션과 메모리

`maa_backend_session_create()`는 모델 경로, 장치 ID, 선택적 캐시 하위 디렉터리, 입력 형상을 받습니다. `input_shape`의 양수는 고정 차원, `0`은 동적 차원이며 `model_introspection`을 지원하면 `input_shape == NULL` 및 `rank == 0`으로 모델 기본 입력 형상을 추론할 수 있습니다. 실패 시 `*out_handle`을 `0`으로 설정하고 반초기화 핸들을 남기지 마세요.

`maa_backend_session_infer()`의 입력 뷰는 호출자가 소유하며 백엔드는 해당 호출 동안만 읽을 수 있습니다. `MaaBackendOutputBuffer`는 호출자가 0으로 초기화해야 합니다. 출력 `data`는 백엔드가 할당하고 소유하며 호출자는 `maa_backend_output_free()`로만 해제할 수 있습니다.

`maa_backend_output_free()`는 null과 0 초기화 구조를 허용하고 반복 호출 가능해야 합니다. 해제 후 `data`, `element_count`, `capacity`, `rank`를 지웁니다. 출력 rank가 `MAA_BACKEND_MAX_OUTPUT_RANK`를 넘으면 실패를 반환하고 `shape` 경계를 넘어 쓰지 마세요.

`maa_backend_session_infer()`의 `caller_holds_lock`이 0이 아니면 호출자가 `lock_acquire`로 장치 잠금을 이미 보유한 것이며 백엔드는 내부 잠금을 생략합니다. 배타 장치에서는 acquire / release를 같은 스레드에서 쌍으로 호출하여 스레드 바인딩 뮤텍스를 다른 스레드에서 해제하지 않도록 합니다.

`maa_backend_session_release()`의 `abandon_if_exclusive`가 0이 아니면 장치가 멈췄을 수 있으므로 대기를 포기하고 세션을 해제합니다. 일반 경로에서는 `0`을 전달합니다.

## 오류와 폴백

- 빈 인자, 잘못된 ID, 잘못된 shape: `MAA_BACKEND_ERR_INVALID_ARG`.
- 장치 비활성: `MAA_BACKEND_ERR_DEVICE_DISABLED`.
- 잠금 시간 초과: `MAA_BACKEND_ERR_LOCK_TIMEOUT`.
- 모델 컴파일/로드 실패: `MAA_BACKEND_ERR_COMPILE_FAILED`.
- 추론 실패: `MAA_BACKEND_ERR_INFER_FAILED`.
- 지원하지 않는 장치 또는 기능: `MAA_BACKEND_ERR_NOT_SUPPORTED`.
- 초기화 실패: `MAA_BACKEND_ERR_INIT_FAILED`.
- probe 실패: `MAA_BACKEND_ERR_PROBE_FAILED`.

`err_buf` / `err_cap`은 선택적 UTF-8 진단 버퍼입니다. 용량 안으로 자르고 `\0`으로 끝내며 비밀 키, 전체 모델 경로, 기타 민감 정보를 쓰지 마세요. 오류 텍스트는 로그용이며 상위 계층이 고정 문구를 API로 파싱해서는 안 됩니다.

로드 실패, ABI 불일치, 기능 불일치, 초기화 실패 시 호스트는 확장을 닫고 다른 사용 가능한 백엔드로 폴백합니다. 확장은 `exit`, `abort`, 호스트 프로세스 종료를 호출해서는 안 됩니다.

## 패키징과 릴리스

- 확장 패키지에는 `manifest.json`, 메인 라이브러리, `preload` 파일, 필요한 런타임 구성 요소만 포함합니다. PDB, 테스트 캐시, 개발 머신 절대 경로를 포함하지 마세요.
- 메인 패키지 업데이트 시 `extensions/`를 보존해야 하며 확장 패키지는 `MaaCore.dll` / `libMaaCore.so`를 덮어쓰지 않아야 합니다.
- Windows와 Linux를 별도로 패키징하고 파일 이름, `library`, `preload`를 대상 플랫폼에 맞춥니다.
- 확장 패키지 버전과 `MAA_BACKEND_ABI_VERSION`은 독립적으로 기록합니다. 프로토콜 버전 변경은 패키지 버전 변경이 아닙니다.
- 릴리스 전에 깨끗한 디렉터리에 압축을 풀어 테스트하고 개발 빌드 트리에서만 검증하지 마세요.

## 검증 절차

먼저 프로토콜 검사를 실행합니다:

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir build\bin\RelWithDebInfo\extensions\example --device CPU
```

성공 출력 예:

```text
BACKEND_ABI_OK id=example abi=1 capabilities=0x11 devices=CPU selected=CPU
```

검사기는 manifest, 경로 안전, 16개 내보내기, 기능 비트, init, 장치 열거, 선택적 probe를 다루며 추론 세션은 생성하지 않습니다. 세션 경로는 별도로 테스트합니다:

1. 고정 shape로 세션을 만들고 `out_handle`이 0이 아닌지 확인합니다.
2. 알려진 입력으로 추론하고 `element_count`, `rank`, `shape`가 모델 출력과 일치하는지 확인합니다.
3. `output_free`를 반복 호출하고 포인터, 용량, rank가 지워지는지 확인합니다.
4. 세션을 해제하고 이중 해제나 충돌이 없는지 확인합니다.
5. 잘못된 manifest, 누락 내보내기, ABI 불일치, 기능 비트 불일치의 부정 사례를 만들어 호스트가 충돌하지 않고 로드를 거부하는지 확인합니다.

마지막으로 실제 작업 체인에서 장치 probe, CPU 폴백, GPU/NPU 전환, 확장 누락 동작을 확인합니다. 프로토콜 검사 통과는 게임 체인 합격이 아닙니다.

## 연결 체크리스트

- [ ] `backend_id`가 manifest 및 `maa_backend_id()`와 일치합니다. 디렉터리 이름에 `backend_id`를 사용하는 것은 패키징 관례일 뿐입니다.
- [ ] 16개 내보내기가 모두 존재하고 이름이 맹글링되지 않은 C 심볼입니다.
- [ ] manifest의 `capabilities`와 런타임 반환값이 정확히 일치합니다.
- [ ] `init` / `shutdown`이 부분 초기화 실패를 처리하고 호스트를 종료하지 않습니다.
- [ ] 모든 장치 ID가 장치 함수와 세션 함수에서 허용됩니다.
- [ ] 입력 뷰를 호출 후 보관하지 않습니다.
- [ ] 출력 버퍼가 백엔드 소유이고 `output_free`로 해제되며 0 초기화가 동작합니다.
- [ ] 예외가 C ABI 경계를 넘지 않습니다.
- [ ] 패키지에 PDB, 절대 경로, 메인 패키지 파일이 없습니다.
- [ ] 프로토콜, 세션, 부정 사례, 실제 작업 체인 테스트가 기록됩니다.
