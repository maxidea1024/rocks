# Sparks 디버거(DAP)

기준일: 2026-12-30 · 개정 3 · 상위 문서: [Sparks 언어](SparksLanguage/README.ko.md)(이하 SL) §6·§8·§9.4·§11·§12.4·§13, [bytecode](SparksBytecode.ko.md)(BC), [VM](SparksVm.ko.md), [실행 문맥](SparksRuntime.ko.md)(SR), [도구](SparksTools/README.ko.md)(ST), 요구 항목 SE-B10

VS Code에서 실행 중인 게임이나 Tryout의 Sparks 코드를 멈추고, 한 문장씩 진행하고, 값을 본다. 이 문서는 VM의 정지 지점부터 편집기 확장까지의 설계와 단계(DB1–DB6)를 정한다.

## 1. 요구

| 요구 | 출처 | 절 |
|---|---|---|
| `await`를 넘는 step(같은 실행의 다음 조각으로) | SL §13 | 4.3 |
| 조건 breakpoint는 Pure 문맥으로 평가 | SL §13 | 6.3 |
| watch는 고정된 버퍼를 읽는다 | SL §13·§9.4 | 4.5 |
| breakpoint 중 저장한 코드는 재개 후 첫 reload 경계에 적용 | SL §12.4·§13 | 5.4 |
| Tryout의 여러 process에 동시 연결 | SL §13 | 6.4 |
| 정지 중 쌓이는 큐는 상한이 있고 넘친 수를 센다 | SL §9.4 | 5.3 |
| pc→원문 표, 함수별 breakpoint 표시, native 경계, process·World 표시 | SL §11 | 3·4·6 |

## 2. 구조

~~~text
VS Code ── stdio(DAP) ── SparksLsp dap ── 로컬 채널 ── 게임 process(ScriptDebug) ── VmDebugger ── VmExecution
                          (원문·조건식 컴파일)                 (정지 loop)
~~~

| 자리 | 모듈 | 하는 일 |
|---|---|---|
| 로컬 채널 | `PlatformBase` `Platform/LocalChannel.h`(새 헤더) | 같은 컴퓨터, 같은 사용자의 두 process를 잇는 byte stream |
| 정지·step·값 읽기 | `SparksVm` `SparksVm/VmDebugger.h`(새 헤더) | Core에만 의존한다. 통신과 창을 모른다 |
| 값의 글자 표기 | `SparksVm` `SparksVm/VmValueView.h`(새 헤더) | 레지스터와 버퍼의 값을 목록 한 줄과 펼친 원소로 만든다 |
| 통신 | `SparksDebugLink`(새 모듈, Engine/Source/Runtime) | 메시지 틀, 버전 확인, 게임 쪽 서버 스레드. 메시지의 뜻은 모른다. adapter도 쓴다 |
| 게임 쪽 요청 처리 | `ScriptDebug`(새 모듈, Engine/Source/Runtime) | 정지 loop, World·instance 이름, 필드 읽기와 쓰기. 로딩 단계는 `PlatformWindow`와 같은 `Default`다(MD6) |
| adapter | `SparksTools`의 `RunDebugAdapter`(프로그램 `SparksLsp`의 첫 인자 `dap`) | DAP와 게임 쪽 프로토콜 사이 변환, 원문 경로, 조건식 컴파일 |
| 편집기 | `Tools/VSCode/sparks` | `debuggers` 기여, 실행 구성 |

- **DB-D1. 게임이 DAP를 직접 말하지 않는다.** 원문 파일과 컴파일러 작업 공간은 도구 쪽에 있고, 쿠킹한 Development 게임에는 원문이 없다. 게임은 모듈 경로, 줄, 레지스터 값만 다룬다.
- **DB-D2. 로컬 채널을 쓰고 네트워크 포트를 열지 않는다.** Windows는 named pipe(`PIPE_REJECT_REMOTE_CLIENTS`, 지금 사용자만 허용하는 보안 서술자), POSIX는 Unix domain socket(사용자만 여는 0700 폴더)이다. 디버거는 게임 코드를 멈추고 값을 바꾸므로 다른 사용자나 다른 컴퓨터가 붙으면 안 된다. 모바일 기기 연결은 이 문서의 범위가 아니다(9절).
- **DB-D3. Release에는 없다.** `ScriptDebug`와 `SparksDebugLink`는 Release 타깃이 링크하지 않고, VM의 정지 지점(4.1절)도 `ROCKS_BUILD_RELEASE`에서 컴파일하지 않는다.

## 3. bytecode 디버그 정보(DB1, 형식 25)

지금 `DBUG`에는 명령 단어마다 줄·열이 있다. 지역 변수의 이름과 자리, 문장의 경계는 없다.

- **DB-D4. 문장 표:** `DBUG` 구역 끝에 문장마다 (모듈 단어 번호, 줄, 열)을 단어 번호 순으로 둔다. 단어는 문장이 낸 첫 명령이고, 줄과 열은 문장의 첫 글자다. 첫 명령의 위치로 대신할 수 없다. 여러 줄 호출식은 첫 인자의 명령이 먼저 온다. breakpoint와 step은 이 자리에서만 멈춘다. 줄만 비교하면 인자마다 멈추고 바깥 줄로 되돌아온다.
  - 문장이 명령을 내지 않으면(합쳐진 이동, 바로 다음으로 가는 분기) 다음 문장이 시작하기 전의 첫 단어가 그 문장을 받는다. 그런 단어도 없으면 항목이 없다.
  - 초기값이 있는 필드 선언도 문장이고 자리는 필드 이름이다(`$init`이 실행한다).
  - `while`의 문장은 조건이다. 반복할 때마다 조건에서 다시 멈춘다.
  - `break;`와 `continue;`는 `keepLocals`일 때 바로 다음으로 가는 분기도 지우지 않는다(멈출 자리가 남는다).
  - 블록은 문장이 아니다. 결과 없이 끝나는 함수는 닫는 `}`에 항목이 하나 있다(끝날 때의 값을 본다).
