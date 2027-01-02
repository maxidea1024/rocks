# 9. 예측

[표지](README.ko.md)

조종하는 객체를 클라이언트가 먼저 움직이고 서버 결과로 맞추는 구조, 남의 객체를 매끄럽게 보여 주는 구조, 서버가 과거 시점으로 판정하는 구조를 정한다. 모두 tick 번호 하나를 시간축으로 쓴다. 구현 규칙과, 이 장에서 달라진 것은 [9b장](09b-PredictionDesign.ko.md)이 정한다.

## 9.1 tick 시계

클라이언트는 서버보다 **앞선** tick을 시뮬레이션한다. tick T의 입력이 서버가 T를 실행하기 전에 도착해야 하기 때문이다.

- 서버는 그 연결의 입력이 도착할 때마다 **여유**를 잰다: `여유 = 입력 tick − 그 입력을 받은 시점의 서버 tick`(수신 lane이 찍은 도착 시각으로 tick 안의 소수 부분까지). 음수면 늦은 것이다. tick마다 처음 도착한 사본으로만 잰다(겹쳐 보낸 뒤 사본은 세지 않는다).
- `Clock` frame(서버 → 클라이언트, 매 송신): 서버 tick, paused 표시, 마지막으로 받은 입력 tick, 최근 `net.clock.window`(기본 250 ms) 여유의 최솟값과 평균(1/16 tick 단위), 서버 tick 처리 지연(서버가 밀리고 있으면 알린다).
- 클라이언트의 목표 여유: `net.clock.margin_base`(기본 1.0 tick) + 여유의 흔들림(최근 표본 편차) × 2. 상한 `net.clock.margin_max`(기본 6 tick).
- **조절**: `오차 = 목표 − 보고된 최소 여유`. 클라이언트는 고정 스텝의 누적 배율(2.5절)을 `1 + clamp(오차 × gain, ±net.clock.max_adjust)`로 둔다. `max_adjust` 기본 0.02(2%), `gain`은 오차 1 tick을 약 1 s에 걸쳐 없애는 값이다. 시뮬레이션 dt는 바뀌지 않고 tick이 도는 빠르기만 바뀐다.
- 보고는 늦게 온다(왕복 시간 + 창 길이). 클라이언트는 보고가 가리키는 "마지막으로 받은 입력 tick" 뒤에 자기가 이미 적용한 조절량을 오차에서 뺀다. 같은 오차를 두 번 고치지 않기 위한 것이다(지연이 있는 제어 loop의 흔들림을 막는다).
- **멈춤**: `Clock`의 paused 표시가 서면 클라이언트는 누적을 멈춘다(tick이 돌지 않고 입력을 보내지 않는다). 풀리면 이어 간다. 멈춘 동안의 보고는 조절에 쓰지 않는다.
- **재설정**: 오차의 크기가 `net.clock.reset_ticks`(기본 8)를 넘으면 조절로 따라잡지 않고 클라이언트 tick을 바로 놓는다(`net.clock.resets`). 예측 이력을 버리고 권한 상태에서 다시 시작한다. 긴 hitch, 경로 전환 뒤에 일어난다.
- 처음 값: `PlayerStart`를 받을 때 놓는다. 그때 가장 최근 `Clock`의 서버 tick + (RTT / 2 + 목표 여유)를 tick으로 바꾼 값이다. `JoinAccepted`의 서버 tick은 월드를 로드하는 동안 낡으므로 쓰지 않는다. 그 전에는 클라이언트 tick이 돌지 않는다.
- 클라이언트가 한 frame에 돌릴 수 있는 스텝 수 상한(2.5절)을 넘는 누적은 버려진다. 버려지면 여유가 줄고, 조절이 다시 맞춘다.

**보간 시각**(관찰 객체용, 9.9절): `보간 tick = 추정 서버 tick − 보간 지연`.

- 추정 서버 tick: `State` frame의 서버 tick과 도착 시각으로 평활한 값.
- 보간 지연: `max(net.interp.min_delay_ms(기본 송신 간격 × 2), 송신 간격 + 도착 간격 흔들림 p95)`. 상한 `net.interp.max_delay_ms`(기본 200 ms). 바뀔 때는 보간 시각의 흐름을 ±2% 안에서 늘리거나 줄여 따라간다(튀지 않게).

통계(`net.clock.*`): 여유(최소·평균·히스토그램), 누적 배율, 재설정 수, 보간 지연, 추정 오차. overlay의 기본 항목이다(10.7절).

## 9.2 입력 stream

```cpp
ROCKS_STRUCT(NetInput)
struct CharacterMoveInput {
    ROCKS_PROPERTY(NetRange = "-1..1", NetPrecision = 0.01) Vector2 move;
    ROCKS_PROPERTY(NetQuantize = Angle16) float viewYaw;
    ROCKS_PROPERTY(NetQuantize = Angle16) float viewPitch;
    ROCKS_PROPERTY() uint8 buttons;      // jump, crouch, …
};
```

