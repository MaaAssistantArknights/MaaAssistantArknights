---
order: 12
icon: mdi:code-braces
---

# 추론 백엔드 ABI 참조 (실험적)

이 페이지는 범용 추론 백엔드 확장을 구현하는 개발자를 위한 `MaaBackendApi.h` 규범 설명입니다. 저장소의 헤더가 최종 사실이며 이 페이지와 헤더가 충돌하면 헤더를 따릅니다. 설정, manifest, 패키징은[추론 백엔드 연결 가이드](./inference-backend-integration-guide.md), 프로토콜 요약은[추론 백엔드 프로토콜](./inference-backend-protocol.md)을 참조하세요.

::: warning  
현재 ABI 버전은 `1`입니다. 구조체 레이아웃, 함수 시그니처, 필수 내보내기 집합 또는 호출 의미를 비호환하게 변경하면 `MAA_BACKEND_ABI_VERSION`을 올려야 합니다. 호스트가 이전 레이아웃으로 새 라이브러리를 읽어서는 안 됩니다.  
:::

## 헤더와 내보내기 매크로

확장 소스 파일에서 내보내기 매크로를 정의한 뒤 헤더를 포함합니다:

```c
#define MAA_BACKEND_EXPORTS
#include "MaaBackendApi.h"
```

`MaaBackendApi.h`는 Windows에서 `MAA_BACKEND_API`를 `__declspec(dllexport)`로, Linux에서 `__attribute__((visibility("default")))`로 확장합니다. 모든 내보내기는 `extern "C"` 블록 안에 있어야 합니다. C++ 구현은 자체 런타임 헤더를 포함할 수 있지만 ABI 시그니처에 C++ 타입을 넣어서는 안 됩니다.

## 상수

| 이름 | 값 | 설명 |
| --- | --- | --- |
| `MAA_BACKEND_ABI_VERSION` | `1u` | 범용 ABI 버전 |
| `MAA_BACKEND_DEVICE_NAME_CAP` | `128` | 장치 이름 문자 용량 |
| `MAA_BACKEND_DEVICE_ID_CAP` | `64` | 장치 ID 문자 용량 |
| `MAA_BACKEND_MAX_DEVICES` | `16` | 장치 목록 최대 항목 수 |
| `MAA_BACKEND_MAX_OUTPUT_RANK` | `8` | 출력 shape 최대 rank |

`MAA_BACKEND_DEVICE_NAME_CAP`과 `MAA_BACKEND_DEVICE_ID_CAP`은 종료 `\0`을 포함합니다. 쓸 때 해당 바이트를 남겨야 합니다.

## 기본 타입

### `MaaBackendCapabilities`

`uint64_t` 비트셋입니다. 현재 정의:

| 매크로 | 비트 | 의미 |
| --- | --- | --- |
| `MAA_BACKEND_CAP_ONNX` | `1 << 0` | ONNX 모델 세션 |
| `MAA_BACKEND_CAP_OCR_DET` | `1 << 1` | OCR 검출 |
| `MAA_BACKEND_CAP_OCR_REC` | `1 << 2` | OCR 인식 |
| `MAA_BACKEND_CAP_DYNAMIC_BATCH` | `1 << 3` | 동적 batch / 동적 차원 |
| `MAA_BACKEND_CAP_DEVICE_INFO` | `1 << 4` | 장치 정보 |
| `MAA_BACKEND_CAP_EXCLUSIVE_LOCK` | `1 << 5` | 장치 배타 잠금 |
| `MAA_BACKEND_CAP_MODEL_INTROSPECTION` | `1 << 6` | 모델 기본 입력 형상 추론 및 메타데이터 조회 |

기능 비트는 manifest `capabilities` 배열과 정확히 일치해야 하며 불일치 시 로더가 거부합니다.

### `MaaBackendStatus`