- **함수의 줄 범위:** `FUNC` 항목 끝에 선언의 첫 줄과 끝 줄을 둔다. `$init`은 class 선언의 범위이고, 문장이 없는 `$default`는 0이다. breakpoint를 맞출 함수를 여기서 고른다(4.2절).
- **DB-D5. 지역 변수 표:** 문장 표 뒤에 항목마다 함수 번호, 이름과 타입 표기(문자열 번호), 값이 있는 함수 안 주소 구간 [시작, 끝), 첫 레지스터, slot 수, bank, 매개변수 표시를 둔다. 순서는 함수, 시작 주소, bank, 레지스터다.
  - 구간은 변수가 보이는 범위와 레지스터에 값이 남아 있는 범위의 겹침이다. 구간 밖에서는 그 레지스터를 다른 값이 쓸 수 있다.
  - 블록 배치가 원문 순서와 다를 수 있어 변수 하나가 여러 항목일 수 있다.
  - 새 구역을 두지 않는다. 디버그 정보는 모두 `DBUG`에 모인다.
- **DB-D6. `keepLocals`:** 할당기는 마지막으로 읽은 뒤의 레지스터를 다시 쓰므로, 그대로 두면 아직 범위 안인 변수가 디버거에서 사라진다. 컴파일 옵션 `keepLocals`를 켜면 지역 변수의 값을 선언한 블록의 끝까지 남긴다.
  - 실행 결과는 같다. 합쳐지던 이동이 남아 명령 수는 조금 늘 수 있다.
  - 늘려서 레지스터나 명령 단어의 상한을 넘는 함수는 늘리지 않고 다시 할당한다. 컴파일되는 코드가 옵션에 따라 달라지지 않는다(S1150).
  - 디버거가 붙을 수 있는 구성(Debug·Development)은 켜고, Release와 golden 시험은 끈다. `sparks build`(`--issue-ids` 포함)와 `sparks dump`는 `--keep-locals`로 켠다.
  - 블록 안의 지역은 닫는 `}`에 멈췄을 때도 보인다(값을 놓는 명령보다 앞에서 멈춘다).
  - 값이 남아 있지 않은 자리의 변수는 목록에 없다. 다른 변수의 값을 대신 보이지 않는다.
- **verifier:** 문장의 단어 번호가 커지는 순서이고 명령의 시작인지, 줄과 열이 0이 아닌지, 지역 변수의 함수, 문자열, bank, 레지스터 범위(그 함수의 할당 수 안), 주소 구간, 정렬을 본다. 문장과 지역 변수는 함수마다 그 함수의 구간 안에서 본다. 틀리면 다른 표처럼 `CorruptData`다.
- 두 표는 옵션과 무관하게 늘 쓴다. Shipping 쿠킹이 디버그 정보를 뺄 때는 줄·열과 함께 뺀다(SL §12.5).

## 4. VM 디버거(DB2)

### 4.1 정지 지점

- **DB-D7. opcode를 바꿔 끼우지 않는다.** 모듈은 여러 session과 실행이 함께 읽는 불변 표다. 명령 loop의 맨 앞에서 `VmDebugger::Before(at)`를 부른다. Release 빌드에는 이 호출이 없다(`Attach`는 Unsupported).
- **명령 loop를 디버거용과 보통용으로 따로 컴파일한다**(개정 2). `VmExecution::Run`이 시작할 때 `debugger_`를 한 번 보고 `RunLoop<true>`나 `RunLoop<false>`를 고른다. 실행 중에는 붙이거나 떼지 못하므로 한 번이면 된다. 보통용 loop에는 디버거 코드가 없다. Release는 보통용만 만든다.
  - 개정 1은 loop 하나가 명령마다 `debugger_`를 확인했다. 예측되는 분기 하나라 거의 공짜라고 보았지만, 재 보니 붙지 않은 실행이 7% 안팎 느렸다. 비교가 아니라 loop 안의 호출이 원인이다: 그 호출이 있으면 컴파일러가 loop 전체를 다르게 만든다. 확인을 예산 비교에 합쳐 분기를 없애도 나아지지 않았다.

  | loop | 확인을 뺀 것과의 차이(쌍별 중앙값) | 느린 횟수 | 확인을 뺀 것과 다른 명령 줄(호출 줄 제외) |
  |---|---|---|---|
  | 명령마다 확인(개정 1) | +6.9%, +7.7%(두 번 잼) | 34/36, 32/36 | 2,511 |
  | 예산 비교에 합침(버림) | +8.6% | 35/36 | 재지 않음 |
  | 따로 컴파일(개정 2) | +2.5% | 28/36 | 27 |

  - 잰 조건(2026-12-29): Windows, SparksCli Development, 정수·실수·함수 호출 반복 300개, process의 CPU cycle에서 컴파일만 한 몫을 뺀 값, 순서를 바꿔 가며 36번. 다른 빌드가 함께 도는 중에 쟀다. 따로 컴파일한 것의 2.5%는 명령이 거의 같으므로 코드가 놓인 자리나 측정의 흔들림으로 본다. 조용할 때 다시 재지는 않았다.
- 붙어 있을 때도 매 명령의 일은 비트 검사 한 번이다. 모듈마다 단어 수만큼의 비트 표 둘(문장 시작, breakpoint)을 두고, step이나 pause 요청이 있으면 문장 시작 표를, 없으면 breakpoint 표를 본다. 표는 모듈의 링크 세대마다 처음 실행할 때 만들고, 모듈을 더하거나 빼거나 reload하거나 breakpoint를 바꾸면 버린다. 링크 세대는 process 전체에서 겹치지 않는다(같은 주소에 다시 만든 모듈을 옛 모듈로 알지 않는다). 만들다 할당에 실패하면 client에 알린다(`OnModuleUnavailable`).
- 붙어 있는 동안 명령마다 지금 자리를 맨 위 frame의 `pc`에 적는다. host 호출 안의 중첩 진입에서 멈춰도 바깥 frame의 자리가 맞는다.
- `VmDebugger`는 session마다 하나다(`Attach`·`Detach`). 실행 중에 붙이거나 떼지 않는다. session이 먼저 사라지면 스스로 떨어진다.
- 정지는 `VmDebugClient::OnStopped`를 부르는 것이다. 돌아온 값대로 이어 간다: `Ignore`(멈추지 않은 것으로 한다. 진행하던 step과 pause 요청이 남는다), `Continue`, `StepOver`, `StepInto`, `StepOut`. 이 호출 안에서 값을 읽고 쓰고 breakpoint를 바꿀 수 있다. 게임 코드를 새로 시작하는 session 함수(hook·이벤트·Advance)는 `running_` 검사가 거부한다.
- 초기값 캡처(`this` 없는 임시 실행, ScriptRuntime 9절), reload가 새 초기값을 미리 재는 실행, 식 평가 중에는 멈추지 않는다.