- **입력 조각.** 예측 묶음(9.4절)의 구성원은 저마다 입력 타입을 0개 또는 1개 선언한다(`NetInput` struct — `NetSteppable::InputType()`). 메타 컴파일러와 Sparks 컴파일러가 복제 필드와 같은 직렬화기를 만든다. 한 tick의 입력은 **구성원 조각의 목록**이다: 조각마다 `입력 자리 번호(8 bit) ‖ bit 길이(10 bit) ‖ 본문`. `context.Input<T>()`는 부른 구성원의 조각을 돌려준다.
- **입력 자리 번호**는 서버가 구성원을 묶음에 넣을 때 매긴다(연결마다 1씩 오르는 8 bit 번호). 묶음의 구성원은 16개까지이고 구성 변경은 tick당 한 번이라, 번호가 한 바퀴 돌아 다시 쓰일 때 옛 번호의 입력이 아직 오가는 일이 없다.
- **입력 구성의 복제.** 자리 번호와 구성원의 짝은 조종 객체 레코드의 한 항목으로 복제된다(7.9절의 `inputLayout`). 구성원별 레코드로 나뉘어 오지 않으므로 클라이언트가 반쪽 구성을 보지 않는다. `AddToPredictionGroup`은 묶음의 입력이 가장 클 때의 합이 `NetMaxInputTickBits`(4,096 bit)를 넘으면 그 구성원을 들이지 않는다(한 tick의 입력이 늘 패킷 하나에 든다. 겹쳐 보내는 몫은 들어가는 만큼이다, 9.19절).
- 클라이언트는 `NetStepBegin`에서 그 tick의 입력 표본을 뜬다: 자기가 아는 구성에서 조각이 있는 구성원마다 `ProduceInput(T& out)`을 부른다(입력 시스템의 지금 값을 읽는다). 같은 표본을 자기 예측에 쓰고 입력 이력에 넣는다.
- **구성이 바뀔 때**(무기 교체 등). 서버는 아는 자리 번호의 조각만 쓰고 모르는 번호(이미 뺀 구성원)의 조각은 길이만큼 건너뛴다(`net.input.unknown_slot`). 묶음에 있는데 조각이 오지 않은 구성원(클라이언트가 아직 새 구성을 모른다)은 그 tick에 중립 입력으로 돈다(`net.input.neutral_new`). **다른 구성원의 입력은 그대로 쓰인다** — 무기를 바꾸는 동안 이동 입력이 버려지지 않는다. 9.3절의 반복 규칙도 구성원 단위다. 클라이언트의 재실행은 이력에 그 구성원의 조각이 없는 tick을 서버와 같게 중립 입력으로 돌린다(9.5절).
- Sparks 클래스도 같은 길이다: `NetInput` struct의 선언과 `ProduceInput`의 표기는 Sparks 14.6절이 정하고(Q11), 실행부는 그 struct의 schema 번호를 `InputType()`으로 돌려준다.
- `Input` frame: 최신 tick과 그 앞의 입력들. 조각마다 앞 tick의 같은 자리 번호 조각과의 차이로 쓴다(대개 같으므로 1 bit. 앞 tick에 그 조각이 없으면 절대값). 가장 오래된 입력은 절대값이다. **겹쳐 보내기**: 서버가 받았다고 알린 tick(`Clock`의 마지막 입력 tick) 뒤의 것을 최대 `net.input.redundancy`(기본 3개)까지 싣는다. 최근 손실률이 2%를 넘으면 6개까지 늘린다.
- 입력마다 `viewTime`(그 tick에 클라이언트가 보던 보간 시각 — 9.10절)을 함께 싣는다(앞 입력과의 차이로).
- 입력은 신뢰 전달이 아니다. 겹쳐 보내기로 메우고, 그래도 빠지면 9.3절의 규칙이다.
- **tick에 정확히 맞아야 하는 행동(발사, 능력 사용)은 입력에 싣는다.** RPC는 tick 정렬을 보장하지 않는다(8.4절).

## 9.3 서버 입력 queue

- 서버는 조종 객체마다 tick으로 색인하는 입력 queue를 둔다. 깊이 `net.input.queue_max`(기본 16 tick).
- `NetStepBegin`에서 그 tick의 입력을 꺼낸다:
  - 있으면 그대로 쓴다.
  - **없으면** 마지막 입력을 다시 쓴다(`InputRepeated` flag). `net.input.max_repeat`(기본 6 tick)를 넘겨 이어지면 빈 입력(중립)을 쓴다. `net.input.missed`.
- 이미 지난 tick의 입력이 오면 버린다(`net.input.late`). 여유가 음수로 보고되므로 클라이언트 시계가 앞으로 당겨진다.
- queue 깊이보다 먼 미래의 입력은 버린다(`net.input.too_early`).
- tick 하나에 입력 하나만 쓴다. 클라이언트가 tick을 빨리 돌려도 서버 시뮬레이션은 빨라지지 않는다(속도 조작에 대한 구조적 방어).
- 통계: queue 깊이 히스토그램, missed·late·tooEarly, 반복 길이. 연결별로 본다.

## 9.4 예측 상태

- 예측 대상은 `NetStep` hook을 구현한 객체다. 조종 객체(`NetRole::Controlling`)와 그 **예측 묶음**(같은 연결이 소유하고 함께 시뮬레이션하는 객체 — 든 무기, 능력 컴포넌트. `AddToPredictionGroup`)이 클라이언트에서 예측된다.

