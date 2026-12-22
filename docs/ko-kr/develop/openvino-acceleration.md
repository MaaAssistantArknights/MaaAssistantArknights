---
order: 9
icon: mdi:expansion-card
---

# OpenVINO 가속 백엔드 (실험적)

MAA는 Intel OpenVINO를 선택적 추론 백엔드로 지원하며 ONNX 세션과 OCR을 가속할 수 있습니다. Windows x64에서는 CPU, NPU, Hybrid 모드를 지원합니다. Linux x64에서는 현재 CPU 모드만 지원합니다.

## 모드

- CPU: OCR과 ONNX 세션 모두 OpenVINO CPU에서 실행
- NPU: 둘 다 Intel NPU에서 실행하며, 정상 동작하는 NPU 드라이버가 필요합니다
- Hybrid (CPU+NPU): OCR은 OpenVINO CPU, ONNX 세션은 NPU에서 실행합니다. NPU는 ONNX 세션만 가속하며 전체 파이프라인을 가속하지는 않습니다

## 활성화

｢설정 - 성능 설정｣에서 추론 백엔드를 OpenVINO로 선택한 뒤 장치를 선택합니다. 시작 시 장치 기능을 감지하며, 선택한 백엔드를 사용할 수 없으면 사용 가능한 추론 백엔드로 폴백합니다. 확장 팩이 설치되어 있지 않으면 OpenVINO 항목은 목록에 표시된 채 비활성화(회색 처리)되며 미설치 안내가 함께 표시됩니다. 확장 팩이 있어도 `manifest.json`이 없거나 손상되었거나 ABI가 일치하지 않거나 런타임 구성 요소 로드에 실패하면 사용할 수 없는 것으로 처리되어 자동으로 폴백합니다. 자세한 내용은 로그에 기록됩니다.

## 종속성 및 확장 팩

MAA를 종료하고 버전 및 플랫폼에 맞는 공식 패키지를 설치하세요. 확장은 MAA 프로세스 안에서 실행됩니다.

메인 릴리스에는 OpenVINO 런타임이 포함되지 않으며, `MaaCore`와 `onnxruntime_maa`에도 OpenVINO 또는 TBB 종속성이 없습니다. GitHub Release 페이지에서 별도 확장 팩 `MAA-OpenVINO-<tag>-<platform>.zip`(Linux는 `.tar.gz`)을 다운로드하세요:

1. 아카이브를 MAA 설치 루트 디렉터리에 압축 해제하여 `MaaCore.dll`(Linux는 `libMaaCore.so`)과 같은 위치에 `extensions/openvino/`가 놓이도록 합니다
2. MAA를 다시 시작합니다

확장 팩에는 `MaaOpenVino.dll`(`libMaaOpenVino.so`), `manifest.json`, `plugins.xml` 및 경량화된 CPU/NPU + ONNX 런타임 라이브러리(`openvino.dll`, `openvino_onnx_frontend.dll`, `openvino_intel_cpu_plugin.dll`, `openvino_intel_npu_plugin.dll`, `openvino_intel_npu_compiler.dll`, `tbb12.dll`, `tbbbind_2_5.dll`)만 포함됩니다. 릴리스 스크립트는 `*.pdb` 등 디버그 파일을 필터링합니다. `MaaCore.dll`이나 `onnxruntime_maa.dll`을 덮어쓰지 않습니다. 전체 패키지 업데이트 시에는 관리 대상인 `extensions/openvino` 디렉터리를 정리하고 교체하여 오래된 확장이 메인 프로그램과 버전이 맞지 않은 채 남지 않도록 합니다. `extensions/` 아래의 다른 백엔드 디렉터리는 유지됩니다. 메인 패키지에는 OpenVINO 확장이 포함되지 않으므로 전체 업데이트 후에는 업데이트된 메인 프로그램과 일치하는 확장 팩을 다시 설치해야 합니다. OTA 업데이트는 `extensions/`를 변경하지 않습니다.

Linux에서는 확장과 런타임에 `libMaaOpenVino.so`, `libopenvino.so*`, `libopenvino_onnx_frontend.so*`, `libopenvino_intel_cpu_plugin.so*`, `libopenvino_intel_npu_plugin.so*`, `libopenvino_intel_npu_compiler.so*`, `libtbb.so*`, `libtbbbind*.so*` 공유 라이브러리 이름을 사용합니다. Linux manifest의 `preload`는 빈 배열입니다.

`MaaOpenVino`는 별도의 `EXCLUDE_FROM_ALL` 빌드 대상이며, 메인 패키지의 `cmake --install`은 `extensions/openvino`를 생성하지 않습니다. 확장 팩은 릴리스 파이프라인에서 명시적으로 빌드하고 별도로 패키징합니다.

## 제한 사항

- NPU 및 Hybrid 모드에는 정상적으로 작동하는 Intel NPU 드라이버가 필요합니다. 현재 WSL2의 NPU 미리 보기 기능은 지원하지 않습니다.
- 실험적: 일부 모델이나 드라이버 버전은 호환되지 않아 CPU로 폴백될 수 있습니다
- 프로브가 시간 초과되거나 폐기된 NPU 객체가 임계값에 도달하면 프로세스가 NPU를 비활성화하고 CPU로 폴백합니다
- CPU는 동적 배치를 사용하여 여러 후보를 한 번에 추론할 수 있습니다. NPU는 고정 배치 1을 사용하므로 후보를 하나씩 추론합니다