### 4.2 breakpoint

- 요청은 (모듈 경로, 줄)이다. 그 줄을 덮는 함수 가운데 가장 좁은 것(class 본문의 `$init`보다 메서드)을 고르고, 그 안에서 요청한 줄이나 그 뒤 첫 문장의 줄로 맞춰 돌려준다. 덮는 함수가 없거나 뒤에 문장이 없으면 확인되지 않은 breakpoint다.
- 맞춘 줄에서 함수마다 첫 문장에 건다. 한 줄에 함수가 둘이면 둘 다, 한 줄에 문장이 둘이면 첫 문장에만 건다. 필드 초기값의 줄에도 걸린다.
- 요청한 줄을 기억하므로 reload한 모듈과 나중에 더한 모듈에 다시 맞춘다. 정지 실행이 쥔 옛 revision에도 건다.
- 조건(6.3절), 횟수 조건, 메시지(멈추지 않고 로그)는 client(`ScriptDebug`)가 판정하고 `Ignore`를 돌려준다. 조건 평가가 fault면 멈추고 그 까닭을 보인다(조용히 건너뛰지 않는다).

### 4.3 step

| 종류 | 다음 정지 |
|---|---|
| over | 같은 실행에서 깊이가 시작 깊이 이하인 다음 문장 시작. 함수가 끝나 얕아지면 시작 깊이도 함께 낮아진다(부른 쪽의 남은 인자 호출에 들어가지 않는다) |
| into | 같은 실행의 다음 문장 시작(깊이 무관). native 함수 안으로는 들어가지 않는다 |
| out | 같은 실행에서 깊이가 시작 깊이보다 작은 다음 문장 시작 |

- 깊이는 하위 실행의 바깥 frame까지 센 frame 수다. 중첩 진입(host 호출 안의 `$init`·Awake·Enable·동기 호출)은 바깥 실행의 더 깊은 frame이다. over는 건너고 into는 들어간다.
- **DB-D8. `await`를 넘기:** 최상위 진입마다 새 실행 번호를 매기고, 정지 실행이 그 번호를 보관했다가 재개할 때 되돌린다. step은 번호와 깊이를 기억하므로 재개된 실행의 다음 문장(보통 `await` 다음)에서 멈춘다. 그 사이 다른 실행은 자기 breakpoint에서만 멈춘다.
  - 하위 실행(`All`·`Race` 인자)이 기다리며 갈라지면 새 번호를 받는다. step이 그 안에 있었으면 step도 따라간다. 하위 실행이 끝나면 step은 그 끝을 기다리는 실행으로 옮긴다.
  - 다른 실행이 breakpoint에 멈추면 기다리던 step은 버린다(`Ignore`면 남는다).
  - 실행이 취소되거나 맨 아래 frame이 반환하면 step은 끝나고 게임은 계속 돈다. 다음 실행으로 새지 않는다.

### 4.4 fault와 pause

- fault는 stack을 풀기 전에(`MakeFault`의 `Unwind` 앞) 멈춘다. `SetStopOnFault`(기본 켬)로 고른다. 재개하면 fault는 원래대로 처리된다(되돌리거나 무시하지 않는다). 재개할 수 없어 끝나는 정지 실행의 fault(결과 버퍼의 예산 초과 등)는 도는 frame이 없으므로 멈추지 않고 평소처럼 기록만 한다.
- 명령 예산 초과도 fault다. 정지해 있는 시간은 명령 예산과 무관하다(예산은 명령 수다).
- pause 요청(`RequestPause`, 아무 스레드)은 다음 문장 시작에서 멈춘다. 도는 실행이 없으면 다음 실행이 시작할 때 멈춘다. 다른 까닭으로 먼저 멈추면 요청은 이루어진 것이다. 이루어지기 전에 디버거가 떠나면 요청을 버린다(`CancelPause`).

### 4.5 값 읽기

- stack 0번은 지금 실행이고(중첩 진입의 바깥 frame까지 이어지며 사이에 native 경계 표시가 있다), 그 밖의 번호는 `await`로 정지한 실행이다. 같은 함수(`Frames`·`Locals`)로 읽는다. 정지 뒤 다시 링크한 모듈의 실행은 목록에 없다(재개할 때 취소된다).
- 변수는 지역 변수 표에서 지금 주소를 덮는 항목이다. 부른 함수의 창과 겹치는 자리는 그 함수가 바꿨을 수 있으므로 `<not available here>`다. 객체는 host의 필드 접근으로, struct·Array·Map·Set은 버퍼로 펼친다. 원소는 한 번에 100개까지 요청한 구간만 준다.
- **DB-D9.** 읽는 동안 그 버퍼에 참조를 하나 쥔다(SL §9.4 — 고정된 버퍼). 참조는 정지가 끝날 때 게임 스레드에서 모두 놓는다. 읽기는 유지 자원을 얻지 않고, 객체를 살려 두지 않고, Changed를 내지 않는다.
- 객체의 Sparks 필드는 VM instance에서, 엔진 필드는 reflection의 값 순회(`VisitValues`)로 읽는다. 순회는 값마다 필요한지 먼저 묻고(`ValueVisitor::WantsValue`) 필요 없는 값은 읽지 않으므로, 큰 배열의 한 구간만 볼 때 나머지를 만들지 않는다. 디버거에는 저장하지 않는 Transient 필드도 보인다(`TextCodecOptions::includeTransient`).
- 값 바꾸기는 지역 변수와 필드의 bool·정수·실수·enum·string이다. 지역은 `SetLocal`·`SetLocalBuffer`로 레지스터에 쓴다. Sparks 필드는 스크립트의 대입과 같은 길(범위 검사, Changed, `@net` 권한 검사)을 지난다. 엔진 필드는 콘솔 `obj.set`과 같은 텍스트 대입(setter, 검증, Changed)이고 ReadOnly 필드는 거부한다. tag는 이름으로 넣는다. 버퍼를 함께 쓰는 값은 복제한 뒤 바꾼다. VM이 유지 자원을 쥔 참조 지역(`held`)은 바꾸지 않는다(Unsupported).

## 5. 게임 쪽 서버(DB3·DB4)

### 5.1 로컬 채널(DB3)

PlatformBase의 `Platform/LocalChannel.h`다. PlatformBase는 Core의 `Result`·`Array`를 쓰지 않으므로 상태는 `FileStatus`·`FileTransfer`이고 목록은 부르는 쪽 버퍼에 쓴다.

