# 9b. 예측의 구현 규칙(NW11)

[9장](09-Prediction.ko.md)을 코드와 UE 5.8.4에 맞춰 구현할 수 있게 정한다. 9장과 다른 곳은 이 장이 맞다. 까닭은 9.28절에 모았다. 되감기(9.10절), 캐릭터 이동(9.11절), 애니메이션(9.15절)은 각 단계의 몫이다.

| 단계 | 내용 | 절 |
| --- | --- | --- |
| NW11a | 고정 누적 배율과 멈춤, 엔진 단계, 진짜 클라이언트 tick, `Input`(머리만)·`Clock` frame, 시계 | 9.16–9.18 |
| NW11b1 | `NetInput` 타입, 입력 조각, 서버 queue | 9.19–9.20 |
| NW11b2 | `NetSteppable`, `NetStepSubsystem`, 예측 묶음과 그 구성 | 9.21 |
| NW11c1 | 예측 상태의 송신, 이력, 비교·재실행, 보정 기록 | 9.22–9.23 |
| NW11c2 | `Once`, 통지, 필드 밖의 상태 | 9.21·9.23 |
| NW11d | 화면 표현 | 9.24 |
| NW11e | 관찰 객체의 보간, 시각이 있는 필드 | 9.25 |
| NW11f | 나머지 진단, `NetRpcTime`, `NetTimer`·`NetStopwatch`, 봇의 입력 | 9.26 |

**모듈.** 계산만 하는 부분(시계, 여유, 입력 queue, 이력, 보간)은 `NetPrediction`에 둔다. `NetReplication`에만 기댄다. 시각은 모두 인자로 받고 스스로 읽지 않는다. `NetSteppable`, `NetStepContext`, `NetStepSubsystem`은 `Gameplay`에 둔다. `NetGame`이 `Gameplay`에 기대므로 거꾸로 두면 이동 component와 능력이 구현할 수 없다. 이 셋은 네트워크 모듈의 타입을 쓰지 않는다(ERD178). tick은 `uint64`, 보는 시각은 같은 헤더의 작은 struct, 입력 타입은 리플렉션의 타입이다. `NetGame`은 subsystem에 `NetStepDriver`(입력을 대고 이력을 적는 쪽)를 꽂는다. 없으면 단독 실행이다.

## 9.16 tick 번호와 스텝

- 서버가 스텝에서 쓰는 tick은 `tickBase + fixedStepIndex + 1`이다. `NetReceive` 때의 `World::Clock().FixedStepCount()`는 이미 이번 frame의 마지막 스텝이다(시계가 수신보다 먼저 진행한다). 그래서 "지금 tick"과 "마지막으로 **실행한** tick"을 나눠 두고, 입력이 늦었는지는 뒤의 것으로 정한다. 같은 frame에 온 그 frame의 입력은 늦지 않았다.
- 클라이언트의 tick도 같은 식이고 base를 `PlayerStart` 때 놓는다. 그 전에는 `SetFixedAccumulationHeld(true)`로 스텝이 돌지 않는다. 그동안 클라이언트 World의 Fixed hook과 물리도 돌지 않는다.
- **클라이언트의 tick은 늘기만 한다.** 뒤로 놓으면 이미 보낸 번호를 다른 입력으로 다시 쓰게 된다. 너무 앞섰으면 스텝을 멈춰 기다린다(9.18절).
- 클라이언트의 `maxSubsteps`는 서버와 같이 20(`DefaultMaxGlobalTimeDilation`) 아래로 두지 않는다. 2.5절의 4로는 100 ms 걸린 frame 하나가 두 tick을 버리고, 엔진 기본값 8로는 시간 배율 20인 서버를 따라가지 못한다.
- 엔진 단계는 44.2절의 `NetReconcile`·`NetInterpolate`·`NetStepEnd`에 둘을 더한다. **`StepSimulate`**는 고정 스텝마다 `ScriptFixedResume` 뒤, 사용자 Fixed hook 앞이다. **`StepView`**는 Physics 단계의 끝, `PhysicsResults` 뒤·`SkeletalPhysicsFinalize` 앞에 frame마다 한 번이다. 둘은 `NetStepSubsystem`이 등록한다. Subsystem은 Fixed hook을 가질 수 없어 단계로 둔다.
- **시간 배율.** 서버의 게임 시간 배율이 1이 아니면 tick이 그만큼 느리게 흐른다. `Clock`이 배율을 알리고, 클라이언트는 같은 배율을 자기 World에 두며 tick의 실제 길이를 `1 / (rate × 배율)`로 본다. 바뀌면 적어 둔 표본을 비운다. 클라이언트가 혼자 바꾼 배율은 덮는다.

## 9.17 `Input`과 `Clock` frame

```text
Input := worldEpoch(4) newestTick(32) count-1(4) entry*            (새 것부터. 번호가 이어진다)
entry := viewTime pieces
viewTime := 가장 새 것은 tick(32) fraction(8), 나머지는 뒤 것과의 차이(1/256 tick, 부호 있는 가변 길이 정수)
pieces := pieceCount(5) (slot(8) bitLength(10) body)*              (9.20절)

Clock := worldEpoch(4) hasTick(1) [serverTick(32)]                 (없으면 같은 패킷의 앞 State의 것)
         paused(1) hasScale(1) [timeScale(32)]
         hasMargin(1) [minMargin(부호 있는 12, 1/16 tick) minTick(32)]
         hasControl(1) [layoutVersion(8) hasLayout(1) [count(5) (slot(8) object)*] complete(1) usedInput(1)]
object := State의 객체 참조와 같은 형식. 번호는 늘 24 bit다              (Clock에는 State의 indexBits가 없다)
```

