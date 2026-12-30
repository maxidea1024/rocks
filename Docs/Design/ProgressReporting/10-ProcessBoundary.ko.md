# 작업 진행 보고와 취소 — 10. 프로세스 경계

[목차](README.ko.md)

## 10. 프로세스 경계

### 10.1 자식이 보내는 진행

- 자식 프로세스(쿠킹 프로세스·`shader-compile` 명령·외부 도구 어댑터)는 `--progress=jsonl`로 9.3절 줄을 stdout에 쓴다.
- 부모는 `ChildProgressReader`로 읽어 자기 작업 아래 하위 작업으로 다시 만든다(PG3: `Run(Process&)`이 출력이 닫히고 자식이 끝날 때까지 읽고, 줄 처리는 `FeedLine`). 자식의 최상위 작업은 `desc.parent` 아래로, 자식의 하위 작업은 대응한 부모 쪽 하위 작업 아래로 붙인다. 진행은 `ProgressTaskHandle::SetExternalProgress`로 싣는다(PG3에서 더함 — 그 작업에는 구간·계수로 보고하지 않는다): 계수 모양은 done·total, 아니면 `self`가 있을 때만 자기 진행(없으면 부모 쪽도 w₀ = 0). 하위 작업은 begin의 `weight`·`selfWeight`로 만든다. 대응표에 없는 부모(상한으로 만들지 않았거나 이미 끝남)의 자식은 만들지 않는다(안 보임). 문구·제목은 지역화 id가 있으면 `Text::Localized`(부모가 다시 지역화), 없으면 Invariant. 하위 작업은 취소 불가로 만들고 부모 작업 token을 물려받는다 — 사용자 취소는 부모 쪽 작업에서 cancel 줄로 자식에게 간다. end가 오면 그 작업 아래 하위 작업도 대응표에서 뺀다(hub가 먼저 Abandoned로 닫았다). 자식 id → 부모 쪽 id 대응표 상한은 `MaxChildProgressTasks` = 4096이고, 넘는 하위 작업은 만들지 않고(그 진행은 부모 쪽에서 안 보임) 처음 한 번 Warning.
- 깨진 줄은 Warning을 한 번 남기고 무시한다. 자식이 끝나면 남은 하위 작업을 받은 결과로, 결과가 없으면 `Failed`(비정상 종료) 또는 `Abandoned`(정상 종료인데 end가 없음)로 닫는다. 정상 종료는 종료 코드 0과 130(취소, 10.2절)이다. 대응표 상한 `MaxChildProgressTasks`는 hub 상한 `MaxLiveProgressTasks`와 같아서, 부모 작업이 있으면 실제로는 hub가 먼저 `CapacityExceeded`를 준다(같은 결과 — 그 하위 작업은 안 보임). 줄이 `MaxProgressJsonlLineBytes`를 넘으면 다음 줄바꿈까지 버린다. 자식이 끝났는데 출력 EOF가 오지 않으면(자손이 출력 pipe를 물려받아 쥠) 읽기 대기마다 `Wait(0)`으로 끝남을 보고 남은 출력을 비운 뒤 끝낸다. 강제 종료는 `Terminate`가 성공했을 때만 표시하고, 실패하면 다음 대기에서 다시 한다.
- **pipe 소유.** P1 `Process`는 한 객체를 한 번에 한 스레드만 다루고 교차 스레드 깨우기가 없다(`PlatformBase/Process.h` 스레드 계약). 그래서 `ChildProgressReader`는 Process를 소유한 한 스레드가 돌린다: `Read(timeout = ChildControlPollInterval)`(0.1 s)를 반복하고, 반복 사이에 부모 token을 보아 취소면 stdin에 `cancel` 줄을 한 번 쓴다(10.2절). 셰이더 워커 채널과 같은 방식이다.
- **일이 멈춘 자식(개정 10).** `ChildProgressReaderDesc::stallLimitMilliseconds`(기본 0 = 끔)를 주면 소식이 없는 시간을 잰다. 소식은 `work`가 바뀐 `alive` 줄과 `begin`·`progress`·`end`·`lost`·`ext` 줄이다. 깨진 줄과 `work`가 그대로인 `alive`는 소식이 아니다. 판이 달라 진행을 끊은 자식은 줄을 해석하지 않으므로 아무 줄이나 소식으로 친다. 한도를 넘으면 자식을 강제 종료하고 `Stalled()`가 참이 된다.
  - 흐른 시간은 읽기 반복마다 최대 1초(`MaxChildStallStepNanoseconds`)씩 더한다. 컴퓨터가 잠들었다 깨어나거나 부모가 멈췄다 이어져도 한 번에 한도를 넘지 않는다.
  - 출력이 닫힌 뒤 종료를 기다리는 동안도 잰다. cancel 줄을 보낸 뒤에는 재지 않는다(취소 유예 시간이 대신한다 — 10.2절).
  - 전체 시간 한도는 두지 않는다. 라이트맵 굽기처럼 전체 시간을 미리 알 수 없는 일이 있다.