```cpp
struct NetStepContext {
    NetTick tick;
    float deltaSeconds;              // 항상 1 / tick rate
    NetStepFlags flags;              // 9.6절
    NetViewTime viewTime;            // 이 입력을 만든 쪽이 보던 보간 시각
    template <typename T> const T& Input() const noexcept;
    bool Once(NetEventKey key) noexcept;   // 9.5절
};

class NetSteppable {                 // 예측 대상이 구현한다
public:
    virtual void NetStep(const NetStepContext& context) = 0;
};
```

- `NetStep`은 고정 스텝의 사용자 Fixed hook 자리에서 불린다(2.6절). 서버·클라이언트·단독 실행이 같은 함수를 쓴다.
- `Predicted` 필드(6.2절)가 예측 상태다. `NetStep`의 결과는 `Predicted` 필드와 입력, tick, 정적 월드에만 달려 있어야 한다(9.14절).
- 서버는 조종 연결에 그 객체와 예측 묶음의 레코드를 매 송신마다 싣고(필수 객체, 7.7절) **`Predicted` 필드를 바뀌었는지와 무관하게 전부** 싣는다. 클라이언트는 받은 레코드마다 서버 tick S의 예측 상태 전체를 얻으므로 앞 패킷이 빠져도 바로 비교할 수 있다(바뀐 필드만 실으면 패킷 하나가 빠진 뒤 서버가 손실을 알고 다시 보낼 때까지 비교가 멈춘다). frame의 `inputAck`는 서버가 그 tick에 쓴 입력의 tick이다.
- `NetStepEnd`에서 양쪽 모두 `Predicted` 필드를 예측 정밀도(6.3절)로 맞춘 값으로 다시 쓴다. 다음 tick이 양쪽에서 같은 값에서 출발한다. 이 쓰기는 필드에 직접 쓰고 변경 통지를 내지 않는다(같은 값의 표현만 바뀐다).

## 9.5 보정과 재실행

클라이언트 `NetReconcile` 단계(2.6절), frame당 한 번, 가장 최근에 받은 권한 상태 하나만 본다.

1. 권한 상태의 tick S가 이미 비교한 tick 이하면 건너뛴다(`net.predict.skipped`).
2. **비교**: 저장소의 권한 값과 예측 상태 이력의 tick S 값을 `Predicted` 필드마다 양자화 상태로 비교한다. 필드의 `NetTolerance`(양자화 단위 수, 기본 0) 안이면 같다고 본다.
3. 모두 같으면 이력에서 S 앞을 버리고 끝낸다(`net.predict.matched`).
4. **다르면**(`net.predict.corrections`):
   - 다른 필드와 차이를 보정 기록에 남긴다(10.12절).
   - 되돌리기: 조종 객체는 권한 값으로, 예측 묶음의 다른 객체는 tick S의 권한 값이 있으면 그것으로, 없으면 자기 이력의 tick S 값으로 놓는다.
   - **재실행**: S+1부터 지금 tick까지 이력의 입력으로 `NetStep`을 다시 부른다(`Resimulating` flag). 이력에 조각이 없는 구성원은 그 tick을 중립 입력으로 돈다(서버가 그 tick에 한 것과 같다 — 9.2절). 이력을 새 결과로 덮는다.
   - 화면 offset을 잡는다(9.8절).
5. 재실행할 tick 수가 `net.predict.max_resim_ticks`(기본 60)를 넘으면 재실행 없이 권한 값으로 놓고 이력을 비운다(`net.predict.snaps`).

- 재실행은 예측 묶음만 돈다. 다른 객체와 물리 월드는 지금 상태 그대로다(되감지 않는다).
- **보정의 통지.** 되돌리기와 재실행 중의 `Predicted` 필드 쓰기는 변경 통지를 바로 내지 않는다(중간 값이 구독자에게 보이지 않게). 재실행이 끝나면 묶음의 `Predicted` 필드마다 되돌리기 직전 값과 지금 값의 양자화 상태를 비교하고, 다른 필드에만 필드 통지(7.11절의 반영 hook → 변경 통지 → `OnReplicated`)를 한 번 낸다. 적용 종류는 `Reconcile`이다. 자리는 `NetReconcile` 단계의 끝이고, 재실행에서 처음 난 `Once` 효과도 이때 내보낸다. 3번(모두 같음)과 5번의 재실행 없는 놓기에서도 같은 비교로 통지한다. 보통의 앞으로 가는 `NetStep` 실행에서는 쓰기마다 평소대로 통지한다.
- **일회성 효과**: 예측 코드가 내는 소리·이펙트·게임 이벤트는 `context.Once(key)`로 감싼다. 그 tick에 같은 key가 처음일 때만 참이다(이력이 tick별 key 집합을 갖는다). 재실행에서 같은 일이 다시 일어나도 두 번 나지 않는다. 원래 실행에서 났는데 재실행에서 나지 않은 key는 `OnPredictionCancelled(key)`로 알린다(취소할 수 있는 효과용).
- 이동 중 overlap·hit 이벤트도 같은 방식이다(key = 사건 종류 + 상대 객체).
- frame rate가 낮아 재실행이 frame을 더 늦추는 악순환을 막는다: frame 시간이 `net.predict.budget_ms`(기본 4 ms)를 넘겨 재실행에 쓰이면 다음 frame의 보정을 한 번 건너뛴다.