- **보내는 차례.** 조종하는 묶음이 있는 연결은 패스마다 첫 패킷에 `State`(묶음의 레코드만) → `Clock` → `State`(나머지) 순으로 쓴다. `State` frame 하나를 더 쓰는 머리가 10 byte쯤이다. 대신 `State` 뒤에 자리를 비워 두지 않아도 되고, 큰 레코드를 가리는 지금의 판정이 그대로다. 묶음의 레코드는 미룬 객체보다도 먼저이고 송신 간격을 따르지 않는다.
- 묶음이 없으면 `net.clock.interval_ms`(기본 50 ms)마다 보낸다. paused나 배율이 바뀌면 다음에 보낼 수 있는 패스에 바로 싣는다. 예산이 없어 내용을 못 쓰는 패스에는 가지 않는다. 늘 가장 새 값 하나만 싣는다.
- 월드 번호가 다르거나, 이미 적용한 것보다 낡은 `Clock`은 통째로 버린다.
- 간격은 창의 절반을 넘지 않는다. 보고 사이가 창보다 길면 클라이언트가 늘 낡은 값으로 보고 건너뛰지 못한다.
- 형식은 단계마다 쓰는 것만 싣는다. NW11a의 `Input`은 머리뿐이고 `Clock`은 tick을 늘 싣고 `hasControl`부터가 없다. 조각과 구성은 NW11b가, `complete`와 `usedInput`은 NW11c1이, 관찰 객체의 `viewTime`은 NW11e가 더한다. 한 묶음으로 나가므로 프로토콜 번호는 한 번만 올린다.
- **`inputAck`와 레코드 안의 `inputLayout`은 만들지 않는다**(7.9절의 형식에서 뺀다). tick T의 입력은 서버의 tick T에서 쓰이므로 `serverTick`이 곧 확인한 입력의 tick이다. 그 tick에 진짜 입력을 썼는지만 `usedInput`으로 알린다(진단). 구성은 상대가 받을 때까지 `Clock`에 되풀이해 싣는다. `State`의 형식은 그대로다.
- 구성은 묶음이 없어진 것(0개)도 알린다. 그것이 닿은 뒤로는 `hasControl`이 0이다. 잃었다고 판정되면 간격을 기다리지 않고 다시 싣는다.
- 입력이 없는 구성원도 자리 번호를 갖는다. 스텝은 함께 돌아야 한다.
- `layoutVersion`은 구성이 바뀔 때마다 1 오른다. 서버는 바로 새 구성으로 돌고 클라이언트가 늦게 따라온다.

**`Input`을 보내는 양.** 아직 한 번도 보내지 않은 것은 모두 싣고, 그 앞으로 도착을 확인하지 못한 것을 `net.input.redundancy`(기본 3)개까지 더 싣는다. 패킷 하나에 16개까지다. 최근 손실률이 2%를 넘으면 6개다. 도착은 패킷의 결말로 안다. 전송층은 항목이 있는 패킷의 결말만 알려 주므로 `Input`마다 항목 하나(`newestTick`, 수)를 적는다. `Clock`의 layout도 항목을 적는다. 서버는 `Input`을 RPC보다 먼저 읽도록 클라이언트가 그 순서로 쓴다.

**받지 않는 것.** 시작하기 전의 것과 이미 나간 플레이어의 것은 받은 것으로 하고 버린다. 0번 tick, 넘치는 길이, 조각의 자리 번호가 겹친 것은 위반이다. 모르는 자리 번호는 길이만큼 건너뛴다.

## 9.18 시계

**여유를 재는 법**(서버). `여유(T) = (T를 실행한 frame의 수신을 시작한 시각 − T의 첫 사본이 도착한 시각) / tick 길이`다. 실제로 쓴 때와 견주므로 서버가 밀리거나 몰아서 도는 것이 저절로 들어간다.

- 최근 64 tick마다 "첫 사본을 받았다"와 실행한 시각을 적어 둔다. 여유와 늦은 입력의 처리는 **첫 사본에만** 한다. 겹쳐 온 뒤의 사본은 아무 일도 하지 않는다.
- 기다리는 입력은 실행할 때 잰다. 이미 실행한 tick의 첫 사본이 오면 그 tick의 시각과 견줘 음수로 잰다. 64개보다 늦었으면 -64 tick이다.
- **너무 일러 queue에 넣지 못한 것도 잰다.** 바로 `T − 다음에 실행할 tick`을 여유로 적는다. 적지 않으면 클라이언트는 낡은 값만 보고 계속 앞선 채로 있고 입력은 모두 버려진다.
- 첫 패킷을 잃고 겹쳐 보낸 것이 먼저 오면 여유가 그만큼 작게 재진다. 뜻한 것이다. 겹쳐 보낸 것도 제때 오게 여유가 는다.
- `Clock`은 최근 `net.clock.window_ms`(기본 250 ms) 가운데 가장 작은 여유와 그 tick을 싣는다. 창이 겹치므로 `Clock` 하나를 잃어도 표본을 잃지 않는다.
- 도착 시각은 `OnFrame` 안에서 읽는 `NetConnection::LastReceiveNs()`다.

**조절**(클라이언트). 입력 T를 처음 보낸 시각을 적어 둔다(256개).