~~~cpp
// 여는 쪽. 이름은 <접두>-<이 프로세스의 pid>다.
FileStatus LocalListener::Open(const char* prefix, usize prefixBytes);
FileStatus LocalListener::Accept(LocalConnection& connection);   // 연결 하나를 기다린다
// 붙는 쪽.
FileStatus LocalConnection::Connect(const char* prefix, usize prefixBytes, uint32 processId,
                                    uint32 timeoutMilliseconds);
FileTransfer Read(void* buffer, usize capacity);
FileTransfer Write(const void* data, usize bytes);
void Shutdown();   // LocalListener와 LocalConnection 모두. 다른 스레드에서 막힌 호출을 깨운다
// 지금 채널을 연 프로세스의 pid 목록이다.
FileStatus EnumerateLocalChannels(const char* prefix, usize prefixBytes, uint32* processIds,
                                  usize capacity, usize& count);
~~~

- 읽기와 쓰기는 표준 스트림과 같은 규칙이다: 데이터가 있으면 1 byte 이상, 상대가 닫으면 남은 데이터를 다 준 뒤 `EndOfFile`이다. 한 연결의 `Read` 하나와 `Write` 하나는 서로 다른 스레드에서 함께 돌 수 있다.
- 깨우기는 `Close`가 아니라 `Shutdown`이다. 다른 스레드가 handle을 쓰는 중에 닫으면 재사용된 handle을 건드릴 수 있으므로, `Shutdown`이 막힌 호출을 `NotOpen`으로 끝낸 뒤 그 스레드를 회수하고 닫는다.
- 접두는 1~32글자의 영문자·숫자·`-`·`_`다. 붙는 쪽은 `Accept`를 기다리지 않고, 먼저 쓴 byte는 `Accept` 뒤에 읽힌다.
- Windows: byte 방식의 named pipe(`PIPE_REJECT_REMOTE_CLIENTS`)이고 소유자와 유일한 허용 항목이 현재 사용자인 보안 서술자를 쓴다. pipe 이름은 누구나 먼저 만들 수 있으므로 붙는 쪽도 소유자가 자신인지 확인하고, 서버가 붙은 사용자로 행세하지 못하게 식별 수준으로만 연다. 다음 연결용 instance를 늘 하나 만들어 두므로 이름이 사라지는 틈이 없다.
- macOS: `/tmp/rocks-<uid>`(0700, 주인과 권한을 매번 확인) 안의 Unix domain socket이다. 목록을 읽을 때 끝난 프로세스의 socket 파일을 지운다. macOS에서는 실행해 보지 못했다(Android 도구로 문법만 확인 — Mac 확인 단계에서 시험을 돌린다).
- Android와 iOS는 `Unsupported`다(9절).
- 시험은 sleep 없이 신호로 순서를 만든다. 다른 프로세스와의 왕복, 정리하지 못하고 죽은 프로세스의 이름은 자식 프로세스로 확인한다.

### 5.2 프로토콜과 스레드

- 메시지는 길이(u32) 뒤 JSON 하나다(Core의 JSON 읽기·쓰기). 하나의 상한은 16 MiB다.
- 첫 메시지는 양쪽의 인사다: `{"protocol", "process", "project", "kind"}`. 버전이 다르면 `kind` 대신 `error`에 까닭을 적어 보내고 닫는다.
- 요청은 `{"id", "command", …}`, 대답은 `{"id", "ok", …}`이며 실패면 `error`에 까닭이 있다. 게임이 먼저 보내는 것은 `{"event", …}`이다.

| event | 때 |
|---|---|
| `started` | 스크립트 session이 묶였다 |
| `modules` | 모듈을 더하거나 빼거나 reload했다(모듈마다 경로와 원문 hash — `started`에도 있다) |
| `stopped` | 멈췄다(까닭, fault의 종류, 함수·경로·줄·열) |
| `continued` | 디버거의 요청 없이 이어 간다(Strata의 Resume과 Stop, 창 닫기) |
| `output` | 로그 한 줄 |
| `ended` | session이 풀렸다. 채널은 열려 있다 |

- 채널은 프로그램이 도는 동안 열려 있고, 스크립트 session은 그 사이에 묶이고 풀린다. 그래서 Tryout을 시작하기 전의 Strata에도 붙어 breakpoint를 걸 수 있다.
- 스레드는 셋이다: 연결을 받는 스레드, 요청을 읽는 스레드, 보내는 스레드. 요청은 상한 있는 큐(1,024개)에 넣고, 큐가 차면 읽기를 멈춘다(요청을 버리지 않는다). 요청은 모두 게임 스레드가 처리한다: 도는 중에는 프레임마다 한 번, 정지 중에는 정지 loop가 바로. pause만 읽는 스레드가 표시를 세워 도는 실행에 바로 닿는다.
- 보내지 못한 로그가 4 MiB를 넘으면 새 로그를 버리고, 자리가 나면 버린 수를 알린다. 대답과 다른 event는 버리지 않는다.
- 자식이 있는 값에는 `ref`가 있다. 자식 수를 미리 세지 않은 값(엔진 객체·struct)에는 `children`이 없다.
- **DB-D13. 큐에는 byte 상한도 있다.** 꺼내지 않은 요청이 16 MiB를 넘으면 읽기를 멈추고, 상대가 읽지 않아 보내지 못한 대답과 event가 64 MiB를 넘으면 연결을 끊는다(`CapacityExceeded`). 대답을 골라 버리면 adapter가 영영 기다리므로 버리지 않고 끊는다.
- 서버를 닫을 때는 이미 보낸 것(`ended`)이 상대에게 닿기를 최대 1초 기다린다.
- 끊겼다는 알림은 큐 밖에 따로 둔다. 할당에 실패해도 잃지 않고, 게임 스레드가 그것을 볼 때까지 다음 연결을 받지 않는다.
- pause 요청은 읽는 스레드가 센 번호로 다룬다. 이미 이루어진 요청을 게임 스레드가 다시 세우지 않고, 멈춘 동안 온 요청으로 재개 뒤에 다시 멈추지 않는다. pause의 대답과 `stopped`의 순서는 정하지 않는다.
- 연결은 한 번에 하나다. 두 번째 연결은 까닭과 함께 거부한다. 연결이 끊기면 breakpoint를 모두 지우고 멈춰 있던 실행을 이어 간다(`Continue`로 돌아온 뒤 실행이 끝나면 뗀다). 디버거가 죽어도 게임이 멈춘 채 남지 않는다.
- **DB-D12. 여는 자리는 `ScriptDebugService` 하나다**(process마다). Strata는 셸이 시작할 때 열고(`ShellSparksDebug`, 사람 없는 실행은 열지 않는다), 게임은 `ScriptDebugSubsystem`이 설정 `script.debug`가 켜진 때만 연다. `ScriptGameSubsystem`을 넣는 호스트가 `ScriptDebugSubsystem`을 함께 넣으면, 열린 서비스가 있으면 그것에 묶이고 없으면 설정을 본다. 둘 다 아니면 VM에 디버거를 붙이지 않는다. 지금 이 짝을 넣는 호스트는 Tryout이다.
- `script.debug`와 `script.debug_wait`는 부팅 설정이다(기본 꺼짐). 프로그램의 첫 World를 열 때 한 번만(레벨을 바꿀 때는 기다리지 않는다), 스크립트의 첫 `Awake`보다 앞에서 붙어 있는 디버거가 `start`를 보내기를 기다린다. `script.debug_wait`가 켜져 있으면 디버거가 붙을 때까지도 기다린다. `start`를 한 번 받으면 그 기다림은 끝난다: 디버거가 바로 떠나 요청과 끊김을 한꺼번에 받아도 다시 기다리지 않는다. `start`를 보내지 않고 떠난 디버거는 붙지 않은 것과 같다.
- 한 process에서 디버깅하는 session은 하나다. 둘째 session은 Warning을 남기고 디버거 없이 돈다.