- **stderr.** 자식 stderr는 부모 stderr를 상속하거나 파일로 보낸다. stdout 하나만 오래 읽으므로 stderr를 pipe로 열어 두면 교착이 난다(`Process.h` 경고). `mergeErrorIntoOutput`은 쓰지 않는다(JSONL과 섞인다).

### 10.2 부모 제어 모드와 취소

- 자식은 `--parent-control`일 때만 stdin을 제어 채널로 쓴다. `ParentControlListener`(전용 스레드)가 줄을 읽고:
  - `cancel` → `RequestCancelAllTopLevel()`. 자식은 정상 경로로 `Cancelled`를 내고 종료 코드 130(EngineImplementationPlan 28.4절 "사용자 중단")으로 끝난다.
  - `ext <이름> <글자>` → 등록한 처리기(10.4절). 없으면 모르는 줄이다.
  - EOF(부모가 사라짐) → 같은 취소. 셰이더 워커의 "입력 EOF면 자식을 정리하고 끝남"과 같은 규칙이다.
  - 모르는 줄 → Warning 후 무시.
- `--parent-control` 없이 실행한 명령(CI가 stdin을 닫고 띄우는 경우 등)은 stdin을 보지 않는다. EOF로 취소되지 않는다.
- 부모는 취소 뒤 제한 시간(`ChildProgressReaderDesc::cancelGraceMilliseconds`, 기본 `DefaultChildCancelGraceMilliseconds` = 10 s) 안에 자식이 안 끝나면 강제 종료한다. 시험은 취소를 무시하는 자식 시나리오로 강제 종료 경로를 검사한다(자식이 스스로 끝나지 않으므로 결과가 시간에 기대지 않는다).
- **수신 스레드 멈춤(PG3).** 부모가 stdin을 열어 둔 채 자식 명령이 먼저 끝날 수 있다. 막는 표준 입력 읽기는 깨울 수 없으므로 PlatformBase에 시간 제한 읽기 `ReadStandardInput(buffer, capacity, timeoutMilliseconds)`를 더했다(Windows: pipe는 `PeekNamedPipe`로 남은 byte를 보며 5 ms씩 쉼, 콘솔은 입력 사건 대기, 파일은 바로 읽음 / POSIX: `poll`). `ParentControlListener`는 `ChildControlPollMilliseconds`(0.1 s)마다 멈춤 요청을 본다. 버린 대안: OS 취소(`CancelSynchronousIo`)로 깨우기 — POSIX 대응이 없고 스레드 handle이 필요하다. 수신 스레드를 분리(detach) — Rocks `Thread`는 분리가 없다(소멸 때 joinable이면 Fatal).
- 줄 끝 CR은 뗀다(CRLF 부모). 제어 줄 하나는 줄바꿈까지 `MaxChildControlLineBytes`(4 KiB)까지다(넘으면 모르는 줄).
- 표준 입력이 Windows 콘솔이면 시간 제한 읽기는 `Unsupported`다(줄 입력이 Enter까지 막고 입력 handle이 포커스·마우스 사건에도 깨어 시간 제한을 지킬 수 없다). 수신기는 Warning 한 번 뒤 수신을 끈다(사람이 손으로 띄운 것이라 부모가 없다 — 취소하지 않는다).
- **취소 대기.** `RequestCancelAllTopLevel`을 받은 뒤에는 이 hub 켜짐 동안 새로 시작하는 취소 가능한 최상위 작업도 취소된 채 시작한다(7.4절). cancel 줄·EOF·Ctrl-C가 명령의 첫 Begin보다 먼저 와도 사라지지 않는다(PG3 리뷰).

### 10.3 셰이더 워커(ShaderSystem SH1d가 따를 것)