- `앞섬(T) = T − 보낸 시각 / tick 길이`. 보고를 받으면 `기준 = 여유(T) − 앞섬(T)`를 적는다. 기준은 회선과 서버의 몫이고 클라이언트가 시계를 어떻게 움직였는지와 무관하다. 그래서 왕복하는 동안 이미 고친 것을 따로 빼지 않아도 된다.
- `예상 여유 = 기준 + 지금의 앞섬`이다. 배율을 정할 때의 앞섬은 최근 창 동안 보낸 것 가운데 가장 작은 것에, 그 뒤로 시계를 움직인 만큼을 더한 값이다. 한 frame에 스텝이 여럿이면 먼저 돈 스텝의 입력이 늦게 나가는 것이 여기에 들어간다.
- 목표는 `net.clock.margin`(기본 1 tick) 하나다. 9.1절의 "흔들림 × 2"는 더하지 않는다. 최솟값에 이미 흔들림이 들어 있어 두 번 세게 된다.
- **늦은 것은 빨리, 이른 것은 천천히 고친다.** 가장 새 기준으로 구한 예상 여유가 목표보다 작으면 모자란 양에 비례해 최대 `net.clock.max_speedup`(기본 5%)까지 빠르게 한다. 최근 5초의 가장 작은 기준으로 구한 예상 여유가 목표보다 0.5 tick 넘게 크면 최대 `net.clock.max_slowdown`(기본 1%)까지 늦춘다. 드문 지연 하나가 지나갔다고 바로 여유를 줄이지 않는다.
- **건너뛰기.** `net.clock.jump_ticks`(기본 4) 넘게 모자란 것이 **겹치지 않는 창 둘에서 이어지면** 모자란 만큼 앞으로 간다. 지연 한 번에 건너뛰면 이미 늦은 입력은 살아나지 않고 되돌리는 데 10초가 든다. 이 판정의 앞섬은 가장 새 frame의 **마지막** 스텝의 것이다. 창의 최솟값을 쓰면 100 ms 걸린 frame 하나가 5 tick 늦은 것으로 보인다. 한 번에 8 tick까지다.
- **건너뛴 tick도 돈다.** 서버가 한 것과 같은 반복 입력(9.20절)으로 입력 기록을 채우고 예측 묶음만 그만큼 더 돌린다. 번호에 빈틈이 없으므로 `Input`도 이어지고 이력도 비우지 않는다(`net.clock.jumps`).
- **다시 놓기.** 같은 판정에서 모자란 것이 16 tick(queue의 깊이)을 넘으면 서버는 그동안의 입력을 하나도 쓰지 못했다. 클라이언트 혼자 멈췄다 풀렸을 때 생긴다. 8 tick씩 건너뛰면 10초 멈춘 것을 따라잡는 데 30초 넘게 걸리므로, 처음 값(아래)을 다시 구해 tick을 거기에 놓는다(`net.clock.restarts`). 번호는 늘기만 한다. 그사이의 tick은 돌지 않고 입력도 만들지 않으며, 이력과 모아 둔 눌림을 비우고 다음에 받은 권한 상태에서 예측을 다시 시작한다. 번호가 이어진다는 규칙의 하나뿐인 예외다.
- **기다리기.** 가장 새 기준으로 구한 예상 여유가 목표보다 8 tick 넘게 크면 스텝을 멈추고, 목표보다 2 tick 큰 데까지 내려오면 푼다(`net.clock.holds`).

**처음 값.** `PlayerStart`를 받았을 때 가장 새 `State`나 `Clock`의 `S`와 도착 시각으로 `S + 지난 시간 + 왕복 시간 + 목표 + min(왕복의 흔들림 × 2, 6 tick)`을 올림한 것이다. 9.1절은 왕복의 절반만 더했다. `S`가 오는 데 절반, 입력이 가는 데 절반이 들므로 왕복 전부를 더해야 첫 입력이 늦지 않는다. 아직 표본이 없으므로 흔들림은 여기에서만 쓴다.

**멈춤.** `Clock`의 paused가 서면 클라이언트는 World를 멈추고 풀리면 푼다. `GameClock`에 게임·디버그 멈춤과 나란한 셋째 멈춤 `SetNetPaused`를 둔다. 게임이 건 멈춤과 섞이지 않는다. 멈추거나 풀 때 적어 둔 기준과 보낸 시각, 모아 둔 눌림을 비운다.

## 9.19 입력 타입

```cpp
ROCKS_STRUCT(NetInput)
struct MoveInput {
    ROCKS_GENERATED_BODY()
    ROCKS_PROPERTY(NetRange = "-1..1", NetPrecision = 0.01) Vector2 move;
    ROCKS_PROPERTY() bool sprint;            // 누르고 있는 상태
    ROCKS_PROPERTY(NetEdge) bool jump;       // 눌린 순간
    ROCKS_PROPERTY(NetEdge) FirePress fire;  // 눌린 순간과 그때의 조준
};
```

- `NetInput`은 struct 지정자이고 base에서 상속된다. 담을 수 있는 것은 bool, 숫자, enum, `Guid`, `WeakObjectRef`와 이것들의 struct다(RMC3508). `NetEdge`는 입력 struct가 바로 갖는 멤버에만 단다. 객체 참조는 `NetObjectId`로 싣고 서버가 찾지 못하면 null이다. 형식은 RPC 인자와 같은 값 나무(`NetValueShape`)로 만든다. 타입 하나는 1,023 bit까지다.
- schema 표(`NetSchemaTable`)는 `NetInput` 타입(`NetInputSchema`)을 안정 타입 ID 순으로 따로 모은다. 접속 때 견주는 해시에 그 수와 해시를 더하고 판(`SchemaDigestVersion`)을 올린다. 입력 타입의 해시는 멤버의 배치, `NetEdge` 표시, 중립 값이다. `NetTolerance`와 `NetAtViewTime`은 그것을 쓰는 단계에서 더한다.
- **중립은 0이 아니라 기본 생성한 struct의 값이다.** 서버가 오지 않은 입력을 이것으로 채우므로 기본값이 다른 빌드는 붙지 않는다. 입력 struct는 멤버로 나뉘는 필드 하나처럼 다뤄 값의 주소가 struct의 주소다. 문자열과 컨테이너가 없어 상태를 byte로 복사해도 된다.
- **시뮬레이션은 줄인 값을 쓴다.** 클라이언트는 표본을 양자화했다가 되돌린 값으로 자기 예측을 돌린다. 원래 값을 쓰면 서버와 매 tick 달라진다.
- **한 번짜리 값(`NetEdge`)과 이어지는 값을 나눈다.** `NetEdge` 멤버는 중립(기본값)이 아니면 "눌렸다"다. 눌림에 딸린 조준이나 번호는 struct로 묶어 통째로 단다.
  - 서버가 빠진 입력을 앞의 것으로 채울 때 `NetEdge` 멤버는 중립으로 둔다. 점프가 두 번 나지 않는다.
  - 늦게 온 입력의 `NetEdge` 멤버는 버리지 않고 통째로 다음 스텝에 옮긴다. 그 스텝에 이미 눌린 것이 있으면 그다음 스텝이다. `net.input.max_repeat` tick보다 늦은 것은 버린다. 옮긴 값이 만들어진 때의 보는 시각은 `NetStepContext::edgeViewTime`이다. 늦은 발사도 그때의 조준과 시각으로 판정한다.
