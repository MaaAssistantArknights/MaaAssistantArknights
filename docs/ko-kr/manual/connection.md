---
order: 4
icon: mdi:plug
---

# 연결 설정

## 자동 감지

MAA는 현재 **실행 중인 단일 에뮬레이터**를 통해 ADB 경로, 연결 주소 및 연결 구성을 자동으로 감지하고 채울 수 있습니다.

MAA v6.16.8까지 지원하는 감지 가능한 에뮬레이터 및 연결 주소는 다음과 같습니다:

- BlueStacks 5: `127.0.0.1:5555/5556/5565/5575/5585/5595/5554`
- MuMu 에뮬레이터: `127.0.0.1:16384/16416/16448/16480/16512/16544/16576`
- LDPlayer 9: `emulator-5554/5556/5558/5560`, `127.0.0.1:5555/5557/5559/5561`
- MEmu Play: `127.0.0.1:21503`
- NoxPlayer: `127.0.0.1:62001/59865`
- 텐센트 앱스토어 (5.10.56.xx 이후): `127.0.0.1:5555`

감지에 실패하면 UAC 관리자 권한으로 MAA를 시작하여 다시 감지해보세요. 여전히 실패한다면 아래 수동 설정을 참고하고, 에뮬레이터와 연결 주소가 위 목록에 포함되어 있는지 확인하세요.

## ADB 경로

::: info 기술적 정보  
자동 감지는 에뮬레이터의 ADB를 사용하지만, 자동 감지에 문제가 있을 경우 수동 설정이 필요합니다.  
`ADB 강제 교체`는 구글이 제공하는 ADB를 다운로드한 후 교체하는 것으로, 구글 ADB를 설정하면 한 번만 설정해두면 됩니다.  
환경 변수에 사용 가능한 ADB가 존재할 경우, `adb`라고 직접 입력해도 됩니다.  
:::

### 에뮬레이터에서 제공하는 ADB 사용

에뮬레이터 설치 경로로 이동합니다. Windows에서는 에뮬레이터 실행 중 작업 관리자를 열어 프로세스를 오른쪽 클릭하고 `파일 위치 열기`를 선택합니다.

상위 또는 하위 디렉토리에서 `adb`가 포함된 exe 파일을 찾을 수 있습니다. 검색 기능을 사용하여 파일을 찾고 선택하세요.

::: details 예시  
`adb.exe` `HD-adb.exe` `adb_server.exe` `nox_adb.exe`  
:::

### 구글이 제공하는 ADB 사용

