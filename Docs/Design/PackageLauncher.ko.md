# 압축본의 실행 파일

기준일: 2027-01-01, 개정 2(설계, 교차 검증 반영). 구현은 Showcase 세션이 맡는다.

압축본 맨 위에 두는 작은 실행 파일이다. 두 번 누르면 `bin/Sandbox.exe`를 정해 둔 인자로 띄운다. 검은 명령 창은 뜨지 않는다.

지금은 `SkyCarrier.bat`과 `LightingRoom.bat`이 이 일을 한다. 배치 파일은 cmd.exe가 돌리므로 게임이 도는 동안 명령 창이 남는다(사용자 요청 2026-12-31: 이 창을 없앨 것).

## 1. 하는 일

배치 파일이 하던 일을 그대로 한다.

1. 자기 이름의 설정(`SkyCarrier.exe`면 `SkyCarrier.launch.txt`)을 읽는다.
2. 앞 실행의 로그를 `SkyCarrier.previous.log`로 옮긴다.
3. `SkyCarrier.log`를 게임의 표준 출력과 오류로 물려주고 게임을 띄운다.
4. 게임이 끝날 때까지 창 없이 기다리고, 같은 종료 코드로 끝난다.
5. 게임이 오류로 끝났거나 시작하지 못했으면 알림 상자를 하나 띄운다.

실행 파일 하나를 이름만 바꿔 복사해 쓴다. `SkyCarrier.exe`와 `LightingRoom.exe`는 내용이 같다.

## 2. 설정 파일

```
# 첫 줄은 실행 파일, 나머지는 한 줄에 인자 하나다.
bin/Sandbox.exe
--engine
--window
--fullscreen
--showcase
sky-carrier
```