- **표본은 frame마다 한 번 뜬다.** `ProduceInput`을 그 frame의 첫 스텝 앞에서 부른다. 스텝이 없는 frame에서는 `NetSend` 앞에서 불러 눌림만 모아 두고 다음 스텝에 준다. 한 frame에 스텝이 여럿이면 첫 스텝만 눌림을 갖는다. 만드는 쪽은 "이번 frame에 눌렸나"만 답하면 된다. 그 frame의 스텝들은 `viewTime`이 같다.

## 9.20 서버의 입력 queue

- 연결마다 하나다. 조종하는 객체가 바뀌어도 이어진다. tick으로 찾는 16칸이고, 칸은 `(tick, viewTime, 조각들의 byte)`다. 도착 시각은 시계 쪽(`NetInputTiming`)이 쥔다. 조각은 구성원마다 나눠 읽지 않고 byte로 쥐었다가 쓸 때 읽는다. 클라이언트의 입력 기록도 같은 칸을 128개 쥔 것이다.
- 자리 번호는 서버가 연결마다 1씩 올리며 매긴다(8 bit, 쓰는 중인 것은 건너뛴다). 묶음의 구성원은 16개까지, 구성 변경은 tick마다 한 번이다. 구성원들의 입력이 가장 클 때의 합은 4,096 bit까지다(`NetMaxInputTickBits`). 그래야 한 tick의 입력이 늘 패킷 하나에 든다. 넘으면 추가가 실패한다.
- `Input` 하나에 다 들지 않으면 겹쳐 싣는 오래된 것부터 뺀다. **처음 보내는 것은 빼지 않는다.** 낡은 것부터 드는 만큼 싣고 나머지는 같은 송신의 다음 패킷에 잇는다. 한 frame에 스텝이 여럿이면 첫 스텝에 눌림이 있어, 그것을 빼면 점프와 발사가 사라진다. 16개를 넘을 때도 같다.
- 64 tick 넘게 늦은 것은 첫 사본인지 알 수 없다. 여유만 재고 버린다.
- tick T를 시작할 때 구성원마다: T의 조각이 있으면 그것, 없으면 가장 새로 받은 것(눌림은 중립으로)이다. 그것이 `net.input.max_repeat`(기본 6, 16까지) tick보다 오래됐으면 중립이다. 늦게 온 입력도 더 새것이면 여기에 쓴다. 입력이 줄곧 한 tick씩 늦는 동안에도 누르고 있는 값은 이어진다. 새로 든 구성원은 첫 조각이 올 때까지 중립이다. 클라이언트가 건너뛴 tick을 채울 때도 같은 함수를 쓴다.
- 조각의 길이가 그 타입의 크기와 맞지 않으면 그 조각만 버리고 위반으로 센다.
- 줄이지 않는 실수의 NaN과 무한은 읽을 때 위반이다.

## 9.21 `NetSteppable`과 예측 묶음

```cpp
class NetSteppable {
public:
    virtual NetInputType InputType() const noexcept { return {}; }        // NetInputType::Of<MoveInput>(): 리플렉션 타입 하나
    virtual void ProduceInput(void* input) noexcept {}                    // 조종하는 쪽에서만
    virtual void NetStep(const NetStepContext& context) noexcept = 0;
    virtual void CaptureState() noexcept {}                               // 실제 상태 → Predicted 필드
    virtual void RestoreState() noexcept {}                               // Predicted 필드 → 실제 상태
    virtual bool MovesRoot() const noexcept { return false; }
    virtual SceneComponent* ViewRoot() noexcept { return nullptr; }       // 9.24절
    virtual void OnPredictionCancelled(NetEventKey key) noexcept {}
};

struct NetStepContext {
    uint64 tick;                  // 단독 실행에서는 World의 스텝 번호 + 1
    float deltaSeconds;           // 언제나 1 / tick rate
    double stepTimeSeconds;       // tick × deltaSeconds. 일정은 남은 시간이 아니라 이것으로 센다
    NetStepFlags flags;           // 9.6절
    NetViewTime viewTime;         // 이 입력을 만든 쪽이 보던 시각
    NetViewTime edgeViewTime;     // NetEdge 값을 만든 때에 보던 시각
    template <typename T> const T& Input() const noexcept;
    bool Once(NetEventKey key) const noexcept;
    uint64 Random(uint32 salt) const noexcept;   // (tick, 객체, salt)로 정해지는 난수(9.14절)
};
```