### 5.3 정지 loop

- **DB-D10. 게임 스레드가 그 자리에서 기다린다.** VM 실행은 native 함수 안의 loop이므로 실행 조각 가운데에서 프레임을 끝낼 수 없다. 같은 process의 다른 World도 게임 스레드에서 돌므로 함께 멈춘다. 렌더 스레드와 worker는 멈추지 않는다.
- 기다리는 방법은 프로그램이 준다(`ScriptDebugPump`의 `Stopped`·`Wait`·`Wake`·`Resumed`). `Wait`가 false를 돌려주면 프로그램을 끝내려는 것이므로 디버거를 떼고 실행을 이어 간다. 창이 있는 프로그램은 OS 메시지를 처리하며 기다린다(`ScriptDebugWindowPump` — 창이 "응답 없음"이 되지 않는다). Strata는 이 사이에 화면도 그린다(DB-D18). 이 안에서는 World를 진행하지 않고, 레벨을 바꾸지 않고, reload를 적용하지 않는다. 창 크기를 끄는 동안의 바로 그리기도 World를 진행하므로 끈다(`UiWindowSet::HoldFrames`).
- **멈춘 채로 창을 닫을 수 있다.** 이때는 `PumpEvents`가 불리지 않으므로 기다리는 쪽이 `Engine::IsExitPending`으로 묻는다(`RequestExit`를 불렀거나 `EngineLoopHooks::IsExitPending`이 창이 닫혔다고 답한다).
- **정지한 시간은 게임 시간이 아니다.** 이어 갈 때 `Engine::ResumeAfterStop`에 멈춘 시간을 알린다. 엔진은 다음 프레임의 delta와 지금 프레임의 통계에서 그 시간을 뺀다(최대 delta로 자르는 데 기대지 않는다).
- **정지 중 받은 입력은 버린다.** 엔진은 이어 갈 때 `EngineLoopHooks::OnExecutionResumed`를 부르고, 창 입력을 엔진에 넘기는 호스트가 그때 쌓인 입력을 버리고 눌린 상태를 모두 푼다(정지 중 뗀 키가 눌린 채 남지 않는다). Tryout에는 아직 창 입력이 없다. Tryout viewport가 입력을 이을 때 이 hook을 구현한다.
- 네트워크 게임이 멈추면 상대는 시간 초과로 연결을 끊는다. 같은 hook으로 네트워킹이 시간 초과를 늘릴 수 있다(적용은 NW 단계).

### 5.4 reload와 종료

- reload 요청은 정지 중에도 받는다. 적용은 원래 자리(프레임 끝)이므로 재개 뒤 첫 경계가 된다. 따로 미루는 장치는 없다.
- 멈춰 있을 때 Tryout Stop을 누르면 디버거를 떼고(breakpoint 해제) 실행을 이어 간 뒤 평소대로 멈춘다. 실행 조각을 가운데서 버리지 않는다.

## 6. adapter(DB5a·DB5b)

### 6.1 DAP

- **DB-D14. adapter는 프로그램 `SparksLsp`의 `dap` 인자다.** 편집기 확장은 이미 이 프로그램을 찾아 띄우고, 틀(`LspFraming`)·작업 공간 읽기·컴파일러를 함께 쓴다. 표준 입출력으로 DAP를 말한다. 종료 코드는 0(disconnect), 1(말없이 끝난 입력), 2(인자 오류), 3(입출력·할당 실패)이다.
- 요청: initialize, attach, setBreakpoints, setExceptionBreakpoints(`fault`), configurationDone, threads, stackTrace, scopes, variables, setVariable, evaluate, exceptionInfo, continue, next, stepIn, stepOut, pause, disconnect. 조건·횟수·메시지와 breakpointLocations는 DB5b다. 모르는 요청은 까닭과 함께 거절한다.
- `launch`는 없다. 쿠킹한 게임을 스크립트와 함께 띄우는 독립 실행 프로그램이 생기면 더한다. 지금 스크립트가 도는 곳은 Strata의 Tryout이고 거기에는 attach로 붙는다.
- attach 인자: `processId`(없으면 채널을 연 process가 하나일 때 그것, 여럿이면 목록과 함께 거절), `workspaceFolders`(원문을 찾을 폴더, 필수). attach가 끝나면 `initialized`를 보내고, `configurationDone`을 받은 뒤에 게임에 `start`를 보낸다. 게임이 아직 스크립트를 돌리지 않으면 다음 `started` 때 보낸다.
- 스레드는 셋이다. 본 스레드가 편집기의 요청과 게임의 event를 온 순서대로 처리하고, 두 스레드는 읽기만 한다. 본 스레드가 게임의 답을 기다리는 중에도 pause와 disconnect는 편집기를 읽는 스레드가 게임에 바로 전한다. 처리하지 못한 로그가 10,000줄을 넘으면 새 로그를 버리고 버린 수를 알린다.
- DAP thread: 1번은 게임 스레드다. 2번부터는 `await`로 정지한 실행이다(이름은 함수, 최대 200개). 정지한 실행의 stack과 변수도 볼 수 있고, step은 1번만 된다.
- scope는 Locals(메서드에서는 `this`가 있고 펼치면 필드다)와 World(이름, 종류, 프레임 번호)다. 게임의 로그는 output 이벤트로 온다.
- 값과 frame의 번호는 멈춘 동안만 쓸 수 있다. 다음에 멈추면 새로 매긴다. 옛 번호로 물으면 거절한다.
- 값을 바꾸면 setter와 알림 함수가 다른 값도 바꿨을 수 있다. 편집기가 `invalidated`를 알면 변수를 다시 묻게 한다.
- 게임이 끝나면(`ended`) 붙은 채 다음 게임을 기다린다. process가 끝나면 `terminated`를 보내고, 같은 세션에서 다시 attach할 수 있다.