| 값 | 이름 | 의미 |
| --- | --- | --- |
| `0` | `MAA_BACKEND_OK` | 성공 |
| `1` | `MAA_BACKEND_ERR_INVALID_ARG` | null 인자, 잘못된 ID, 잘못된 shape 등 |
| `2` | `MAA_BACKEND_ERR_LOCK_TIMEOUT` | 장치 잠금 시간 초과 |
| `3` | `MAA_BACKEND_ERR_COMPILE_FAILED` | 모델 읽기, 컴파일, 세션 생성 실패 |
| `4` | `MAA_BACKEND_ERR_INFER_FAILED` | 추론 실패 |
| `5` | `MAA_BACKEND_ERR_DEVICE_DISABLED` | 장치 비활성 |
| `6` | `MAA_BACKEND_ERR_NOT_SUPPORTED` | 지원하지 않는 장치 또는 기능 |
| `7` | `MAA_BACKEND_ERR_INIT_FAILED` | 런타임 초기화 실패 |
| `8` | `MAA_BACKEND_ERR_BUFFER_TOO_SMALL` | 출력/진단 버퍼 부족, 예약 |
| `9` | `MAA_BACKEND_ERR_PROBE_FAILED` | probe 실패 |

상태 값은 언어 간 계약입니다. 정의되지 않은 값을 추가해서는 안 됩니다. 새 상태는 ABI 변경이며 헤더와 호스트 매핑을 동기화해야 합니다.

### `MaaBackendSessionHandle`

불투명 `uint64_t` 핸들입니다. `0`은 유효하지 않습니다. 백엔드는 임의의 0이 아닌 값을 할당할 수 있지만 `session_release` 후에는 유효하지 않아야 합니다. 핸들은 포인터가 아니며 역참조해서는 안 됩니다.

### `MaaBackendTensorView`

| 필드 | 타입 | 의미 |
| --- | --- | --- |
| `data` | `const float*` | 호출자가 소유하는 입력 데이터 |
| `element_count` | `size_t` | 전체 요소 수 |
| `shape` | `const int64_t*` | 호출자가 소유하는 차원 배열 |
| `rank` | `size_t` | 차원 수, 0보다 커야 함 |

백엔드는 해당 `session_infer` 호출 동안만 읽을 수 있습니다. 이후 호출을 위해 포인터를 보관해서는 안 됩니다.

### `MaaBackendOutputBuffer`

| 필드 | 타입 | 의미 |
| --- | --- | --- |
| `data` | `float*` | 백엔드가 할당하고 소유하는 출력 데이터 |
| `element_count` | `size_t` | 실제 출력 요소 수 |
| `capacity` | `size_t` | 할당된 용량(요소 수) |
| `shape` | `int64_t[8]` | 출력 차원 |
| `rank` | `size_t` | 출력 rank, `8` 이하 |

호출자는 구조체 전체를 0으로 초기화해야 합니다. `capacity`가 부족하면 새 버퍼 할당에 성공한 뒤 이전 포인터를 해제합니다. `bad_alloc`이 dangling 포인터를 남겨서는 안 됩니다. 호출자는 `maa_backend_output_free()`로만 해제할 수 있습니다.

### `MaaBackendDeviceInfo`

| 필드 | 타입 | 의미 |
| --- | --- | --- |
| `name` | `char[128]` | UTF-8 표시 이름, 종료 `\0` 포함 |
| `driver_version` | `uint32_t` | 숫자 드라이버 버전, 모르면 `0` |
| `available` | `int32_t` | 0이 아니면 현재 사용 가능 |
| `reserved` | `int32_t` | 예약, `0` 기록 |

### `MaaBackendDeviceList`

| 필드 | 타입 | 의미 |
| --- | --- | --- |
| `device_ids` | `char[16][64]` | 장치 ID 배열, 각 항목은 종료 `\0` 포함 |
| `count` | `size_t` | 유효 항목 수, 최대 `16` |

## 내보내기 시그니처

다음 v1 시그니처는 정확히 일치해야 합니다. 인자 이름은 설명용입니다.