- 등록은 `world.GetSubsystem<NetStepSubsystem>()->Register(*this)`다. Actor나 그 component가 시작할 때 부르고, 파괴되면 저절로 풀린다. 꺼진 동안에는 돌지 않는다. World마다 하나이고 **네트워크 세션이 없어도 있다.** `GameInstance`가 World 목록에 스스로 넣는다.
- `NetStepDriver`는 함수 하나(`RunStep`)다. 세션이 맡은 객체를 `ProduceInput`·`ResetInput`·`Step`으로 직접 돌리고, 나머지는 `StepRest`에 맡긴다. `StepRest`는 이쪽이 상태를 정하는 객체(`World::HasActorAuthority`)만 돌린다. 그래서 클라이언트에서 남의 캐릭터는 스텝을 돌지 않는다.
- 한 스텝에서 모두의 입력을 먼저 만들고 나서 `NetStep`을 차례로 부른다. 앞 객체의 스텝이 뒤 객체의 입력에 섞이면 재실행이 같은 입력을 쓸 수 없다.
- 위의 함수 가운데 `RestoreState`·`MovesRoot`는 NW11c1이, `Once`·`OnPredictionCancelled`는 c2가, `ViewRoot`는 d가 더한다.
- 스텝은 늘 `StepSimulate` 단계에서 subsystem이 부른다. 단독 실행도 같다. 엔진 런타임 44.8절의 "단독은 `OnFixedTick`이 부른다"를 이것으로 바꾼다. 모든 Fixed hook보다 앞이라 순서를 따로 걸지 않는다. 묶음 안은 자리 번호 차례다. 이 차례가 양쪽에서 같아야 한다.
- 묶음은 조종하는 Actor와 그 component에서 등록된 것 전부에, 서버가 `AddToPredictionGroup(actor)`로 더한 것을 합친 것이다. 더한 Actor는 같은 연결이 소유해야 하고, 조종자의 정밀도와 필수 송신을 함께 얻는다.
- **없는 구성원만 뺀다.** 클라이언트가 구성원 하나를 아직 못 찾았으면(에셋을 읽는 중인 무기) 나머지는 그대로 예측한다. 없는 것의 입력은 싣지 않으므로 서버에서 중립으로 돈다. 뺀 것은 견주지 않는다. 조종하는 Actor가 없을 때만 멈춘다. 예측을 멈추는 구성원에는 저장소의 받은 값을 객체에 쓴다. 값이 그대로면 레코드가 다시 오지 않기 때문이다.
- **크기.** 묶음의 `Predicted` 필드가 가장 클 때의 합이 패킷 하나에 들어야 한다(`NetMaxGroupStateBits`, 7,200 bit). 넘으면 등록이나 추가가 실패하고 까닭을 남긴다. 넘는 묶음은 메시지로 나뉘어 가서 영영 견주지 못한다.

**스텝 하나.**

1. 구성원마다 `NetStep`을 부른다.
2. `NetStepEnd`(이것도 `NetStepSubsystem`이 등록한다)에서 구성원마다 `CaptureState`를 부르고 `Predicted` 필드를 예측 정밀도로 맞춰 다시 쓴다. 맞추기가 값을 바꿨으면 `RestoreState`를 부른다. 다음 스텝은 양쪽에서 같은 값에서 시작한다. 단독 실행은 `CaptureState`만 한다. 부르지 않으면 UI와 저장이 낡은 필드를 본다.
3. 서버는 그 구성원을 바뀐 것으로 표시한다. 정말 바뀌었는지는 송신 때의 양자화가 가린다.

- 서버의 게임 코드가 스텝 밖에서 `Predicted` 필드를 고치면 다음 `CaptureState`가 덮는다. 실제 상태를 고쳐야 한다. 다르면 개발 빌드에서 한 번 경고한다.
- **필드 밖의 상태**(9.7절에서 미룬 것)는 `CaptureState`에서 자기 배열을 `Predicted` `Array<uint8>` 필드에 쓰고 `RestoreState`에서 읽는다. 서버의 것은 그 필드의 복제로 온다. 견주기는 `virtual bool IsSameState(Span<const uint8> ours, Span<const uint8> theirs)`를 바꿔 실수의 오차를 봐줄 수 있다(기본은 byte가 같음). `NetMaxCount`를 꼭 적는다(적지 않으면 64개다). byte 배열은 일부만 바뀌어도 통째로 가므로 자주 바뀌는 것은 필드로 둔다.
- **루트의 위치.** `MovesRoot`가 참인 구성원은 위치·회전·속도와, 서버가 순간이동시킨 횟수를 자기 `Predicted` 필드로 갖는다. 물리로 시뮬레이션하는 루트는 등록이 실패한다. 예측하는 동안:
  - 만들기 레코드 뒤로 조종 연결에는 `NetTransform`의 위치와 속도를 싣지 않는다. 필드의 지정자가 아니라 연결과 객체로 정한다. 조종이 끝나면 처음부터 다시 싣는다.
  - 클라이언트는 그 루트의 `MovedByServer`를 풀고, 받은 배치가 다시 잠그지 않게 한다. 다른 이동 component는 스스로 움직이지 않는다.

## 9.22 예측 상태의 송신

9.4절은 `Predicted` 필드를 매번 전부 싣게 했다. 대신 **확정되지 않은 것을 모두 싣는다.**

- 조종 연결에 가는 레코드에서 `Predicted` 필드는 `보낸 것(sent)`이 아니라 `상대가 확인한 것(acked)` 뒤에 바뀐 것을 모두 싣는다. 어느 레코드 하나만 받아도 그 시점의 상태가 완전하다. 가만히 있는 캐릭터는 아무것도 싣지 않는다.
- 보낼 객체는 지금 `sent` 기준으로 뽑힌다. 그래서 한 번 바뀌고 멈춘 구성원은 잃었다고 판정될 때까지 다시 뽑히지 않는다. 조종 묶음만은 패스가 시작할 때 `acked`로 다시 본다. 같은 패스의 다음 패킷에 되풀이해 싣지 않게 이번 패스에 썼는지를 따로 적는다.
- `Clock`의 `complete`는 "묶음의 모든 `Predicted` 필드가, 확인된 것이거나 이 패킷에 든 것이다"는 뜻이다. 레코드가 메시지로 갔거나 다른 패킷으로 갈렸으면 거짓이다.
- 클라이언트는 `complete`이고 구성의 번호가 자기 것과 같으면 그 tick을 "견줄 수 있는 권한 상태"로 적는다. 그 뒤에 `complete`가 아닌 레코드가 묶음에 적용되면 지운다.
- 예측하는 구성원의 `Predicted` 필드는 저장소까지만 가고 객체에 쓰지 않는다. 받은 레코드는 `Clock`보다 먼저 객체에 적용되므로, 막을지는 레코드를 읽기 전의 구성으로 정한다. 객체를 만들 때의 처음 값은 쓴다. 나머지 필드는 평소대로 쓴다.

## 9.23 이력과 재실행

**셋을 나눠 둔다.** 모두 128칸이고 tick으로 찾는다(`net.predict.history_ticks`).