- 셰이더 워커는 JSONL을 쓰지 않는다. 기존 제어 pipe 줄 프로토콜에 job 하나가 끝날 때마다 `job <seq> <index>` 줄을 더한다. 워커 채널은 지금 모르는 줄을 받으면 워커를 끝내므로(ShaderSystem 11.1절 SC4·SC6 채널 규칙), **ShaderSystem 스펙을 먼저 개정**해 메시지 버전을 올리고 채널 파서가 이 줄을 받게 한다.
- 관리자의 계수: `job` 줄이 오면 그 묶음의 잠정 완료 수를 올린다. 묶음이 끝나면 잠정 값을 실제 결과(성공·실패·재시도로 돌림)로 바꾼다. 묶음이 실패해 이미 받은 `job` 줄의 결과가 사라지면 그 job은 재시도나 실패로 다시 세고, 잠정 값이 줄어도 보이는 비율은 hub의 고정 규칙(5.5절 4)으로 뒤로 가지 않는다.
- 이 방식으로 진행은 묶음이 아니라 job 단위로 오른다 — UE(묶음 단위)보다 촘촘하다. 결과 자체는 지금처럼 묶음 출력 파일로 받는다.

### 10.4 명령마다의 확장 줄(개정 12)

진행과 취소로 나타낼 수 없는 것을 같은 두 pipe로 주고받는다. 처음 쓰는 곳은 라이트맵 굽기의 진행 중 미리보기다(Ignis 14.20.2절). 큰 자료는 파일로 두고 확장 줄은 그 이름만 알린다.

- 이름은 1–`MaxProgressExtensionNameBytes`(64) byte의 영문자·숫자·`.`·`_`·`-`다. `ignis.`처럼 쓰는 쪽의 접두사를 붙인다.
- **사건**(자식 → 부모): 9.3절의 `ext` 줄이다.
  - 보내기: `CommandProgress::SendExtension(name, data)`. 어느 스레드에서 불러도 되고, 진행 줄과 같은 잠금 아래에서 쓴다. `data`는 `MaxProgressExtensionDataBytes`(8 KiB)까지다(이스케이프 6배여도 줄 상한 안). 오류: 이름이 규칙에 맞지 않거나 `data`가 UTF-8이 아니면 `InvalidArgument`, 상한을 넘으면 `CapacityExceeded`, JSONL 모드가 아니거나 켜지 않았으면 `Unsupported`, 할당 실패. 부모가 받았는지는 알 수 없다.
  - 받기: `ChildProgressReaderDesc::extension`이다. `Run`을 부른 스레드에서 받은 순서로 부른다. 없으면 버린다(Warning 없음). 이름이나 `data`가 없거나 규칙에 맞지 않으면 깨진 줄이다.
  - 받은 확장 줄은 소식이라 멈춤 시계(10.1절)를 0으로 돌린다. 그래서 계산을 끝낸 스레드만 보낸다. 듣는 스레드가 명령의 답으로 보내면 계산이 멈춘 것을 부모가 알 수 없다.
- **명령**(부모 → 자식): control 줄 `ext <이름> <글자>`다. 글자는 비어도 되고, UTF-8이어야 하며 줄바꿈·CR·NUL을 넣지 못한다.
  - 보내기: `ChildControlSender::Send(name, data)`. 어느 스레드에서 불러도 되고 자식을 기다리지 않는다. 이름마다 아직 쓰지 않은 것은 마지막 하나만 남긴다. `ChildProgressReaderDesc::control`에 넘기면 `Run`이 읽기 반복마다 한 줄씩 쓴다.
  - 받기: `ParentControlListenerDesc::extension`(명령은 `CommandProgressDesc::controlExtension`)이다. 수신 스레드에서 부른다. `Stop`이 돌아온 뒤에는 부르지 않는다.
- **쓰다 만 줄.** `WriteInput`은 시간이 다하면 쓴 만큼만 알린다. `Run`은 나머지를 쥐고 다음 반복에서 이어 쓰고, 줄을 다 쓰기 전에는 다른 줄을 쓰지 않는다. 다음에 쓸 줄은 `cancel`이 확장 줄보다 먼저다. `cancel`도 다 쓰지 못하면 이어 쓴다(개정 12 전에는 다시 쓰지 않았다). 취소한 뒤에는 새 확장 줄을 쓰지 않는다. 자식이 입력을 닫았거나 입력이 pipe가 아니면 그 뒤로 쓰지 않는다.
  - 유예 시간은 취소를 본 때부터 센다. 자식이 입력을 읽지 않아 `cancel`이 들어가지 않아도 유예가 지나면 강제 종료한다.
- 버린 대안: 자식이 읽었다고 답한 뒤 다음 줄을 보내기(답을 보내는 것은 수신 스레드라 계산이 멈춰도 소식이 오고, 위의 이어 쓰기만으로 줄이 섞이지 않는다). 공유 메모리나 새 pipe(자식의 수명과 권한을 다루는 길이 하나 더 생긴다).