```c
uint32_t maa_backend_abi_version(void);
const char* maa_backend_id(void);
MaaBackendCapabilities maa_backend_capabilities(void);

MaaBackendStatus maa_backend_init(
    const char* cache_root_utf8,
    const char* backend_config_utf8,
    char* err_buf,
    size_t err_cap);

void maa_backend_shutdown(void);

MaaBackendStatus maa_backend_devices(
    MaaBackendDeviceList* out_devices,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus maa_backend_probe(
    const char* device_id_utf8,
    const char* model_path_utf8,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus maa_backend_device_info(
    const char* device_id_utf8,
    MaaBackendDeviceInfo* out_info,
    char* err_buf,
    size_t err_cap);

int32_t maa_backend_device_unavailable(const char* device_id_utf8);
void maa_backend_mark_device_unavailable(
    const char* device_id_utf8,
    const char* reason_utf8);

MaaBackendStatus maa_backend_lock_acquire(
    const char* device_id_utf8,
    uint32_t timeout_ms,
    char* err_buf,
    size_t err_cap);

void maa_backend_lock_release(const char* device_id_utf8);

MaaBackendStatus maa_backend_session_create(
    const char* model_path_utf8,
    const char* device_id_utf8,
    const char* cache_subdir_utf8,
    const int64_t* input_shape,
    size_t rank,
    MaaBackendSessionHandle* out_handle,
    char* exec_device_buf,
    size_t exec_device_cap,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus maa_backend_session_infer(
    MaaBackendSessionHandle handle,
    const MaaBackendTensorView* input,
    MaaBackendOutputBuffer* output,
    int32_t caller_holds_lock,
    char* err_buf,
    size_t err_cap);

void maa_backend_output_free(MaaBackendOutputBuffer* output);
void maa_backend_session_release(
    MaaBackendSessionHandle handle,
    int32_t abandon_if_exclusive);

/* 선택적 내보내기: MAA_BACKEND_CAP_MODEL_INTROSPECTION 선언 시 필수 */
MaaBackendStatus maa_backend_session_input_shape(
    MaaBackendSessionHandle handle,
    int64_t* out_shape,
    size_t* in_out_rank,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus maa_backend_session_metadata(
    MaaBackendSessionHandle handle,
    char* out_json_utf8,
    size_t* in_out_size,
    char* err_buf,
    size_t err_cap);
```

## 아이덴티티 함수

### `maa_backend_abi_version`

- 인자: 없음.
- 반환: 컴파일 상수 `MAA_BACKEND_ABI_VERSION`.
- 호출 시점: 로드 시, `init` 전후 임의 스레드.
- 제약: 설정이나 런타임 상태를 읽지 않습니다.

### `maa_backend_id`

- 인자: 없음.
- 반환: 프로세스 수명 동안 유효한 정적 문자열.
- 제약: manifest `backend_id`와 호스트 기대 ID에 정확히 일치해야 하며 `[A-Za-z0-9_-]` 1~64자만 허용.
- 실패: 상태 코드 없음. null 또는 잘못된 ID는 로더가 거부합니다.

### `maa_backend_capabilities`

- 인자: 없음.
- 반환: 기능 비트셋.
- 제약: manifest `capabilities`와 정확히 일치해야 하며 구현하지 않은 기능을 선언해서는 안 됩니다.
- 호출 시점: 로드 시, `init` 전후 임의 스레드.

## 수명 주기 함수

### `maa_backend_init`

인자:

- `cache_root_utf8`: 호스트가 제공하는 쓰기 가능한 캐시 루트, 비어 있으면 안 됩니다. 백엔드는 하위 디렉터리를 만들 수 있습니다.
- `backend_config_utf8`: 선택적 백엔드 설정 경로(UTF-8), 비어 있으면 기본 설정.
- `err_buf` / `err_cap`: 선택적 진단 버퍼.

반환: `MAA_BACKEND_OK`, `MAA_BACKEND_ERR_INIT_FAILED`, `MAA_BACKEND_ERR_INVALID_ARG`.

제약:

- 호스트는 로드 성공 후 한 번 호출합니다. 백엔드는 장치/세션 함수가 동작하기 전에 런타임 초기화를 완료해야 합니다.
- 부분 실패 시 생성한 런타임과 스레드를 롤백하고 백그라운드 스레드를 남기지 마세요.
- `init` 실패 후 호스트가 `shutdown`을 호출할 수 있습니다. `shutdown`은 부분 초기화 상태를 안전하게 처리해야 합니다.

### `maa_backend_shutdown`

- 인자: 없음.
- 반환: 없음.
- 모든 세션, 요청, 모델, 스레드, 런타임을 해제합니다. `init` 실패 후에도 호출될 수 있으며 반복 호출도 안전해야 합니다.
- `shutdown` 안에서 호스트 콜백을 호출하거나 호스트 잠금을 기다려서는 안 됩니다.