## 9.6 실행 문맥

`NetStepFlags`:

| flag | 뜻 | 쓰는 곳 |
| --- | --- | --- |
| `Authority` | 권한 측 실행 | 피해 적용, spawn 등 게임 결과 |
| `FirstRun` | 이 tick의 첫 실행 | 일회성 효과(`Once`가 대신해 준다) |
| `Resimulating` | 보정 뒤 재실행 | 비싼 부수 작업 생략 |
| `InputReal` | 실제 입력으로 실행(서버에서 꺼짐 = 반복·중립 입력) | 서버가 입력 없는 tick의 행동을 줄일 때 |
| `Standalone` | 네트워크 세션 없음 | |

규칙:

- 게임 결과(피해, 점수, spawn, 인벤토리)는 `Authority`에서만 바꾼다. 클라이언트는 결과를 예측해 보여 줄 수 있지만 `Predicted` 필드와 `Once` 효과로만 한다.
- Sparks: `@deterministic fn`이 `NetStep` 구현 자리다. 재실행 중 emit·`Changed`·일회성 효과를 부수 효과 장부로 누르는 규칙(Sparks 6장)이 `Once`의 언어 쪽 표현이다. 실행부는 장부의 key를 이력의 tick별 key 집합에 넣는다.

## 9.7 예측 상태 이력

- 클라이언트는 tick마다 (입력 자리 번호별 입력 조각, 예측 묶음 각 객체의 `Predicted` 필드 양자화 사본, `Once` key 집합)을 ring에 둔다. 깊이 `net.predict.history_ticks`(기본 128 — 60 Hz에서 약 2 s).
- 쓰임: 비교의 기준(9.5절 2), 권한 값이 없는 묶음 객체의 되돌리기 지점(9.5절 4), 재실행의 입력, 보정 디버거의 자료(10.12절).
- 서버는 이 이력을 두지 않는다. 서버의 과거는 되감기 이력(9.10절)뿐이다.
- 메모리: 객체당 `Predicted` 상태 크기 × 깊이. 캐릭터 하나에 수 KiB 수준이다.

**필드 밖의 상태(NW11에서 확정).** 정본이 `Predicted` 필드가 아니라 자기 배열인 구성원이 있다(능력 컴포넌트 — [Abilities 10.6절](../Abilities/10-SaveNetwork.ko.md)). 필드만 되돌리면 정본이 틀린 채 남는다. 그래서 구성원이 hook 셋을 구현할 수 있게 한다: 스텝 끝에 자기 상태를 byte로 쓰기, 두 byte 묶음을 견주기, byte에서 되돌리기. 이력, 어긋남 판정, 재실행은 필드와 같은 tick에 같은 순서로 다룬다. 서버의 상태를 무엇으로 받아 견주는지와 크기 상한은 NW11을 시작할 때 정한다. Abilities의 AB9가 이것을 기다린다.

## 9.8 화면 표현

시뮬레이션 상태와 화면에 그리는 transform을 나눈다. 충돌과 게임 로직은 시뮬레이션 상태를 쓴다.

- **스텝 사이 보간**: 예측 객체의 화면 transform은 직전 tick과 지금 tick 상태를 frame의 보간 비율로 섞은 값이다(엔진 런타임 5장의 고정 스텝 보간 비율). 화면 frame rate가 tick rate와 달라도 매끄럽다.
- **보정 offset**: 보정으로 시뮬레이션 위치가 움직여도 그린 것은 마지막으로 그린 자리에서 이어 간다. 그 차이를 반감기 `net.predict.smooth_half_life_ms`(기본 50 ms)로 줄인다. 차이가 `net.predict.teleport_distance`(기본 300 cm)와 0.25초에 가는 거리 가운데 큰 것을 넘으면 바로 놓는다. 자세한 것은 9.24절이다.
- offset은 화면용 하위 트리(메시 컴포넌트의 상대 transform)에만 적용한다. 카메라는 화면 transform을 따라간다.
- 서버는 이 단계가 없다.

## 9.9 관찰 객체

- `Observing` 객체의 `NetTransform`은 받은 즉시 적용하지 않고 **보간 버퍼**(객체당 ring 16개: tick, 위치, 회전, 속도)에 넣는다.
- `NetInterpolate` 단계에서 보간 tick(9.1절) 양옆의 두 표본으로 위치는 선형, 회전은 구면 보간해서 객체에 쓴다. 속도가 있으면 Hermite 보간을 쓸 수 있다(`NetTransform` 옵션).
- 표본이 모자라면 마지막 표본의 속도로 `net.interp.max_extrapolate_ms`(기본 100 ms)까지 외삽하고 그 뒤에는 멈춘다(`net.interp.extrapolated`·`net.interp.starved`).
- 순간이동: `NetTransform`의 순간이동 카운터가 바뀐 표본 사이는 보간하지 않고 건너뛴다.
- transform이 아닌 필드는 기본적으로 받은 즉시 적용된다. 화면과 시점을 맞춰야 하는 필드(발사 중, 자세)는 `NetApplyAtViewTime` 지정자를 붙이면 보간 tick이 그 값의 tick에 닿을 때 적용되고 `OnReplicated`도 그때 불린다.
- 다른 플레이어의 입력을 전달받아 앞으로 예측하는 방식(FishNet state forwarding)은 하지 않는다. 필요가 확인되면 입력 stream을 관찰 연결에 중계하는 것으로 더할 수 있다(후속).