### 6.2 원문

- 모듈 경로를 작업 공간의 파일로 바꾸고, 파일의 content hash를 실행 중인 모듈의 hash와 견준다. 다르면 breakpoint를 확인되지 않은 것으로 표시하고 "source is newer than the running module"을 보인다. 틀린 줄에서 멈추지 않는다. stack의 그런 파일은 옅게 보인다(`presentationHint: deemphasize`).
- 편집기는 게임보다 먼저 breakpoint를 건다. 확인하지 못한 것에는 까닭을 붙이고(작업 공간의 파일이 아님, 게임이 돌지 않음, 모듈을 읽지 않음, 원문이 다름, 코드가 없는 줄), 게임이 시작하거나 모듈이 바뀔 때마다 파일을 다시 읽어 맞추고 달라진 것을 `breakpoint` event로 알린다.
- 같은 모듈 경로가 여러 패키지에 있으면 원문 hash가 맞는 파일을 고른다.

### 6.3 조건식과 watch

- **DB-D11. 식은 adapter가 컴파일하고 게임이 실행한다.** 쿠킹한 게임에는 컴파일러와 원문이 없고, 두 쪽이 같은 규칙으로 식을 읽어야 한다.
- **DB-D15. 식을 멈춘 자리의 원문에 문장으로 넣어 컴파일한다.** 매개변수로 바꾼 함수를 만들면 그 자리의 이름·타입·`!= null` 좁힘을 따로 흉내 내야 하고, 이름으로 쓸 수 없는 타입(import하지 않은 모듈의 struct)의 지역은 넘길 수 없다.
  - `InsertProbe`(`SparksCompiler/Probe.h`)가 멈춘 자리를 담은 문장 앞(블록의 닫는 `}`에 멈췄으면 그 앞)에 `(식);`을 넣은 원문을 만든다. 필드 초기값에는 문장이 없으므로 식을 계산할 수 없다.
  - `Compilation::SetProbe`가 그 문장을 식으로 알린다. 버린 결과(S0713) 대신 값이 있는지와 기대 타입(조건은 `bool`, 메시지는 `string`)을 본다. 효과는 `@pure` 함수와 같은 규칙이고(쓰기·`emit`·`await`·생성·로드를 막는다) 둘러싼 함수의 효과에는 더하지 않는다.
  - 코드는 그 식만 낸다. 식이 쓴 지역과 `this`가 매개변수인 함수 `$probe` 하나를 담은 모듈이고, 원문 모듈의 선언도 모두 import로 가리킨다. 게임이 실행 중인 모듈에 잇기 때문에 객체의 필드와 메서드가 바로 맞고, 고치지 않은 코드를 다시 보내지 않는다.
  - 컴파일은 게임이 모듈을 읽은 때의 작업 공간으로 한다. adapter가 그때의 원문을 기억하므로 멈춘 동안 파일을 고쳐도 식을 계산할 수 있다.
- 게임은 받은 bytecode를 다른 모듈처럼 verifier와 링크에 통과시킨 뒤 중첩 진입으로 실행한다(`VmDebugger::Evaluate`). 매개변수는 `$probe`의 지역 변수 표에서 이름·타입·bank·slot 수가 모두 같은 지역을 찾아 채운다. 값이 남아 있지 않으면 그 이름을 들어 거절한다.
  - 명령 예산은 게임 실행과 나눈 별도 100만이고 instance의 fault 횟수에 넣지 않는다. 식 안에서는 멈추지 않는다.
  - `Random`은 `@pure`에서도 쓸 수 있으므로 식에는 stream의 사본을 준다. 아직 seed를 받지 않은 stream이면 0에서 시작한 사본이다(host에 seed를 물으면 World의 seed 순번이 올라 그 뒤 게임의 난수가 달라진다). 식이 native 함수를 거쳐 다른 객체의 스크립트로 들어가도 그 객체의 stream과 fault 횟수는 그대로다. `Log` 기록도 버린다. 식이 게임을 바꾸지 않는다.
  - 결과가 가리키는 모듈은 다음에 이어 갈 때까지 둔다(펼쳐 볼 수 있다).
- 엔진 binding schema는 `--schema <폴더>`나 attach의 `schemas`로 준다(언어 서버와 같은 설정). 없으면 엔진 타입을 쓰는 모듈의 식을 컴파일할 수 없고, 그 까닭을 보인다.
- 이름, `.필드`, `[원소]`만 있는 식은 컴파일하지 않고 변수 트리에서 읽는다(버퍼 고정 — 4.5절). 찾지 못하면 컴파일한다(`Math.Pi`, 다른 이름공간).
- 식의 bytecode는 `.sparkc` 형식 그대로 Base64 글자로 보낸다(메시지가 JSON이다).
- **조건·횟수·메시지:** adapter는 `matchLines`로 줄마다 멈출 문장의 자리(줄·열)를 먼저 묻고, 자리마다 식을 컴파일해 `setBreakpoints` 하나로 보낸다. 게임은 이 요청의 원문 hash가 실행 중인 모듈과 다르면 거절한다. 조건 없는 breakpoint가 잠깐 걸리는 틈이 없다.
  - 조건은 `bool` 식이다. 메시지의 `{식}`은 문자열 보간으로 바꿔 `string` 식으로 컴파일하고, 게임은 멈추지 않고 그 글자를 로그로 보낸다. 식이 틀리면 그 breakpoint는 확인되지 않고 진단이 까닭이다.
  - 횟수는 조건이 참인 횟수다. `5`와 `==5`는 다섯 번째, `>`·`>=`·`<`·`<=`는 그 비교, `%5`는 다섯 번마다다. 줄, 조건, 횟수, 메시지가 모두 같은 breakpoint를 다시 보내면 세던 수를 잇는다.
  - breakpoint가 남긴 로그 event에는 모듈 경로와 줄이 있어, 편집기가 그 줄로 이동한다. 한 줄은 16 KiB까지다.
  - 조건이나 메시지의 계산이 fault면 멈추고 까닭을 로그로 알린다(조용히 건너뛰지 않는다).
  - 식은 한 원문에 맞춰 컴파일한 것이다. 게임은 식을 받을 때의 원문 hash를 기억하고, 멈춘 모듈의 hash가 같을 때만 계산한다. 줄은 늘 멈춘 모듈의 코드로 맞춘다.
    - 게임이 코드를 새로 읽으면 adapter가 새로 보낼 때까지(다음 요청 처리) 새 코드의 조건 breakpoint는 멈추지 않는다. 조건을 모르는 채 멈추면 저장할 때마다 엉뚱하게 멈춘다. 식이 쓰는 다른 모듈이 바뀌어 이을 수 없게 된 때도 같다. 관계없는 모듈의 변화에는 쉬지 않는다.
    - `await`로 정지했던 실행이 reload 앞의 코드를 이어 도는데 식은 새 코드의 것이면, 멈추고 그 까닭을 알린다. 조건 없는 breakpoint는 옛 코드에서도 멈춘다.