| 기록 | 내용 | 비우는 때 |
| --- | --- | --- |
| 입력 | 자리 번호마다의 조각과 `viewTime` | World가 바뀔 때만 |
| `Once` | key의 집합 | World가 바뀔 때만 |
| 상태 | 구성원마다의 `Predicted` 필드를 양자화한 것 | 구성이 바뀐 구성원의 것, 권한 값을 놓았을 때 |

상태 기록은 깊은 복사다. 문자열과 컨테이너는 저장소에서 handle로만 있다.

`NetReconcile`에서, 적어 둔 권한 상태의 tick이 S일 때:

| 경우 | 하는 일 |
| --- | --- |
| S를 이미 견줬다 | 없음 |
| 상태 기록에 S가 있고 같다 | S 앞을 버린다 |
| 상태 기록에 S가 있고 다르거나, 상태 기록이 S를 갖고 있지 않다 | 권한 값을 놓고 S+1부터 지금까지 입력 기록으로 다시 돌린다 |
| 다시 돌릴 것이 `net.predict.max_resim_ticks`(기본 60)보다 많거나 그 입력이 없다 | 권한 값을 놓고 상태 기록을 비운다(`net.predict.snaps`). 그 뒤로는 상태 기록의 첫 tick보다 낡은 S를 견주지 않는다 |
| S가 아직 돌지 않은 tick이다 | 권한 값을 놓는다. 앞선 것은 시계가 고친다 |

- **견주기**는 양자화한 상태로 한다. 참조는 번호가 아니라 대상으로 견준다. `NetTolerance`는 수와 벡터 필드에 달고 단위는 그 값의 단위다. 안이면 같다고 보고 자기 값으로 이어 간다.
- **재실행의 예산.** 재실행이 `net.predict.budget_ms`(기본 4 ms)를 넘기면 다음 비교를 `min(4, 올림(넘긴 시간 / 예산))`번 건너뛴다. 시간으로 쉬면 다음 frame에는 이미 쉬는 시간이 끝나 있다. 건너뛴 뒤에는 가장 새 권한 상태와 견준다.
- **통지.** 놓기와 재실행 동안 필드의 통지를 막고, 끝난 뒤 처음과 값이 다른 필드만 한 번 알린다(`NetApplyKind::Reconcile`). 재실행 중에 루트를 옮기며 생기는 overlap과 hit의 통지는 `Once`와 같은 규칙으로 거른다. 물리 body는 끝난 뒤 한 번 옮긴다.
- `NetStep` 안에서는 RPC를 부를 수 없다. 개발 빌드에서 오류로 알리고 버린다.
- 다른 점이 나면 보정 기록에 남긴다(9.26절).

**`Once(key)`.** key는 `(종류 32 bit, 값 64 bit)`다. 한 tick 안에서 같은 key는 하나로 친다.

- 첫 실행에서는 참이고 기록한다. 서버와 단독 실행에서는 늘 첫 실행이다.
- 재실행은 옛 key를 **앞뒤 1 tick 안**에서 가장 오래된 것부터 짝짓는다. 짝이 있으면 거짓이다. 사건이 한 tick 밀렸다고 소리를 끊고 다시 내지 않는다.
- 짝이 없으면 참이다. 부르는 쪽은 그 자리에서 소리를 내지 않고 `context.Defer(함수)`에 맡긴다. 첫 실행에서는 바로, 재실행에서는 모두 끝난 뒤에 돈다. Sparks 14.6절의 규칙과 같다.
- 짝을 찾지 못한 옛 key는 `OnPredictionCancelled`로 알린다. S+1의 것은 빼고 확인된 것으로 친다. 서버에서 한 tick 먼저 일어나 이미 권한 상태에 들어 있을 수 있다.
- 두 쪽의 상태가 같은데 효과만 다른 것은 찾지 못한다. 효과는 `Predicted` 상태와 입력에서만 나와야 한다.

## 9.24 화면 표현

지금 엔진에는 시뮬레이션의 위치와 그리는 위치가 나뉘어 있지 않다. 그리는 쪽을 따로 만들지 않고, **루트 아래의 component 하나를 옮긴다.**

- `ViewRoot()`가 그 component다. 메시와 카메라 팔을 그 아래에 붙인다. 카메라를 루트에 붙이면 144 Hz 화면에서 60 Hz로 끊겨 움직인다. 없으면 매끄럽게 하지 않는다.
- `StepView`에서 frame마다 한 번: 앞 tick과 지금 tick의 루트 위치를 `StepPlan::interpolationAlpha`로 섞고, 보정의 나머지(offset)를 더한 월드 위치가 되게 그 component의 상대 위치를 놓는다. 처음의 상대 위치는 적어 두었다가 곱한다. 게임이 상대 위치를 바꾸면(웅크림) `SetViewBase`로 알린다. 앞 tick이 없으면 지금 tick을 쓴다.
- 단독 실행에서도 돈다. 고정 스텝으로 움직이는 것은 네트워크가 없어도 사이를 메워야 한다. 전용 서버는 하지 않는다.
- `NetStep`은 `ViewRoot` 아래의 것을 읽지 않는다. 서버에는 이 위치가 없다. 발사의 시작점도 시뮬레이션의 위치로 구한다.
- **보정**: 지난 frame에 그린 위치와, 새 이력으로 **지난 frame의 alpha**를 써서 다시 구한 위치의 차이를 offset으로 둔다. 이번 frame의 alpha를 쓰면 보정이 없어도 차이가 난다. 위치와 회전을 함께 한다. 남아 있던 offset이 그 차이에 들어 있으므로 잇따른 보정이 따로 쌓이지 않는다.
- offset은 `0.5^(지난 시간 / net.predict.smooth_half_life)`(기본 50 ms)로 줄인다. `net.predict.teleport_distance`(기본 300 cm)와 `속도 × 0.25초` 가운데 큰 것보다 멀거나 순간이동 횟수가 바뀌었으면 바로 놓는다.

## 9.25 관찰 객체