## 9.10 되감기 판정

서버가 "쏜 사람이 그때 보던 화면" 기준으로 명중을 판정한다.

- **되감기 이력**: 판정 대상(`NetHitTarget` 컴포넌트 — 판정 도형의 집합: capsule·box·sphere, 뼈대에 붙은 도형은 그 tick의 Actor 공간 transform으로 푼 값)마다 서버가 `NetStepEnd`에서 (전체 경계, 도형별 transform)을 기록한다. 깊이 `net.rewind.history_ms`(기본 400 ms).
- **시각**: `NetViewTime` = tick + tick 안 진행률. 클라이언트가 입력마다 싣는 `viewTime`은 그 순간의 보간 tick이다(관찰 객체를 그 시각의 모습으로 보고 있었다).
- **검증**: 서버는 `viewTime`을 `[지금 − net.rewind.max_ms(기본 250 ms), 지금]`으로 자르고, 그 연결의 RTT와 보간 지연으로 추정한 값에서 `net.rewind.tolerance_ms`(기본 50 ms) 넘게 벗어나면 추정값 쪽으로 자른다. 잘린 양과 횟수는 연결별로 센다(`net.rewind.clamped`). 지연이 큰 플레이어가 무한히 과거를 쏘지 못한다.
- **질의** (`NetRewind`):

```cpp
Result<void> Raycast(NetViewTime time, const Ray& ray, const NetRewindFilter& filter, NetRewindHit& out) noexcept;
Result<void> SweepSphere(NetViewTime time, const Vector& from, const Vector& to, float radius, const NetRewindFilter& filter, NetRewindHit& out) noexcept;
Result<void> Overlap(NetViewTime time, const Sphere& sphere, const NetRewindFilter& filter, Array<NetRewindHit>& out) noexcept;
```

  1. 넓은 검사: 대상마다 그 시각 양옆 두 tick의 경계를 합친 상자와 ray·sweep을 검사한다.
  2. 좁은 검사: 통과한 대상의 도형 transform을 두 tick 사이에서 보간해 도형과 검사한다.
  3. 정적 월드는 지금 상태로 물리 질의를 한 번 하고, 더 가까운 쪽을 결과로 삼는다.
- 물리 body를 실제로 옮기지 않는다. 이력의 도형으로 직접 계산하므로 다른 시뮬레이션에 영향이 없고 worker에서 부를 수 있다.
- 쏜 사람 자신의 위치는 되감지 않는다. 그 tick의 서버 상태(입력이 실행된 tick)를 쓴다. 그래서 발사는 입력에 싣는다(9.2절).
- 진단: 질의마다 (요청 시각, 자른 양, 검사한 대상 수, 결과)를 남길 수 있고, 되감은 도형을 그려 보여 준다(10.12절).
- 한계: 맞은 쪽 입장에서는 엄폐한 뒤에 맞을 수 있다. `net.rewind.max_ms`가 그 상한이다. 값은 게임 성격에 맞춰 정한다.

## 9.11 캐릭터 이동

[엔진 런타임](../EngineRuntime/35-CharacterMovement.ko.md) 35장이 CR28로 미룬 부분의 틀이다. 상세(필드 목록, 이동 모드별 규칙)는 35장 개정에서 정한다(11.5절).

- CharacterMovement의 이동 한 스텝이 `NetStep`이다. `CharacterMovementComponent`는 `NetSteppable`을 직접 구현하지 않고 이동 스텝 함수만 낸다. `NetGame`의 연결부가 그 함수를 `NetSteppable`로 감싸 부른다(Gameplay가 네트워크 모듈에 기대지 않는다 — 엔진 런타임 44장). 이동은 **단독 실행에서도 같은 고정 스텝 경로로 돈다**(이동 경로를 둘 두지 않는다 — 35장의 권한 단독 실행 경로를 이 형태로 옮긴다).
- 입력: `CharacterMoveInput`(9.2절의 꼴) + 게임이 더하는 flag.
- `Predicted` 상태: 위치, 속도, 이동 모드, 딛고 선 base(객체 참조 + 상대 위치), 점프·웅크림 상태, 이동 모드별 보조 값.
- 서버가 건 변화(충격, 순간이동, 모드 강제)는 권한 측이 상태를 쓰는 것이다. 클라이언트는 다음 비교에서 다름을 발견하고 보정으로 받는다. 따로 통지하는 RPC가 없다.
- UE의 `ServerMove`·`ClientAdjustPosition` RPC 쌍, 가변 delta와 timestamp 검증, 저장 이동 합치기는 없다. 입력 stream(9.2절)과 보정(9.5절)이 그 일을 한다.
- 관찰 쪽: 보간 버퍼의 위치·회전과 복제된 속도·모드로 애니메이션을 고른다(9.15절). 관찰 객체에서는 이동 시뮬레이션을 돌리지 않는다.
- 움직이는 base 위의 이동, root motion, 탈것은 35장 개정의 항목이다.