## 장치 함수

### `maa_backend_devices`

- `out_devices`: 호출자가 제공하는 구조체. 함수는 먼저 0으로 지운 뒤 채웁니다.
- `count`: 유효 항목 수, `0`~`MAA_BACKEND_MAX_DEVICES`.
- 모든 장치 ID는 `probe`, `device_info`, `lock_*`, `session_create`에서 다시 허용되어야 합니다.
- 반환: `MAA_BACKEND_OK` 또는 `MAA_BACKEND_ERR_INVALID_ARG`. 빈 목록은 성공을 반환할 수 있으며 폴백은 호스트가 결정합니다.

### `maa_backend_probe`

- `device_id_utf8`: `devices`의 ID, 비어 있으면 안 됩니다.
- `model_path_utf8`: probe 모델 경로, 비어 있으면 안 됩니다. 시작 지연을 피하려면 작은 모델을 사용하세요.
- 반환: `MAA_BACKEND_OK`, `MAA_BACKEND_ERR_PROBE_FAILED`, `MAA_BACKEND_ERR_DEVICE_DISABLED`, `MAA_BACKEND_ERR_INVALID_ARG`.
- 실제 컴파일/추론을 한 번 수행해야 하며 파일 존재만 확인해서는 안 됩니다. 호스트가 CPU와 NPU를 병렬 probe할 수 있으므로 전역 직렬 잠금에 의존하지 마세요.

### `maa_backend_device_info`

- `out_info`: 호출자가 제공하는 구조체, 먼저 0으로 초기화.
- `name`, `driver_version`, `available`을 채우고 `reserved`는 `0`.
- 반환: `MAA_BACKEND_OK`, `MAA_BACKEND_ERR_NOT_SUPPORTED`, `MAA_BACKEND_ERR_INVALID_ARG`.
- `device_info` 기능을 선언하지 않으면 호스트가 호출하지 않아야 하지만 심볼은 필수입니다.

### `maa_backend_device_unavailable`

- `0`은 사용 가능, 0이 아니면 비활성.
- 차단 표시는 프로세스 내 상태이며 디스크에 영속화하거나 프로세스 간 공유해서는 안 됩니다. 프로세스 재시작 시 초기화됩니다.
- 예외를 던져서는 안 되며 판단할 수 없으면 보수적으로 0이 아닌 값을 반환합니다.

### `maa_backend_mark_device_unavailable`

- `reason_utf8`은 로그용이며 비어 있을 수 있습니다.
- 현재 프로세스의 장치만 표시하고 영속화하지 않습니다.
- 프로세스를 종료하거나 실행 중인 세션을 강제 해제해서는 안 됩니다. 폴백은 호스트가 결정합니다.

## 잠금 함수

### `maa_backend_lock_acquire`

- `timeout_ms`: `0`은 백엔드 기본, 0이 아니면 밀리초.
- 반환: `MAA_BACKEND_OK`, `MAA_BACKEND_ERR_LOCK_TIMEOUT`, `MAA_BACKEND_ERR_DEVICE_DISABLED`, `MAA_BACKEND_ERR_NOT_SUPPORTED`, `MAA_BACKEND_ERR_INVALID_ARG`.
- 배타 잠금이 필요 없는 백엔드는 즉시 `MAA_BACKEND_OK`를 반환할 수 있습니다.
- acquire와 release는 같은 스레드에서 쌍으로 호출하며 스레드 바인딩 뮤텍스를 다른 스레드에서 해제해서는 안 됩니다.

### `maa_backend_lock_release`

- `lock_acquire`로 얻은 장치 잠금을 해제합니다.
- 잠금이 없을 때도 안전하게 반환하며 예외를 던져서는 안 됩니다.
- 배타 잠금을 지원하지 않는 백엔드는 no-op으로 구현합니다.

## 세션 함수

### `maa_backend_session_create`

인자:

- `model_path_utf8`: 모델 경로, 비어 있으면 안 됩니다. 형식은 백엔드가 해석합니다.
- `device_id_utf8`: `devices`의 장치 ID.
- `cache_subdir_utf8`: 선택적 캐시 하위 디렉터리. 절대 경로와 traversal을 거부해야 합니다.
- `input_shape` / `rank`: 입력 형상. 양수는 고정 차원, `0`은 동적 차원, `rank`는 0보다 커야 합니다.
- `out_handle`: 출력 핸들, 실패 시 `0`.
- `exec_device_buf` / `exec_device_cap`: 선택적 실제 장치 요약 버퍼(`CPU`, `NPU` 등). 용량 부족 시 자름.
- `err_buf` / `err_cap`: 선택적 오류 버퍼.

반환: `MAA_BACKEND_OK`, `MAA_BACKEND_ERR_COMPILE_FAILED`, `MAA_BACKEND_ERR_INVALID_ARG`, `MAA_BACKEND_ERR_DEVICE_DISABLED`, `MAA_BACKEND_ERR_LOCK_TIMEOUT`.

생성 실패 시 반초기화 세션을 남겨서는 안 됩니다. 동적 shape 지원은 `MAA_BACKEND_CAP_DYNAMIC_BATCH`와 일치해야 합니다.

### `maa_backend_session_infer`

인자:

- `handle`: 0이 아닌 세션 핸들.
- `input`: 입력 텐서 뷰. `data`와 `shape`는 null이면 안 되고 `rank`는 0보다 커야 합니다.
- `output`: 호출자가 0으로 초기화한 출력 버퍼. 백엔드는 기존 `data`를 재사용하거나 재할당할 수 있습니다.
- `caller_holds_lock`: 0이 아니면 호출자가 장치 잠금을 이미 보유하고 백엔드는 내부 잠금을 생략합니다. 0이면 백엔드가 자체 전략으로 획득합니다.
- `err_buf` / `err_cap`: 선택적 오류 버퍼.

반환: `MAA_BACKEND_OK`, `MAA_BACKEND_ERR_INFER_FAILED`, `MAA_BACKEND_ERR_INVALID_ARG`, `MAA_BACKEND_ERR_DEVICE_DISABLED`, `MAA_BACKEND_ERR_LOCK_TIMEOUT`.

제약:

- `element_count`는 `shape`의 곱과 같아야 합니다. 검증 후 불일치 시 `MAA_BACKEND_ERR_INVALID_ARG`.
- 출력 rank가 `8`을 넘으면 `MAA_BACKEND_ERR_INFER_FAILED`를 반환하고 `shape` 경계를 넘어 쓰지 마세요.
- 재할당은 새 버퍼 할당 성공 후 이전 `data`를 해제합니다. 실패 시에도 이전 버퍼를 안전하게 해제할 수 있어야 합니다.
- 같은 핸들의 infer는 백엔드가 직렬화합니다. 다른 핸들은 병렬 실행할 수 있습니다. 출력 버퍼를 병렬 호출 간에 공유해서는 안 됩니다.

### `maa_backend_output_free`

- `NULL`과 0 초기화 구조를 허용합니다.
- 백엔드 소유 `data`를 해제한 뒤 `data`, `element_count`, `capacity`, `rank`를 지웁니다.
- 반복 호출 가능해야 하며 호출자 소유 입력 메모리를 해제해서는 안 됩니다.
- 예외를 던져서는 안 됩니다.

### `maa_backend_session_release`

- `handle`: `0` 또는 이미 유효하지 않은 핸들은 안전하게 반환합니다.
- `abandon_if_exclusive`: 0이 아니면 장치가 멈췄을 수 있으므로 대기를 포기하고 세션을 해제합니다. 일반 경로는 `0`.
- 해제 후 핸들은 유효하지 않으며 `shutdown` 후 접근해서는 안 됩니다.
- 예외를 던져서는 안 됩니다.

### `maa_backend_session_input_shape` / `maa_backend_session_metadata`

`MAA_BACKEND_CAP_MODEL_INTROSPECTION`을 선언한 경우에 요구되는 선택적 내보내기입니다. 결정된 모델 입력 형상(동적 차원은 `0`)과 모델 사용자 지정 메타데이터 UTF-8 JSON 문자열(끝 `\0` 포함)을 조회합니다. 출력 포인터가 null이거나 버퍼가 부족하면 필요한 크기를 기록하고 `MAA_BACKEND_ERR_BUFFER_TOO_SMALL`을 반환합니다.