### 6.4 여러 process

- DAP 세션 하나가 process 하나다. attach는 pid 하나에 붙거나 모두에 붙는다.
- **DB-D16. 목록은 게임에 물어서 만든다**(DB6a). 열린 채널의 이름에는 pid만 있으므로, 인사에 `"query": true`를 실으면 게임은 프로젝트와 종류를 답하고 끊는다. 게임 스레드는 이 연결을 모른다. 이미 디버거가 붙은 게임은 거절하면서 같은 것을 알려 준다. 답하지 않는 게임은 2초까지만 기다리고, 그 뒤 10초 동안은 다시 묻지 않고 답하지 않는다고 적는다.
  - 묻는 연결이 떠나는 사이에 붙는 디버거를 "이미 붙어 있다"고 거절하지 않게, 인사가 끝나지 않은 연결이 있으면 다음 연결은 그것이 끝나기를 기다린다. 게임은 받은 뒤 1초 안에 인사를 끝내지 않은 연결을 다음 연결이 없어도 끊는다. 묻는 쪽이 기다리는 시간(2초)보다 짧아서, 말없는 연결 하나 때문에 게임이 답하지 않는 것으로 보이지 않는다.
  - 붙는 쪽도 인사의 답을 정한 시간까지만 기다린다(`Busy` — "Process 12 does not answer").
  - `SparksLsp dap --list`가 목록을 JSON 배열 `[{"process","project","kind","problem"?}]` 한 줄로 쓴다. `problem`은 붙을 수 없는 까닭(다른 디버거, 다른 버전, 답 없음)이다. 편집기 확장의 선택 창이 이것을 쓴다.
  - `processId`가 없을 때는 붙을 수 있는 process가 하나면 그것에 붙고, 여럿이면 종류와 프로젝트를 든 목록과 함께 거절한다.
- **DB-D17. attach의 `allProcesses`는 지금 있는 process와 나중에 뜨는 process 모두에 붙는다**(DB6b). 이 세션이 첫 process를 맡고, 나머지는 편집기에 `startDebugging` 역요청을 보내 세션을 더한다. 새로 뜬 process는 따로 도는 스레드가 1초마다 목록을 보고 찾는다. 답하지 않는 process를 기다리는 동안에도 이 세션은 요청에 답한다. 다른 디버거가 붙은 process는 건너뛰고, 떨어지면 붙는다. 편집기가 `supportsStartDebuggingRequest`를 알리지 않았으면 첫 process에만 붙고 그렇게 알린다. 이 세션의 process가 끝나면 새 process를 찾는 일도 끝난다(더한 세션들은 그대로다).
  - 부탁한 세션이 붙지 못하고 process가 그대로 비어 있으면 10초, 20초 뒤에 다시 부탁한다. 세 번 부탁하고도 40초 동안 붙지 않으면 콘솔에 한 번 알리고 그만둔다.
  - 디버거가 붙은 것을 본 뒤에 다시 비었으면 사람이 그 세션을 끝낸 것이다. 되살리지 않는다.
  - 목록에서 두 번 잇달아 빠진 process는 끝난 것으로 치고 잊는다. 같은 번호의 새 process에는 다시 부탁한다.

## 7. 편집기(DB6)

- **VS Code(DB6a):** `package.json`에 `debuggers`(type `sparks`, 언어 `sparks`), `breakpoints`, attach 구성 예를 더한다. launch는 없다(DB-D14).
  - adapter는 언어 서버와 같은 칸의 실행 파일을 `dap`으로 띄운다(ST 12.3.1절). 언어 서버가 시작하지 못했어도 칸이 있으면 디버깅은 된다.
  - 구성 없이 F5를 누르면 붙을 process를 찾는다. 하나면 바로 붙고 여럿이면 고르는 창을 띄운다. 구성에서는 `"processId": "${command:PickProcess}"`로 같은 창을 쓴다.
  - `workspaceFolders`는 비우면 연 폴더 전부, `schemas`는 비우면 설정 `sparks.server.schemas`다.