## 9.12 물리 객체

- 기본: 물리 body는 서버가 시뮬레이션하고 `NetTransform`(+ 선속도·각속도·잠듦)을 복제한다. 클라이언트에서는 kinematic으로 두고 보간 버퍼의 값을 따른다(9.9절).
- 클라이언트가 조종하는 물리 객체(탈것)의 예측과, 예측 캐릭터가 미는 물체의 일치는 물리 body 재시뮬레이션이 있어야 한다. 그러려면 (a) Jolt 상태의 tick별 저장·복원 (b) 플랫폼 사이 결정성(Jolt의 교차 플랫폼 결정성 빌드 옵션)이 필요하다. 둘의 비용과 가능 여부를 NW13 뒤에 측정하고 단계를 따로 잡는다(11.3절 후속).
- 그 전까지 예측 캐릭터와 물리 물체의 상호작용은 서버 결과로 보정된다(밀린 물체는 보간 지연만큼 늦게 보인다).

## 9.13 예측 생성

- 클라이언트가 발사체 같은 객체를 서버 확인 전에 먼저 만드는 기능은 첫 단계에 넣지 않는다. 설계 방향만 적는다: 서버가 연결마다 `NetObjectId` 묶음을 미리 주고, 클라이언트는 그중 하나로 로컬 객체를 만든 뒤 입력에 그 ID를 싣는다. 서버가 같은 ID로 실제 객체를 만들면 생성 레코드가 로컬 객체에 묶이고, 거절하면 로컬 객체를 지운다(FishNet predicted spawn과 같은 꼴).
- 그 전에는 발사체를 "`Once` 효과로 그린 화면용 탄 + 서버 판정"으로 다룬다.

## 9.14 결정성

- 서버와 클라이언트의 `NetStep` 결과가 bit까지 같을 필요는 없다. 다르면 보정된다. 다만 자주 다르면 보정이 눈에 띄고 대역을 쓴다.
- `NetStep`이 지켜야 할 것: 입력·`Predicted` 상태·tick·정적 월드만 읽는다. 실제 시각, frame delta, 동기화되지 않은 난수, 복제 지연이 있는 다른 객체의 상태에 기대지 않는다.
- 난수: `NetRandom(tick, 객체 ID, salt)`(tick과 ID로 만든 seed의 결정적 난수)를 쓴다. 양쪽이 같은 값을 얻는다.
- 수학: 삼각함수처럼 플랫폼마다 결과가 다를 수 있는 연산은 `DeterministicMath`를 쓸 수 있다. 양자화(9.4절)와 `NetTolerance`가 작은 차이를 흡수한다.
- 측정: 연결별 보정 빈도(`net.predict.corrections` / s)가 지표다. 손실 없는 망과 같은 플랫폼에서 가만히 걷는 캐릭터의 보정이 10 s에 1회를 넘으면 `NetStep`에 결정적이지 않은 입력이 있는 것으로 보고 보정 기록의 필드 diff로 찾는다(11.4절 완료 기준).

## 9.15 애니메이션

뼈대 pose는 보내지 않는다. **무엇을 언제 시작했는지**를 상태로 복제하고 각자 재생한다. 재생 위치는 tick에서 계산하므로 재생하는 동안 대역을 쓰지 않는다.

| 종류 | 동기화하는 것 | 재생하는 쪽 |
| --- | --- | --- |
| 이동(대기·걷기·달리기·점프·웅크림) | 따로 없다. 이미 복제되는 속도·이동 모드·조준 방향 | 각자 그 값으로 애니메이션을 고른다. 상태 기계의 상태나 섞기 가중은 보내지 않는다 |
| 한 번 재생하는 동작(공격·재장전·피격·감정 표현. `AnimationComposition` — UE montage) | `NetAnimation`의 재생 기록 | 각자. 소유 클라이언트는 예측으로 먼저 시작한다 |
| 클립 이벤트(UE notify — 발소리·이펙트) | 보내지 않는다 | 각자의 재생에서 나온다 |
| 상태에 가까운 자세(무기 종류, 앉기, 조준) | 게임의 `Replicated` 필드 | 각자 그 값으로 고른다 |
| ragdoll | 시작했다는 상태, 시작 tick, 충격(위치·방향·크기) | 각자 시뮬레이션한다. 몸이 놓인 위치가 판정에 쓰이면 root body 하나만 `NetTransform`으로 맞춘다 |

**재생 기록.** `NetAnimation`은 `SkeletalMeshComponent`를 가진 Actor에 붙는 복제 컴포넌트다. 활성 재생마다 기록 하나를 두고 4개까지다. 컴포지션 하나가 슬롯을 여러 개 쓸 수 있고 같은 슬롯 그룹에서 활성인 재생은 하나이므로 슬롯이 아니라 재생으로 센다. 넘으면 `Play`가 `CapacityExceeded`다.