- UTF-8이고 BOM과 CRLF를 받는다. 앞뒤 공백은 뺀다. 빈 줄과 `#`으로 시작하는 줄은 건너뛴다.
- 실행 파일 경로는 이 폴더 기준이다. `:`이 든 경로(`C:\a`, `C:a`), `\`나 `/`로 시작하는 경로, `..` 조각은 거부한다. 압축본 밖의 것을 띄우지 않게 한다.
- 이 실행 파일이 받은 인자는 설정의 인자 뒤에 붙인다. 시험과 바로 가기에서 쓴다. `--launcher-quiet`만 예외다. 이것은 떼어 내고 게임에 넘기지 않는다(게임은 모르는 인자를 받으면 사용법 오류로 끝난다).
- 설정이 없거나 틀리면 게임을 띄우지 않고 까닭을 알린다. 줄 수(건너뛴 줄 포함)는 64, 크기는 16 KB까지다.

## 3. 세부

- **프로세스**: `platform::Process`를 쓴다. 자식은 콘솔 창 없이 뜨고(`CREATE_NO_WINDOW`), 이 실행 파일이 강제로 끝나면 게임도 함께 끝난다(job object). 작업 폴더는 이 폴더다. 실행 파일은 완성한 절대 경로로 넘긴다. `Process`는 상대 경로를 부모의 현재 폴더 기준으로 풀기 때문이다.
- **로그**: 로그 파일을 덧붙이기 전용(`FILE_APPEND_DATA`)으로 열어 이 프로세스의 표준 출력으로 걸고, 자식이 그것을 물려받는다(`ProcessStreamMode::Inherit`, 오류는 출력에 합침). 배치 파일의 `> log 2>&1`과 같은 구조다. 이 실행 파일은 로그를 중계하지 않는다. 그래서 이것이 멈추거나 끝나도 게임의 로그가 막히거나 잘리지 않는다. 게임이 멈춰도 그때까지의 로그가 남는다.
- **로그를 옮기지 못할 때**: 앞 로그를 지우지 않고 그 뒤에 이어 쓴다.
- **로그를 쓸 수 없을 때**(읽기 전용 폴더 등): 게임은 띄우고 출력은 버린다. 끝에 오류를 알릴 일이 있으면 로그가 없다는 것도 함께 적는다.
- **두 번 실행**: 같은 실행 파일이 이미 돌고 있으면 로그를 건드리지 않는다. 앞 실행이 띄운 게임의 창을 찾아 앞으로 가져오고 조용히 0으로 끝난다. 창이 아직 없으면 `The demo is already starting.`이라고 알리고 끝난다.
  - 판정은 이름 있는 mutex가 이미 있는지(`ERROR_ALREADY_EXISTS`)로 한다. 이름은 실행 파일의 볼륨 번호와 파일 번호(`GetFileInformationByHandle`)로 만든다. 대소문자, 짧은 이름, junction으로 다르게 연 같은 파일도 이름이 같다. 이름이 다른 두 실행 파일(`SkyCarrier.exe`, `LightingRoom.exe`)은 서로 막지 않는다.
  - 파일 번호를 얻지 못하면 판정하지 않고 띄운다.
- **앞으로 나오기**: 띄운 직후 한 번 자식에게 앞으로 나올 권한을 준다(`AllowSetForegroundWindow`). 실패는 무시한다.
- **경로 길이**: 완성한 실행 파일 경로가 UTF-16으로 260자보다 짧아야 한다(`CreateProcessW`와 작업 폴더의 제약). 넘으면 짧은 경로에 풀라고 알린다.
- **알림**: `MessageBoxW` 하나다(`MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST`). 문장은 영어이고 단정하지 않는다. 작업 관리자로 끝낸 것과 진짜 실패를 종료 코드로 가를 수 없기 때문이다.
  - 오류 종료: `The demo ended unexpectedly (code 0xC0000005). See SkyCarrier.log and Saved\Crashes in this folder.`
  - 로그오프로 끝난 것(`0x40010004`)은 알리지 않는다.
  - 설정이나 게임 실행 파일이 없음: `... was not found. Extract the whole zip file first.` 탐색기에서 압축을 풀지 않고 바로 누른 경우를 위한 것이다.
- **크래시 수집**: Launch의 크래시 수집은 끈다(`CrashReportingMode::Off`). 켜 두면 이 실행 파일의 덤프 도우미가 하나 더 뜬다. 게임의 크래시 수집은 그대로다. 게임은 작업 폴더의 `Saved/Crashes`에 덤프를 남긴다.
- **필요한 DLL**: 엔진은 Visual C++ 런타임을 DLL로 링크한다. 그래서 맨 위 폴더에도 그 DLL이 필요하다. 무엇이 필요한지는 만든 Release 실행 파일의 import 목록으로 정한다.
- **아이콘**: 지금은 기본 아이콘이다. 압축본용 그림이 생기면 넣는다.

## 4. 구조

`Programs/PackageLauncher`에 둔다. 타깃 종류는 `Program`, `WindowsSubsystem.Windows`, 의존은 Core와 Launch다. 렌더러와 엔진은 링크하지 않는다. Windows 전용이다.

| 파일 | 내용 |
|---|---|
| `Private/Main.cpp` | 진입점, 순서 |
| `Private/LaunchFile.h`, `.cpp` | 설정 파일 해석(파일을 읽지 않는 순수 함수) |
| `Private/LauncherPlatform.h`, `Private/Win64/LauncherPlatform.cpp` | 로그 열기와 옮기기, 두 번 실행 판정, 앞 실행의 창 찾기, 알림 상자 |

이 데모의 브랜치에만 둔다(조율 결정 2026-12-31). 엔진의 포장 기능이 생기면 그쪽으로 옮긴다.

## 5. 시험

실행 파일 이름을 바꿔 복사해 임시 폴더에서 돌리는 스크립트(`Programs/PackageLauncher/Tests/check_launcher.py`)로 확인한다. 자식은 `LaunchProbe`처럼 인자를 그대로 출력하는 작은 프로그램이다. 알림은 `--launcher-quiet`로 띄우지 않고, 문장은 로그 파일에 쓴다.

- 설정: BOM, CRLF, 주석, 빈 줄, 공백이 든 인자, 첫 줄 없음, 절대 경로, 드라이브 상대, `\foo`, `\\server\share`, `..`, 줄 수와 크기의 상한.
- 실행: 인자가 그대로 전달됨, 받은 인자가 뒤에 붙음, `--launcher-quiet`는 넘어가지 않음, 종료 코드, 큰 출력(10 MB), 로그 옮기기, 다른 프로그램이 로그를 잡고 있을 때, 두 번 실행, 읽기 전용 폴더, 없는 실행 파일, 한글과 공백이 든 폴더, 긴 경로, 이 실행 파일을 끝내면 자식도 끝남.
- 화면: 압축본을 풀어 두 번 눌러 명령 창이 뜨지 않는 것과 게임이 앞에 나오는 것을 눈으로 본다. 읽는 동안 다른 창을 누른 경우도 본다.

## 6. 압축본에서 바뀌는 것

- `SkyCarrier.bat`, `LightingRoom.bat`을 빼고 실행 파일 둘과 설정 둘을 넣는다. 묶는 스크립트가 CRT DLL을 맨 위에도 넣는다.
- `README.txt`: 실행 방법과 `.bat` 이름, 톱니 단추, CANCEL 설명을 고친다. 압축을 먼저 풀 것, SmartScreen 화면이 뜰 때("추가 정보" → "실행"), 게임이 멈췄을 때 끄는 법(Alt+F4, 안 되면 작업 관리자에서 `Sandbox.exe` 끝내기)을 더한다. 검은 창을 닫아 끄던 방법이 없어지기 때문이다.
- [SkyCarrierDemo](SkyCarrierDemo.ko.md)의 `SkyCarrier.bat`과 묶음 구성 설명을 고친다.

## 7. UE와 다른 점

UE의 `BootstrapPackagedGame`과 같은 자리다. UE는 띄울 경로와 인자를 실행 파일의 리소스에 넣는다. 여기서는 옆의 글자 파일에 둔다. 실행 파일을 고치지 않고 인자를 바꿀 수 있고, 서명한 뒤에도 그대로다.

## 8. 개정

- 개정 2(2027-01-01): 교차 검증 반영. 로그를 pipe로 받아쓰지 않고 파일을 물려줌, 두 번 실행의 판정과 동작, `--launcher-quiet`, 크래시 도우미 끄기, 알림 문장, 경로 규칙과 길이, 로그를 옮기지 못할 때, README에 더할 것.
- 개정 1(2026-12-31): 설계.