**위치의 표본.** 이미 놓인 객체의 새 배치와 속도를 받으면 `Place`가 옮기지 않고 `(서버 tick, 배치, 속도)`를 줄에 넣는다. 처음 놓는 것과, 부모를 기다리는 것은 지금 그대로다. 줄은 객체마다 32개다. 넘으면 가장 낡은 것을 바로 적용한다.

- 파괴는 기다리지 않는다. 새 객체는 첫 자리에서 보간 지연만큼 멈춰 있다가 움직인다.
- **시각이 있는 필드.** `NetAtViewTime`(9.9절의 `NetApplyAtViewTime`)을 단 필드는 레코드를 읽을 때 `(서버 tick, 값)`으로 줄을 서고, 보는 tick이 닿으면 객체에 쓰고 `OnReplicated`를 부른다. 만들기 레코드의 값과 예측하는 구성원의 필드는 줄을 서지 않는다.
- **역할이 바뀌면** 그 객체의 줄을 차례대로 모두 적용하고 비운다. 남겨 두면 옛 값이 나중에 새 값을 덮는다. 조종이 끝나 관찰로 바뀌면 그리던 위치와의 차이를 9.24절의 offset으로 줄인다.

**보는 tick.**

- 서버 tick의 추정: `State`마다 `S − 도착 시각 / tick 길이`를 구해 최근 64개를 둔다. 가장 큰 값이 가장 빨리 온 것이다. 지연은 `보내는 간격 + 그 최댓값에서 떨어진 정도의 95번째 백분위`이고 `net.interp.min_delay`(기본 보내는 간격의 두 배)와 `net.interp.max_delay`(기본 200 ms) 안이다. 클라이언트는 frame마다 소켓을 읽으므로 도착 시각이 frame 간격만큼 흔들린다. 그것도 이 식에 들어간다.
- 서버가 tick을 버리면 이 값이 한꺼번에 내려간다. 최근 8개가 모두 나머지의 최댓값보다 `max_delay` 넘게 작으면 옛 표본을 버린다.
- 보는 tick은 뒤로 가지 않는다. 목표와의 차이를 ±5% 안에서 따라가고, `max_delay`보다 뒤처지면 바로 놓고, 그보다 앞섰으면 멈추고 기다린다. 한 번 끊긴 뒤 늘어난 지연은 표본 64개가 지나면 목표가 줄어 다시 따라간다.
- 서버가 멈춘 동안은 멈춘다.
- `NetStepSubsystem::ShownTick(object)`이 그 객체를 보는 시각을 돌려준다: 예측하는 것은 그리는 tick, 관찰하는 것은 보는 tick, 단독 실행은 자기 tick이다. 애니메이션(9.15절)과 `NetTimer`가 쓴다.

**두 표본 사이.** 위치는 선형, 회전은 구면으로 섞는다. 순간이동 횟수나 부모, 붙는 방식이 다르면 섞지 않고 뒤 표본의 tick에서 바로 놓는다.

- **오래 서 있다가 움직인 것.** 바뀌지 않은 객체는 레코드가 오지 않는다. tick 100의 A와 tick 500의 B를 그대로 이으면 서 있는 동안 미끄러진다. A의 선속도와 각속도가 모두 0이면 잇는 길이를 `min(두 표본의 간격, max(보내는 간격, 바로 앞에 이은 길이))`로 하고 그 앞은 A에 머문다. 250 ms까지다. 속도가 있으면 늘 전체를 잇는다. 그래야 패킷 하나를 잃어도 섰다가 튀지 않는다.
- 잇기는 `max(계산한 시작, 지금 보는 tick)`에서, **지금 그린 위치**로부터 시작한다. 이어 가다가 표본이 온 것도, 늦게 온 것도 뒤로 가거나 튀지 않는다.
- **표본이 모자람.** 마지막 표본의 속도로 `net.interp.max_extrapolate`(기본 100 ms)까지 이어 가고 멈춘다. 떨어지는 것의 가속도는 쓰지 않는다.
- 물리 body는 kinematic으로 두고 frame마다 옮긴다(6.32절의 순간이동 판정은 그대로 쓴다).
- 표본이 남아 있거나 이어 가는 객체만 frame마다 돈다.

## 9.26 진단과 나머지

- 통계: `net.clock.margin`·`.scale`·`.jumps`·`.holds`, `net.input.missed`·`.late`·`.late_edges`·`.too_early`·`.gaps`(더 새 입력이 있는데 빠진 tick), `net.predict.matched`·`.corrections`·`.resim_ticks`·`.snaps`·`.skipped`·`.incomplete`·`.cancelled`, `net.interp.delay`·`.extrapolated`·`.starved`.
- **보정 기록**(10.12절)은 NW11c1에서 함께 만든다. 최근 64개이고 (tick, 객체, 필드, 두 값, 다시 돌린 tick 수, 서버가 진짜 입력을 썼는지)다. 어긋난 필드를 보지 못하면 예측 코드를 고칠 수 없다.
- overlay 2단계에 여유와 배율, 보정 횟수, 보간 지연을 더한다. `net.debug.draw_prediction`은 서버 위치, 예측 위치, 그린 위치를 그린다.
- `NetRpcTime`(8b장): 클라이언트 → 서버 RPC frame에 보낸 쪽의 tick과 진행률을 한 번 싣는다. `RpcContext`의 `time`으로 읽는다.
- `NetTimer`·`NetStopwatch`(6b장): 끝나는 tick과 시작한 tick을 복제하고 `ShownTick`으로 남은 시간을 구한다.
- 봇은 `NetInput` 타입의 범위 안에서 만든 값을 보낸다. 부하 장면에 입력 송신을 더한다(7.34절).

## 9.27 시험과 완료 조건

NW11에는 아직 예측하는 캐릭터가 없다(NW12). 시험용 `NetSteppable`(상자를 미는 것, 배열 상태를 갖는 것, 점프를 세는 것)로 확인한다. 모두 수동 시계와 메모리 소켓을 쓴다.