| 필드 | 뜻 |
| --- | --- |
| `animation` | 클립이나 AnimationComposition 에셋 참조. 토큰으로 보낸다(6.9절) |
| `playId` (8 bit) | 재생마다 1 오른다. 같은 동작을 연달아 재생해도 새 재생으로 안다. 각자의 64 bit 재생 핸들에 대응시킨다 |
| `anchorTick`·`anchorPosition` | 이 tick에 이 위치였다. 시작, 섹션 이동, 섹션 연결 변경, 배율 변경, 멈춤 때마다 새로 적는다 |
| `rate` | 재생 배율(멈춤은 0) |
| `section` | 기준 tick에 있던 AnimationComposition 섹션(이름 토큰 — 6.9절) |
| `sectionLinks` | 재생 중에 바꾼 섹션 연결만 담은 (섹션, 다음 섹션) 목록. 없으면 에셋의 연결이다. 8개까지이고 넘으면 연결을 바꾸는 호출이 `CapacityExceeded`다 |
| `blend` | 마지막으로 시작한 섞기: 종류(`In`·`AutoOut`·`Stopped`), 시작 tick, 그때의 가중(16 bit), 섞는 시간, 곡선 종류 |
| `blendOut` | 아직 시작하지 않은 자동 블렌드 아웃의 시간·곡선. 에셋 값 그대로면 싣지 않는다 |
| `autoBlendOut` (1 bit) | 끝에서 스스로 블렌드 아웃하는지. 에셋 값이 아니라 `Play`가 덮어쓴 것까지 반영한 결과(`AnimationCompositionPlayStatus::autoBlendOut`)다 |

- 재생 위치 = `anchorPosition + (보는 tick − anchorTick) × tick 길이 × rate`를 반복과 섹션 연결로 접은 값이다. 연결을 바꾸면 기준을 새로 적으므로 바꾸기 전의 연결은 알 필요가 없다. 관찰 객체의 보는 tick은 보간 tick(9.9절)이라 동작이 위치·회전과 같은 시점으로 보인다.
- 가중 = `blend`의 시작 가중에서 그 섞기를 `보는 tick − 시작 tick`만큼 진행한 값이다. 배율과 무관하다. 시작할 때 `In`·가중 0을 적는다. 블렌드 아웃 중에 섹션을 옮겨 다시 들어오면 그 tick과 그 순간의 가중으로 `In`을 새로 적는다.
- 자동 블렌드 아웃은 기록만으로 시작 tick을 계산할 수 있으므로 보통은 적지 않는다. 이미 시작한 뒤에 기준(`anchorTick`)을 새로 적을 때만 `AutoOut`을 함께 적는다. 배율을 바꿔도 처음 시간대로 끝나기 때문이다. 이때 섞는 시간은 에셋 값이 아니라 실제로 걸리는 시간이다(마지막 섹션이 짧으면 에셋 값보다 짧고, 기준을 새로 적은 뒤에는 다시 계산할 수 없다). `Stop`과 끊김은 `Stopped`를 적는다. 이미 블렌드 아웃 중이고 새 블렌드가 더 빨리 끝나지 않으면 시작 tick·가중·시간은 두고 종류만 `Stopped`로 바꾼다. 관찰 쪽이 끝까지 재생한 것과 끊긴 것을 구분해 알릴 수 있도록 둘을 나눈다.
- `autoBlendOut`이 거짓인 재생은 `AutoOut`을 시작하지 않는다. 계산한 위치가 끝을 넘으면 끝 위치에 머물고(역재생이면 시작 위치), 가중은 `blend`로 계산한 값을 그대로 쓴다. 그 뒤 구간의 root motion과 이벤트는 없다. `Stopped`의 섞기가 끝나야 재생이 끝나므로 그때까지 기록을 지우지 않고, 활성 재생 4개에도 센다. 받는 쪽은 이 값을 `AnimationCompositionPlayResume::autoBlendOut`에 넣고 `AnimationCompositionPlaySettings::autoBlendOut`은 비운다(함께 주면 오류).
- 기록은 곡선의 종류만 싣고 커브 에셋은 싣지 않는다. `Custom`이면 받는 쪽이 재생 중인 에셋에서 같은 방향의 커브를 쓰고, 에셋에도 없으면 오류다. 그래서 에셋과 다른 커스텀 커브를 넘긴 `Play`·`Stop`은 InvalidArgument로 거절한다. 새 재생이 앞의 것을 끊을 때는 새 재생의 블렌드 인 시간과, 끊기는 쪽 에셋의 블렌드 아웃 곡선을 쓴다(새 재생의 커브는 끊기는 쪽 기록으로 되찾을 수 없다).
- 적는 쪽도 양자화한 가중으로 계산한다. 그래야 서버·소유 클라이언트·재실행의 가중이 같다.
- RPC가 아니라 상태다. 늦게 접속하거나 범위에 새로 들어온 클라이언트도 지금 재생 위치에서 이어 보고, 이미 끝난 동작은 재생하지 않는다. 끝의 자세로 머무는 재생(`autoBlendOut`이 거짓)은 끝난 것이 아니므로 그 자세로 시작한다. 중간부터 볼 때 지나간 일반 이벤트는 내지 않고, 걸쳐 있는 구간 이벤트는 시작부터 낸다.
- 한 송신 사이에 같은 슬롯 그룹에서 두 번 시작하면 관찰자는 마지막 것만 본다. 빠짐없이 보여야 하는 짧은 효과는 `Once`나 RPC로 낸다.
- 재생 위치의 보정: 받은 기록으로 계산한 위치와 100 ms 넘게 다르면 바로 맞추고, 그보다 작으면 배율을 최대 10% 바꿔 따라잡는다.