## 오류 버퍼

`err_buf` / `err_cap`은 호출자가 제공하는 UTF-8 버퍼입니다:

- `err_buf == NULL` 또는 `err_cap == 0`이면 상태 코드만 반환합니다.
- 용량이 있으면 `err_cap - 1`로 자르고 종료 `\0`을 씁니다.
- 비밀 키, token, 전체 사용자 경로, 기타 민감 정보를 쓰지 마세요.
- 오류 텍스트는 로그와 진단용이며 호출자는 고정 문구를 파싱해서는 안 됩니다.

## 스레드 모델

| 작업 | 스레드 제약 |
| --- | --- |
| 아이덴티티 함수 | 임의 스레드, `init`에 의존하지 않음 |
| `init` / `shutdown` | 호스트가 직렬화, 확장은 병렬 실행 금지 |
| `devices` / `probe` / `device_info` | `init` 후, 다른 스레드에서 병렬 호출 가능 |
| `lock_acquire` / `lock_release` | 같은 장치, 같은 스레드에서 쌍 |
| `session_create` / `session_release` | 호스트가 직렬화, 같은 핸들의 infer와 겹치면 안 됨 |
| `session_infer` | 핸들 단위 직렬화, 다른 핸들은 병렬 가능 |
| `output_free` | 같은 출력 버퍼의 infer와 겹치면 안 됨 |

확장이 스레드 풀을 사용하면 `shutdown`에서 join하거나 안전하게 detach해야 합니다. 라이브러리 언로드 후 백그라운드 스레드가 전역 상태에 접근해서는 안 됩니다.

## 버전과 레이아웃

- `MAA_BACKEND_ABI_VERSION`은 프로토콜 버전이며 확장 패키지 버전이 아닙니다.
- 구조체 필드 순서, 타입 폭, 배열 용량, 함수 시그니처는 고정입니다. `#pragma pack`으로 레이아웃을 바꿔서는 안 됩니다.
- ABI 구조체에 `bool`, `std::string`, `std::vector`, 참조, C++ 객체를 사용해서는 안 됩니다.
- 필수 내보내기 집합은 16개로 고정입니다. 하나라도 빠지면 로드 실패합니다. 기존 함수 의미를 바꾸지 않는 내보내기 추가도 ABI 버전 검토가 필요합니다.
- `library`, `preload`, manifest 필드는 로더가 검증합니다. manifest에 없는 암시적 파일에 의존해서는 안 됩니다.

## OpenVINO 참조 구현

`MaaOpenVino`는 현재 참조 구현이며 `MaaBackendApi.h`에 정의된 범용 C ABI를 직접 구현합니다. 확장은 16개 필수 `maa_backend_*` 심볼과 `model_introspection`용 2개 심볼을 내보냅니다. 호스트 측 장치 열거, NPU 프로브, 잠금, 세션 호출은 이 문서의 범용 계약을 따릅니다.

## 적합성 검사

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir <extension-dir> --device CPU
```

검사기는 manifest, 경로 안전, 16개 내보내기, 기능 비트, `init`, 장치 열거, `device_info`, 선택적 probe를 다루며 세션 추론은 다루지 않습니다. 세션 추론은 연결 가이드의 테스트 단계로 별도 검증하세요.

## 구현 체크리스트

- [ ] 16개 시그니처가 헤더와 정확히 일치합니다.
- [ ] 모든 내보내기가 `extern "C"` 안에 있고 Windows/Linux 가시성을 가집니다.
- [ ] 아이덴티티, 기능, manifest가 일치합니다.
- [ ] 모든 실패 경로가 올바른 상태 코드를 반환하고 선택적 오류 버퍼를 씁니다.
- [ ] 모든 내보내기에 예외 경계가 있습니다.
- [ ] 입력 뷰를 보관하지 않으며 출력 소유권이 명확합니다.
- [ ] 출력 rank, shape, capacity가 경계 안에 있습니다.
- [ ] 잠금과 스레드 규칙이 호스트 병렬 호출을 만족합니다.
- [ ] `shutdown` 후 백그라운드 스레드나 dangling 핸들이 없습니다.
- [ ] 프로토콜, 세션, 부정 사례 테스트를 통과합니다.