| 무엇 | 확인 |
| --- | --- |
| 시계 | 지연 0·50·150 ms, 흔들림, 손실, 지연이 갑자기 늘거나 줄 때 정한 시간 안에 목표에 닿고 흔들리지 않음. 시계가 200 ppm 다름. 서버가 밀리거나 tick을 버림. 300 ms 멈췄다 몰려옴. 100 ms 걸린 frame 하나와 지연 한 번에는 건너뛰지 않음. 멈춤과 풀림, 시간 배율. tick이 줄지 않음 |
| 입력 | frame마다 스텝 0·1·3개에서 눌림이 꼭 한 번, 반복에서 눌림이 없음, 늦은 눌림이 딸린 값과 함께 한 번, 겹쳐 온 사본은 아무 일도 없음, 구성이 바뀌는 동안 다른 구성원의 입력이 이어짐, 번호가 한 바퀴 돎, 깨진 frame(퍼징) |
| 예측 | 손실 0·2·10%에서 입력만으로 움직이면, 입력이 제때 간 tick에는 보정 0. 서버가 밀면 보정 한 번 뒤 같아짐. `complete`가 아닌 상태와 견주지 않음. 구성이 바뀐 뒤 한 번에 회복. 없는 구성원이 있어도 이동이 이어짐. 너무 큰 묶음의 거절. 표의 경우마다 하나 |
| `Once` | 같은 tick, 1 tick 밀림, 2 tick 밀림, 사라짐, 새로 생김, 같은 key 둘, 서버가 한 tick 먼저, 구성이 바뀐 직후 |
| 화면 | 60 Hz tick과 144·30 Hz 화면에서 한 frame의 이동량이 고름, 보정 직후 그린 위치가 그대로, 순간이동, 단독 실행 |
| 보간 | 서 있다 움직임, 드문 송신, 움직이는 중의 손실, 이어 가다가 표본이 옴, 순간이동, 부모가 바뀜, 한 frame에 온 여러 표본, 역할이 바뀜, 서버가 tick을 버림, 끊겼다 이어진 뒤 지연이 줄어듦 |
| 단독 실행 | `Predicted` 필드와 그 통지가 갱신됨 |
| 형식 | `Input`·`Clock` 왕복과 퍼징, 프로토콜 번호와 해시 |

- 합격선: 손실이 없고 같은 플랫폼이면 시험용 이동의 보정이 0이다. 연결 100에서 송신 단계의 시간이 5% 넘게 늘지 않는다.
- 프로토콜 번호는 한 묶음에서 한 번만 올린다.

## 9.28 결정과 까닭

| 번호 | 결정 | 까닭 |
| --- | --- | --- |
| NWD213 | 여유는 서버가 실제로 쓴 때와 견주고, 클라이언트는 보낸 시각으로 회선의 몫을 떼어 낸다 | 이미 한 조절을 따로 빼지 않아도 되고 서버의 밀림이 저절로 들어간다 |
| NWD214 | 목표에 흔들림을 더하지 않는다. 늦으면 5%, 이르면 1%로 고친다(NWD27을 바꿈) | 최솟값에 흔들림이 이미 있다. ±2%로는 8 tick을 따라잡는 데 7초가 걸린다. UE는 10–25%다 |
| NWD215 | 클라이언트의 tick은 늘기만 하고, 건너뛴 tick도 반복 입력으로 돌린다 | 같은 번호에 입력이 둘이면 서버가 어느 것을 썼는지 알 수 없다. 빈틈이 있으면 재실행과 입력의 번호가 모두 깨진다 |
| NWD216 | 예측 상태는 전부가 아니라 확정되지 않은 것을 모두 싣는다(NWD28을 바꿈) | 레코드 하나로 완전한 것은 같고, 가만히 있을 때 0이다 |
| NWD217 | `inputAck`와 레코드의 `inputLayout`을 없애고 `Clock`에 둔다. 묶음의 `State`와 나머지의 `State`를 나눠 쓴다 | 입력의 tick과 서버의 tick이 같은 축이다. 패킷의 끝에 자리를 비워 두면 큰 레코드의 판정이 틀어진다 |
| NWD218 | 눌린 순간을 지정자로 나누고, 늦은 것은 딸린 값과 함께 옮긴다 | 채운 입력에서 점프가 두 번 나거나 늦은 점프가 사라진다. 눌림만 옮기면 발사의 방향이 바뀐다 |
| NWD219 | 필드 밖의 상태는 `Predicted` byte 배열과 hook으로 다룬다. 묶음의 크기는 패킷 하나까지다 | 서버의 상태를 받는 길을 새로 만들지 않는다. 나뉘어 간 상태는 한 tick의 것이 아니다 |
| NWD220 | 그리는 위치는 루트 아래 component 하나로 나눈다 | 충돌과 그리기가 transform 하나를 함께 쓴다. 카메라도 같은 것을 따른다 |
| NWD221 | 서 있던 객체만 다음 표본의 바로 앞까지 머문다 | 그대로 이으면 서 있는 동안 미끄러지고, 움직이던 것까지 머물면 손실마다 튄다 |
| NWD222 | `Once`는 앞뒤 1 tick을 같은 것으로 본다 | 보정으로 한 tick 밀린 소리가 끊겼다 다시 난다. UE의 물리 입력도 ±1 frame이다 |
| NWD223 | 입력·`Once`·상태의 기록을 나눈다 | 함께 비우면 무기를 바꿀 때마다 예측이 돌아오지 못하거나 최근의 소리가 다시 난다 |
| NWD224 | 예측의 접점은 `Gameplay`에 두고 단독 실행도 같은 단계에서 돈다 | 이동 component와 능력이 네트워크 모듈에 기대지 않는다. 경로가 둘이면 하나는 시험되지 않는다 |
| NWD225 | 건너뛰기는 창 둘에서 이어질 때만 한다 | 지연 한 번에 건너뛰면 얻는 것 없이 여유만 늘고 되돌리는 데 10초가 든다 |