- **DB-D18. Strata는 멈춘 동안 화면을 계속 그리되, 입력은 Resume과 Stop만 받는다**(DB6c). 멈춘 자리는 셸 프레임의 한가운데(Tryout의 `RunFrame` 안)다. 여기서 편집 명령을 받으면 명령마다 "지금 들어가도 되는가"를 따로 막아야 하고, 하나라도 빠뜨리면 World와 undo 기록이 프레임 가운데에서 바뀐다. 그래서 명령이 아니라 입력을 한 곳에서 막는다.
  - `UiWindowSet::HoldFrames`가 정지를 시작하고 `DrawHeldFrame`이 창의 배치와 그리기만 한 번 돈다. 프레임 갱신, 백그라운드 갱신, 장면 그리기 hook은 부르지 않고 창을 여닫지 않는다. viewport에는 마지막 장면이 남는다. `ReleaseFrames`가 정지를 끝낸다.
  - **멈춘 동안 UI는 hover만 받는다.** 누름은 요소에 보내지 않는다. 창 집합이 누른 자리의 요소로 Resume과 Stop을 알아보고, 같은 단추 위에서 떼면 그 일을 바로 부른다. 요소에 누름을 보내면 초점이 옮겨 가며 입력하던 값이 확정되고, 누름 없는 뗌만으로 메뉴를 여는 요소도 있다.
  - 정지를 시작하고 끝낼 때 초점, 열린 메뉴, 끌기를 건드리지 않는다(풀면 편집이 확정된다). 그것을 끝내는 이벤트(정지 앞에 누른 것의 뗌, 다른 앱으로 초점이 옮겨 감, 창 테두리 누름)는 이어 간 프레임의 창 갱신으로 미룬다. 키, 글자, 휠, OS 파일 끌기는 버리고, 버린 누름의 뗌은 이어 간 뒤에 와도 버린다. 눌러 둔 포인터가 있으면 이동도 버린다(끌기가 값을 바꾼다).
  - 모달 창이 열려 있어도 Resume과 Stop은 눌린다. 창을 옮기고, 최소화하고, 주 창을 닫는 일은 된다(주 창을 닫으면 5.4절처럼 이어 간 뒤 끝난다. 모달이 막은 주 창의 닫기 요청은 평소처럼 거절된다).
  - 셸 self-test가 세션 시작 안에서 정지를 흉내 내 이 화면을 `Saved/RocksStrata/SparksStopped.ppm`에 캡처한다. 그래서 `UiWindowSet::CaptureWindow`는 멈춘 프레임에서도 부를 수 있다.
  - 정지 프레임에서도 UI의 타이머와 애니메이션은 돈다(알림이 나타나고 툴팁이 뜬다). 타이머에서 World를 바꾸는 UI를 만들면 안 된다.
  - 창 집합이 창을 돌고 있는 자리(모달 프레임, 바로 그리기, OS 대화상자)나 `Step` 밖에서 멈추면 그릴 수 없다. 이때는 OS 메시지만 처리한다.
  - 기다리다 할 일이 없을 때(15 ms)만 그린다. 디버거의 요청이 그리기를 기다리지 않는다.
- **표시는 툴바와 알림이다.** Tryout viewport가 아직 없으므로 띠를 그릴 자리가 없다. 툴바의 Play 구역은 pause 때처럼 Resume과 Stop을 보인다. 셸 알림 하나가 멈춘 파일과 줄(fault면 그 종류)을 보이고, Resume과 Stop 단추를 단다(툴바가 좁아 단추가 넘침 메뉴로 들어가도 누를 수 있다). step하는 동안에는 알림의 글자만 바꾸고, 다시 돌기 시작한 지 0.25초가 지나면 지운다.
- Resume은 `ScriptDebugController::Continue`, Stop은 세션에 끝내기를 표시한 뒤 `Abandon`이다. 첫 `Awake`에서 멈추면 세션은 아직 시작하는 중이므로, 시작 중의 끝내기 요청도 기억했다가 시작이 끝난 다음 프레임에 끝낸다. 디버거가 붙기를 기다리는 동안(`script.debug_wait`)에도 같은 화면이 나온다. 이때 Resume은 기다리지 않고 시작한다.
- 게임이 디버거의 요청 없이 이어 가면 `continued`를 보낸다. 편집기의 정지 표시가 남지 않는다.

## 8. 단계와 시험

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| DB1 | 문장 표, 지역 변수 표, `keepLocals`, 형식 25 | `.bc` golden, 왕복, 항목 변조마다 CorruptData, `keepLocals`가 실행 결과를 바꾸지 않음(실행 corpus 전체를 두 옵션으로 돌려 결과를 비교한다. 명령 수는 비교하지 않는다) |
| DB2 | `VmDebugger` | 줄 맞춤, step 셋, `await`를 넘는 step, 취소된 step, 중첩 진입, 재귀, fault 정지, 값 읽기와 쓰기, 정지가 실행 결과·명령 수를 바꾸지 않음, 버퍼 수가 0으로 돌아옴, 붙지 않은 상태의 실행 시간 |
| DB3 | `LocalChannel` | 왕복, 큰 메시지, 상대 종료, 닫아서 깨우기, 끝난 process의 이름 정리, 다른 사용자 거부(보안 서술자 확인) |
| DB4 | `VmValueView`, `SparksDebugLink`, `ScriptDebug`, Strata 셸 채널 | 통신 왕복과 버전 불일치, 실제 World에서 정지·재개, 끊기면 이어 감, 정지 시간이 delta에 없음, 정지 중 reload, 객체 필드 읽기와 쓰기, 프로그램의 서비스에 묶임 |
| DB5a | `SparksLsp dap` | 실제 게임 쪽 제어기와 메모리 채널로 이은 DAP 대화(정지·step·값 읽기와 쓰기·원문 불일치·pause·다시 붙기), 틀린 요청의 까닭, 틀린 메시지로 죽지 않음 |
| DB5b | `InsertProbe`·`SetProbe`, 조건·횟수·메시지, watch 식 | 식의 진단, 조건·횟수·메시지, 식이 게임의 상태와 난수를 바꾸지 않음, 예산 초과와 fault의 표시 |
| DB6a | 프로세스 목록, VS Code 확장 | 묻기 직후 붙기를 되풀이해도 거절되지 않음, 말없는 연결, 붙은 게임의 종류, `--list` 출력, 확장 컴파일과 실제 VS Code에서 붙기(2026-12-26 확인: VS Code 1.151.1, Strata Tryout — breakpoint·조건·로그 메시지·step 셋·조사식·값 쓰기·pause·떼기) |
| DB6b | `allProcesses` | 세션 더하기 요청의 모양, 나중에 뜬 process, 다른 디버거가 붙은 process, 요청을 모르는 편집기 |
| DB6c | Strata 정지 화면 | 화면 스냅샷, 정지 중 편집 막힘(허락한 단추만 눌림, 키와 끌기 버림), hook을 부르지 않음, 첫 `Awake`의 정지에서 Stop, `continued` 알림, 들어갈 수 없는 자리의 정지 |

## 9. 범위 밖

- 모바일 기기와 다른 컴퓨터의 게임에 붙기(전송 방법과 인증을 따로 정해야 한다).
- AOT 코드의 정지(SL §12.5 — AOT 단계에서 함수를 VM 진입으로 바꾼다).
- 정지한 자리에서 코드 바꾸기(edit and continue), 뒤로 실행하기.