[여기서](https://dl.google.com/android/repository/platform-tools-latest-windows.zip) 다운로드 후 압축을 풀고, `adb.exe`를 선택합니다.

MAA 폴더에 직접 압축을 푸는 것을 권장합니다. 그러면 ADB 경로에 `.\platform-tools\adb.exe`를 입력할 수 있으며, MAA 폴더와 함께 이동할 수 있습니다.

## 연결 주소

::: tip  
로컬에서 실행되는 에뮬레이터의 연결 주소는 `127.0.0.1:<포트 번호>` 또는 `emulator-<네 자리 숫자>`이어야 합니다.  
:::

### 포트 번호 입력

#### 에뮬레이터 관련 문서 및 참조 포트

- [Bluestacks 5](https://support.bluestacks.com/hc/ko/articles/360061342631-%EB%B8%94%EB%A3%A8%EC%8A%A4%ED%83%9D4-%EB%B8%94%EB%A3%A8%EC%8A%A4%ED%83%9D5%EB%A1%9C-%EC%95%B1-%EC%A0%84%EC%86%A1%ED%95%98%EA%B8%B0) `5555`
- [MuMu](https://mumu.163.com/help/20240807/40912_1073151.html?maa) `16384`
- [MuMu Pro](https://mumu.163.com/mac/function/20240126/40028_1134600.html) `16384`
- [LDPlayer 9](https://help.ldmnq.com/docs/LD9adbserver#edc3863750608062bcb3feea256413dc) `emulator-5554`
- [MEmu Play](https://bbs.xyaz.cn/forum.php?mod=viewthread&tid=365537) `21503`
- [NoxPlayer](https://support.yeshen.com/zh-CN/qt/ml) `62001`
- [텐센트 앱스토어](https://sj.qq.com/faq/3878): ADB 포트는 `127.0.0.1:5555` 고정. ADB 경로 예시: `C:\Program Files\Tencent\Androws\Application\버전번호\adb.exe`.

기타 에뮬레이터는 [자오칭칭(zhaoqingqing)의 블로그](https://www.cnblogs.com/zhaoqingqing/p/15238464.html)를 참고하세요.

#### 멀티 인스턴스 포트 확인

- MuMu 의 멀티 인스턴스 관리자 오른쪽 상단에서 실행 중인 인스턴스의 포트를 확인할 수 있습니다.
- Bluestacks 5 에뮬레이터 설정 내에서 현재 멀티 인스턴스 포트를 확인할 수 있습니다.
- _추가 예정_

::: details 대체 방법

- 방법 1: adb 명령어로 에뮬레이터 포트 확인
  1. **하나의 에뮬레이터**를 실행하고, 다른 안드로이드 장치가 이 컴퓨터에 연결되어 있지 않은지 확인합니다.
  2. adb 실행 파일이 있는 폴더에서 명령어 창을 엽니다.
  3. 다음 명령어를 실행합니다.

  ```sh
  # Windows 명령 프롬프트
  adb devices
  # Windows PowerShell
  .\adb devices
  ```

  다음은 출력 예시입니다:

  ```text
  List of devices attached
  127.0.0.1:<포트 번호>   device
  emulator-<네 자리 숫자>  device
  ```

  `127.0.0.1:<포트>` 또는 `emulator-<네 자리 숫자>`를 연결 주소로 사용합니다.

- 방법 2: 기존 adb 연결 찾기
  1. 방법 1을 시도합니다.
  2. `윈도우 키 + S`를 눌러 검색 창을 열고, `리소스 모니터`를 입력한 후 실행합니다.
  3. `네트워크` 탭으로 전환하고, 수신 대기 포트의 이름 열에서 에뮬레이터 프로세스명을 찾습니다. 예: `HD-Player.exe`.
  4. 에뮬레이터 프로세스의 모든 수신 대기 포트를 기록합니다.
  5. `TCP 연결`의 목록에서 `adb.exe`를 찾아, 원격 포트 열에서 에뮬레이터 수신 대기 포트와 일치하는 포트를 에뮬레이터 디버깅 포트로 사용합니다.

:::

### Bluestacks 에뮬레이터 Hyper-V 포트 번호 변경

`연결 설정`에서 `연결 프리셋`을 `Bluestacks 에뮬레이터`로 설정한 후, `연결 자동 감지`와 `매번 재감지`를 선택합니다.

일반적으로 이렇게 설정하면 연결됩니다. 연결되지 않는 경우, 여러 에뮬레이터 코어가 존재하거나 문제가 발생한 것입니다. 아래의 추가 설정을 읽어보세요.

:::: steps

1. `ConfigKeyword` 지정

   ::: info 주의  
   멀티 인스턴스 기능을 활성화했거나 여러 에뮬레이터 코어를 설치한 경우, 사용 중인 에뮬레이터 번호를 지정해야 합니다.  
   :::

   `gui.new.json`에서 현재 구성 이름 필드(설정-구성 전환에서 확인할 수 있으며, 기본값은 `Default`입니다) 아래의 `Gui.ConnectSettings.Extras.BluestacksExtra.ConfigKeyword` 필드를 찾습니다. 내용은 `"bst.instance.<에뮬레이터 번호>.status.adb_port"`입니다. 에뮬레이터 번호는 에뮬레이터 경로의 `BlueStacks_nxt\Engine`에서 확인할 수 있습니다.

   ::: details 예시  
   Nougat64 코어：

   ```json
   "ConfigKeyword": "bst.instance.Nougat64.status.adb_port"
   ```

   Pie64_2 코어：（코어 이름 뒤의 숫자는 멀티 인스턴스 코어를 나타냅니다）

   ```json
   "ConfigKeyword": "bst.instance.Pie64_2.status.adb_port"
   ```

   :::

2. `ConfigPath` 지정

   ::: info 주의  
   MAA는 이제 레지스트리에서 `bluestacks.conf`의 저장 위치를 읽어오려고 시도합니다. 이 기능이 작동하지 않을 경우 수동으로 구성 파일 경로를 지정해야 합니다.  
   :::
   1. 블루스택 데이터 디렉토리에서 `bluestacks.conf` 파일을 찾습니다.
      - 글로벌 버전 `C:\ProgramData\BlueStacks_nxt\bluestacks.conf`
      - 중국 내륙 버전 `C:\ProgramData\BlueStacks_nxt_cn\bluestacks.conf`

      참고: `C:\ProgramData`는 숨겨진 디렉터리입니다. 필요한 경우, 파일 탐색기의 주소 표시줄에 이 주소를 직접 붙여넣어 접근하세요.

   2. 처음 사용하는 경우, MAA를 한 번 실행하여 MAA가 자동으로 구성 파일을 생성하게 합니다.
   3. **MAA를 종료**한 후, `gui.new.json`을 열어 현재 구성 이름 필드(설정-구성 전환에서 확인할 수 있으며, 기본값은 `Default`입니다) 아래의 `Gui.ConnectSettings.Extras.BluestacksExtra.ConfigPath` 필드를 찾아 `bluestacks.conf`의 전체 경로를 입력합니다. (슬래시를 이스케이프 `\\`해서 사용해야 합니다.)

   ::: details 예시  
   `C:\ProgramData\BlueStacks_nxt\bluestacks.conf` 경로 예시

   ```json
   {
     "Configurations": {
       "Default": {
         "Gui": {
           "ConnectSettings": {
             "Extras": {
               "BluestacksExtra": {
                 "ConfigPath": "C:\\ProgramData\\BlueStacks_nxt\\bluestacks.conf"
               }
             }
           }
         }
       }
     }
   }
   ```

   :::

3. MAA로 돌아가서 테스트

   `설정-실행 설정`에서 `스크린샷 테스트` 기능을 사용하여 예상한 에뮬레이터 코어에 연결되었는지 확인할 수 있습니다.

::::

## 연결 구성

해당 에뮬레이터의 구성을 선택해야 합니다. 목록에 없으면 일반 모드를 선택하세요. 일반 모드가 작동하지 않으면 다른 사용 가능한 구성을 시도하세요.

자세한 차이점은 [소스 코드](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/resource/config.json#L57)를 참조하세요.

### MuMu 스크린샷 강화 모드

::: tip  
여기에서 설명하는 스크린샷 및 터치 강화 기능은 Windows x64용 MuMu에 적용됩니다.  
:::

**버전 요구사항**: 공식/Arknights Edition MuMu V4.1.26 이상, 또는 글로벌 MuMu V5.21.3 이상. <!-- V3.8.13 -->

1. 설정 → 연결 설정에서 `MuMu 스크린샷 향상 모드 활성화`를 체크합니다. 체크할 경우 MAA는 레지스트리를 통해 설치 경로를 자동으로 입력하려고 시도합니다.

2. MuMu 에뮬레이터 경로에 MuMu 설치 디렉터리의 루트 디렉터리(즉, `nx_device` 또는 `shell` 폴더가 포함된 디렉터리)를 입력합니다. 예: `C:\Program Files\Netease\MuMuPlayer`.

3. MuMu 네트워크 브리징을 사용 중인 경우 `MuMu 네트워크 브리징 모드`를 선택한 후 MuMu 멀티 인스턴스 관리자에서 해당 에뮬레이터의 인스턴스 번호를 수동으로 입력해야 합니다. 예를 들어, 주 인스턴스는 `0`입니다.

**MuMu 터치 강화 모드**: 공식 MuMu V6.3.2 이상이 필요하며, 현재 Arknights Edition과 글로벌 버전은 지원되지 않습니다. `MuMu 스크린샷 강화 기능 활성화`를 체크한 후, 그 아래에 있는 `MuMu 터치 강화 활성화`를 체크하면 활성화됩니다.

### MuMu 팝업 광고 제거

`연결 프리셋`에서 `MuMu Player`를 선택한 후 설정 → 연결 설정의 `MuMu 팝업 광고 제거`를 클릭하면 MuMu가 바탕 화면 오른쪽 아래에 표시하는 광고를 제거할 수 있습니다. 다시 클릭하면 복원됩니다. 에뮬레이터 내부와 시작 화면의 광고는 제거하지 않습니다.

MAA는 시스템에 다음 규칙을 추가하며, 에뮬레이터 실행과 ADB 연결, MuMu 업데이트에는 영향을 주지 않습니다.

- 레지스트리에서 MuMu 광고 서비스(`MuMuNxService.exe`, 이전 버전은 `MuMuPlayerService.exe`)의 실행을 차단합니다.
- Windows 방화벽에서 광고 서비스의 네트워크 연결을 차단합니다. 방화벽이 꺼져 있거나 다른 소프트웨어가 관리하는 경우 이 규칙은 작동하지 않지만 광고 제거에는 영향이 없습니다.

규칙을 추가할 때 Windows가 관리자 권한을 요청하지만 MAA 자체를 관리자 권한으로 실행할 필요는 없습니다. 보안 프로그램이 레지스트리 변경을 차단하면 허용한 후 다시 시도하세요.

### LD 스크린샷 향상 모드

공식 또는 국제판(International) LD Player 9 V9.1.32 이상 버전이 지원됩니다. <!-- V9.0.78 -->

1. 설정 → 연결 설정에서 `LD의 스크린샷 향상 모드 활성화`를 켭니다. 체크할 경우 MAA는 레지스트리를 통해 설치 경로를 자동으로 입력하려고 시도합니다.

2. `LD 에뮬레이터 실행 경로`에 `LDPlayer9` 폴더의 경로를 입력합니다. 예: `C:\leidian\LDPlayer9\`

3. `인스턴스 번호`에 LD 멀티플레이어에서 해당 에뮬레이터의 일련번호(ID)를 입력합니다. 예: 메인 멀티플레이어의 경우 `0`

### ModAVD 스크린샷 향상 모드

[ModAVD](https://github.com/ModAVD/ModAVD) 에뮬레이터용입니다. MAA는 ModAVD가 제공하는 `modavd_extras` 라이브러리를 통해 ADB를 거치지 않고 에뮬레이터 화면을 직접 가져옵니다. 터치는 같은 라이브러리로 에뮬레이터 쪽에서 직접 조작하는 `ModAVD 터치`나 MaaTouch를 선택하세요.

1. `설정` - `연결 설정` - `연결 프리셋`에서 `ModAVD`를 선택하거나 `연결 자동 감지`로 실행 중인 ModAVD 인스턴스를 감지합니다.

2. `ModAVD 루트 폴더`에 ModAVD 루트 폴더(`ModAVD.exe`가 있는 폴더)를 입력하거나 `선택`을 눌러 지정합니다. 이 폴더에 `extras\modavd_extras.dll`이 있어야 합니다. ModAVD 0.39.0부터 릴리스 패키지에 포함되어 있으며, 그 이전 버전이라면 먼저 ModAVD를 업데이트하거나 [ModAVDExtras 릴리스](https://github.com/ModAVD/ModAVDExtras/releases)에서 `modavd_extras.dll`을 다운로드해 해당 폴더의 `extras` 폴더에 넣으세요.

3. `연결 주소`에는 해당 인스턴스의 `127.0.0.1:<ADB 포트>`를 입력합니다(ADB 포트 = 콘솔 포트 + 1). 기본 포트에서는 0번 인스턴스가 `127.0.0.1:20001`이고, 이후 인스턴스마다 10씩 늘어납니다(`127.0.0.1:20011`, `127.0.0.1:20021`, ...). `emulator-<콘솔 포트>`를 입력해도 됩니다. 인스턴스 번호는 입력할 필요가 없습니다. `ADB 경로`에는 ModAVD 루트 폴더 안의 `sdk\platform-tools\adb.exe`를 지정할 수 있습니다.

4. `터치 수행 방식`에서 `ModAVD 터치` 또는 `MaaTouch`를 선택합니다. ModAVD는 SELinux가 `Enforcing` 모드이므로 기본값인 Minitouch는 사용할 수 없습니다.

`ModAVD 루트 폴더`를 비워 두면 MAA는 ADB로만 스크린샷을 가져옵니다.

### WSA 창 스크린샷 향상 모드

Windows Subsystem for Android(WSA)용으로 루트 권한이나 외부 라이브러리 없이 Android 11 / 12L / 13 / 16 WSA를 모두 지원합니다. ADB 스크린샷을 거치지 않고 Windows Graphics Capture(`FramePool`)로 대상 게임 창을 직접 캡처하며, 여러 서버 클라이언트를 별도 창으로 동시 실행할 수 있습니다.

1. `설정` - `연결 설정` - `연결 프리셋`에서 `WSA`를 선택하거나 `연결 자동 감지`로 실행 중인 `WsaClient`와 수신 중인 ADB 포트(기본 `127.0.0.1:58526` 또는 사용자 지정 포트)를 자동 감지합니다.

2. `WSA 창 스크린샷 향상 활성화`를 체크합니다(기본 활성화). 보통 `WSA 창 제목`은 비워 두면 패키지명 / AUMID로 게임 창을 자동 탐색합니다.

3. `터치 수행 방식`에서 `WSA 터치`를 선택합니다. 기본값으로 전용 [MaaTouch-WSA-extra](https://github.com/MaaAssistantArknights/MaaTouch-WSA-extra)(일반 에뮬레이터용 원본 `MaaTouch`와 분리, 기본 디스플레이에서 사용 불가 시 `minitouch`로 대체하며 ADB Input으로는 대체하지 않음)를 사용하며 WSA 프리폼 창의 Display와 실시간 `Task bounds`로 좌표를 자동 변환합니다. `WSA 호스트 Win32 입력 활성화`를 체크하면 `MaaTouch` / `minitouch`를 사용할 수 없을 때 PC 버전과 동일한 `AnchoredTouch` 합성 터치 주입(Win10 1809+, 커서 비점유 및 창 이동 없음)을 단일 터치 대체 입력으로 사용합니다.

`WSA 창 스크린샷 향상`은 `터치 수행 방식`이 `WSA 터치`로 설정된 경우에만 동작합니다. 연결 또는 조작 중 게임 창이 최대화되어 있거나 16:9 비율이 아니거나 콘텐츠 영역이 `1280x720` 미만인 경우, MAA가 최대화를 해제하고 자동으로 `1280x720`으로 조정합니다(모니터 작업 영역이 `1280x720` 미만이면 자동 조정을 건너뜁니다). 이미 16:9이고 720p 이상인 창은 기존 크기를 유지합니다. WSA 2203 이하 구버전은 별도의 `WSA (구버전)` 연결 프리셋을 사용하세요.

### ARPS 스크린샷 모드

::: warning  
이 기능은 실험적 기능이며 일부 기기에서만 테스트되었습니다.  
:::

Android 12 이상의 실제 기기용입니다. MAA는 [ARPS](https://github.com/VisoTC/ARPS) 기기 측 프로그램을 `/data/local/tmp`에 전송하여 shell 권한으로 실행하며, 앱은 설치되지 않습니다. 스크린샷마다 `adb reverse`를 통해 LZ4로 압축된 원본 프레임을 한 장 가져오므로 실제 기기의 스크린샷 시간을 크게 줄일 수 있습니다.

1. [Android 디바이스 지원](./device/android.md)을 참고하여 ADB 연결을 설정하세요. 유선 연결을 권장합니다.

2. `설정` - `연결 설정` - `연결 프리셋`에서 `ARPS (실험적)`을 선택합니다.

3. 필요에 따라 다음 옵션을 조정합니다:
   - `화면이 꺼져 있으면 켜기`: 스크린샷을 시작할 때 화면이 꺼져 있으면 전원 키로 켭니다.
   - `화면 항상 켜기`: 스크린샷 중 시스템이 화면을 자동으로 끄지 않도록 하며, 5초 동안 사용하지 않으면 해제됩니다.
   - `연결 해제 후 화면 상태`: MAA 연결 해제 후 연결 전 상태로 복원, 켜진 상태 유지, 끄기 중에서 선택합니다.

ARPS가 적용되지 않으면 MAA가 작업을 중지하고 알립니다. Android 버전과 ADB 연결을 확인하거나 `일반 모드`로 변경하세요.

## 터치 모드

1. [Minitouch](https://github.com/DeviceFarmer/minitouch): C로 작성된 Android 터치 이벤트 핸들러로, `evdev` 장치를 조작하며 외부 프로그램이 터치 이벤트와 제스처를 트리거할 수 있는 소켓 인터페이스를 제공합니다. Android 10부터는 SELinux가 `Enforcing` 모드일 때 Minitouch를 더 이상 사용할 수 없습니다.<sup>[출처](https://github.com/DeviceFarmer/minitouch?tab=readme-ov-file#for-android-10-and-up)</sup> (기본값)
2. [MaaTouch](https://github.com/MaaAssistantArknights/MaaTouch): MAA가 Java 기반으로 Minitouch를 재구현한 것으로, Android 기본 `InputDevice`를 사용하며 추가 기능을 제공합니다. (실험적)
3. ADB Input: ADB를 직접 호출하여 Android의 `input` 명령어로 터치 작업을 수행합니다. OS 버전이 낮은 물리적 기기 전용이며, 다른 모드를 사용할 수 있다면 선택하지 마세요. ADB Input 스와이프는 오프셋이 발생하기 쉬워, 이 문제를 방지하기 위해 스와이프 속도가 매우 느리게 설정되고 스와이프 거리도 다른 모드와 다릅니다. 정확한 좌표 제어가 필요한 상황에서는 사용할 수 없습니다. (비권장)
4. MuMu 터치 강화: MuMu의 외부 렌더러 프로세스의 터치 인터페이스를 호출합니다. `MuMu 스크린샷 강화 기능 활성화`를 체크해야 터치 모드 드롭다운에 표시되며, 사용할 수 없으면 자동으로 Minitouch로 대체됩니다(실험적). 공식 MuMu V6.3.2 이상이 필요하며, Arknights Edition과 글로벌 버전은 지원되지 않습니다. MuMu ｢앱 유지｣(백그라운드 대기) 시나리오에서의 조작을 지원합니다.
5. ModAVD 터치: ModAVD에 포함된 `modavd_extras` 라이브러리로 에뮬레이터 콘솔을 거쳐 에뮬레이터 자체의 가상 터치스크린에 터치를 보냅니다. 게스트에서 MaaTouch를 실행할 필요가 없습니다. `ModAVD` 연결 설정에서만 사용할 수 있으며, 라이브러리가 지원하지 않거나 사용할 수 없으면 자동으로 MaaTouch로 대체됩니다(실험적).
6. WSA 터치: `WSA` 프리폼 창 전용으로 게임 창 클라이언트 영역과 WSA 기본/보조 디스플레이의 실시간 `Task bounds` 좌표를 자동 변환합니다. 기본값으로 전용 [MaaTouch-WSA-extra](https://github.com/MaaAssistantArknights/MaaTouch-WSA-extra)를 사용하며(다른 연결 프리셋의 원본 `MaaTouch`에 영향 없음, 기본 디스플레이에서 사용 불가 시 `minitouch`로 대체), 사용 불가 시 선택적으로 PC 버전과 동일한 `AnchoredTouch` 호스트 입력으로 대체하며 ADB Input으로는 대체하지 않습니다(실험적).

## ADB Lite

MAA가 독립적으로 구현한 ADB 클라이언트로, 원본 ADB와 비교했을 때 여러 ADB 프로세스를 계속해서 실행하지 않아도 되지만, 일부 스크린샷 방식은 사용할 수 없습니다.

활성화하는 것을 권장하지만, 구체적인 장단점은 피드백이 필요합니다. ~~테스트를 도와주세요~~

## MAA와 에뮬레이터의 멀티 인스턴스

::: info  
멀티 인스터스를 사용해 여러 에뮬레이터를 동시에 작동해야 하는 경우, MAA 폴더를 여러 번 복사한 후 **다른 MAA**, **같은 adb.exe**, **다른 연결 주소**를 사용하여 연결할 수 있습니다.  
:::

### 멀티 인스턴스 에뮬레이터의 자동 시작

[BlueStacks의 글로벌 버전](./device/windows.md)을 예로 들어, 여러 에뮬레이터를 시작하는 두 가지 방법을 소개합니다.

#### 추가 명령어를 통해 시작

1. 하나의 에뮬레이터를
2. 작업 관리자를 열고, 해당 에뮬레이터 프로세스를 찾아 `세부 정보` 탭으로 이동한 후, 상단의 열을 우클릭하고 `열 선택`을 클릭하여 `명령줄`을 체크합니다
3. 새로 추가된 `명령줄` 열에서 `"...\Bluestacks_nxt\HD-Player.exe"` 이후의 내용을 찾습니다.
4. 찾은 내용을 `--instance Nougat32`와 같이 `시작 설정` - `추가 명령어`에 입력합니다.

::: note 참고  
작업이 완료된 후, `2단계`에서 열었던 `명령줄` 열을 숨겨 프리징을 방지하는 것이 좋습니다.  
:::

::: details 예시

```text
멀티 인스턴스 1:
에뮬레이터 경로: C:\Program Files\BlueStacks_nxt\HD-Player.exe
추가 명령어: --instance Nougat32 --cmd launchApp --package "com.hypergryph.arknights"
멀티 인스턴스 2:
에뮬레이터 경로: C:\Program Files\BlueStacks_nxt\HD-Player.exe
추가 명령어: --instance Nougat32_1 --cmd launchApp --package "com.hypergryph.arknights.bilibili"
```

`--cmd launchApp --package` 부분은 시작 후 지정된 패키지 이름의 애플리케이션을 자동으로 실행하며, 필요에 따라 변경할 수 있습니다.  
:::

### 에뮬레이터의 바로가기를 통해 시작

일부 에뮬레이터는 앱 바로가기를 생성할 수 있으며, 이를 통해 에뮬레이터를 직접 시작하고 앱 바로가기로 명일방주를 실행할 수 있습니다.

1. 멀티 인스턴스 관리자를 열고 해당 에뮬레이터의 바로가기를 추가합니다.
2. `시작 설정` - `에뮬레이터 경로`에 에뮬레이터 바로가기의 경로를 입력합니다.

::: details 예시

```text
멀티 인스턴스 1:
에뮬레이터 경로: C:\ProgramData\Microsoft\Windows\Start Menu\Programs\BlueStacks\Multi-instance 1.lnk
멀티 인스턴스 2:
에뮬레이터 경로: C:\ProgramData\Microsoft\Windows\Start Menu\Programs\BlueStacks\Multi-instance 2 - Arknights.lnk
```

:::

멀티 인스턴스 작업에 `에뮬레이터 경로`를 사용할 경우, `시작 설정`의 `추가 명령어`는 비워 두는 것이 좋습니다.