**예측.** 소유 클라이언트가 입력으로 시작한 동작은 `NetStep` 안에서 `Play`를 불러 바로 재생한다.

- 재생 기록은 소유 클라이언트에서 `Predicted` 상태다(9.4절). 서버도 같은 tick에서 같은 기록을 만들면 아무 일도 없다.
- 서버가 거절하면(기록이 다르면) 보정이 서버의 기록으로 바꾸고, 잘못 시작한 동작은 블렌드 아웃으로 끝낸다. 재실행 중에는 애니메이션을 다시 시작하지 않고 재실행이 끝난 뒤의 기록만 화면에 반영한다.
- 서버가 시작한 동작(피격 등)은 예측하지 않고 받은 때 재생한다.

**root motion.** 이동을 만드는 동작은 `NetStep`이 재생 기록의 위치로 `[이전 tick, 지금 tick]` 구간의 root motion을 뽑아 이동에 쓴다. 화면의 pose나 섞기 가중에 기대지 않으므로 서버와 클라이언트, 재실행이 같은 값을 얻는다. 가중은 기록에서 계산한 것만 쓴다. 가중으로 섞은 root motion은 시간을 어떻게 나누느냐에 따라 값이 조금 달라지므로 늘 한 tick 단위로 뽑는다. 재실행도 tick마다 따로 뽑고 여러 tick을 한 번에 뽑지 않는다. 관찰 클라이언트는 root motion을 이동에 쓰지 않고 보간한 위치를 따른다. root motion이 있는 재생은 슬롯 그룹과 무관하게 하나만 활성이다(UE와 같음). 새로 시작하면 앞의 것을 `Stopped`로 끊는다. `NetStep`은 에셋이 아니라 로드 때 만든 불변 값(컴포지션 데이터와 메시별 바인딩)에서 뽑으므로 에셋을 풀지 않는다.

**서버.**

- 전용 서버도 재생 기록의 시간은 늘 진행한다. 판정 시점(공격이 닿는 구간)은 **tick과 재생 기록으로** 정하고 화면용 이벤트에 걸지 않는다. 판정에 쓸 클립 이벤트는 서버가 `NetStep`에서 구간으로 뽑는다(애니메이션 런타임 8.1절 `ExtractClipEvents`). `triggerOnDedicatedServer`가 꺼진 이벤트는 서버에서 내지 않는다.
- pose 계산은 필요한 객체만 한다. 뼈대에 붙은 판정 도형(9.10절 `NetHitTarget`)이 있으면 그 도형이 쓰는 뼈만 계산한다. 없으면 pose를 계산하지 않는다.

**진단.** `net.anim.started`·`corrected`(보정으로 바뀐 재생)·`snapped`(위치를 바로 맞춘 수)·`missing_asset`, 명령 `net.anim <객체>`(재생별 기록, 서버·클라이언트의 재생 위치 차이). overlay 3에 재생 위치 차이를 더한다.

**UE와 다른 점.** UE 엔진의 montage 재생은 자동으로 복제되지 않는다. GameplayAbilities 플러그인이 `FGameplayAbilityRepAnimMontage`(에셋, 배율, 위치, 구간, `PlayInstanceId`, 예측 키)를 복제하고 위치 차이가 0.1 s를 넘으면 맞춘다. 여기서는 능력 시스템 없이도 쓰도록 엔진의 표준 컴포넌트로 두고, 위치 대신 기준 tick을 보내 재생 중 갱신을 없앤다.

**단계.** 이동 애니메이션과 클립 하나의 `NetAnimation`은 NW12, `AnimationComposition`의 슬롯·섹션·root motion은 NW20이다. 재생 쪽 설계는 [애니메이션 컴포지션](../AnimationComposition/README.ko.md)이고, 이 절의 요구와 대응하는 자리는 그 문서 8.5절에 있다. NW20은 그 문서의 ACM 단계가 엔진에 들어온 뒤에 한다.

**시험.** 늦은 접속과 범위 재진입에서 재생 위치, 이미 끝난 동작을 재생하지 않음, 손실·순서 바뀜 뒤 수렴, 섹션 연결을 여러 개 바꾼 뒤의 늦은 접속, 섞는 중·블렌드 아웃 중·다시 들어온 뒤·자동 블렌드 아웃 중 배율 변경 뒤의 늦은 접속에서 가중이 같음, 에셋과 다른 `autoBlendOut`(양쪽 방향)이 받는 쪽에서도 같음과 끝의 자세로 머무는 중의 늦은 접속·정지, 같은 동작 연속 재생, 예측 성공·거절·재실행 중 중복 재생 없음, root motion 이동의 서버·클라이언트 일치, 이벤트가 한 번만 남, 판정 구간이 frame rate와 무관함, 에셋을 찾지 못함.
