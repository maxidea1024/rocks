## 14. 네트워크

Sparks 클래스의 복제 필드와 RPC다. 전송·범위·우선순위·예측의 구조는 [게임 네트워킹](../GameNetworking/README.ko.md)(이하 GN)이 정본이고, 이 장은 언어 쪽 표기·판정·실행 시점을 정한다. 실행부는 `ScriptNet` 모듈이다(GN NW15). C++와 같은 schema와 같은 직렬화기를 쓴다.

개정 2026-12-22: GN 8.8절·11.5절의 요청을 반영하였다(조건·RPC 인자·`RpcTime`·표준 타입·예측 문맥·빌드별 본문 제거·schema 생성). 결정은 SD79–SD87이다. 2026-12-22: EI7a(컴파일러의 진단과 언어 서버)와 EI7c(빌드별 본문 제거)를 구현하였다. 표준 복제 타입·예측·실행부는 미구현이다(§14.9).

### 14.1 예시

~~~text
class Weapon : ScriptableComponent {
    @net var Ammo: int = 30;
    @net(OwnerOnly) var Reserve: int = 90;
    @net(InitialOnly) var SkinIndex: int = 0;                 // 생성될 때 한 번만 간다
    @net(Group: "Team") var Marked = false;                   // Team 그룹에 든 연결에만 간다
    let ReloadKey = Action("Gameplay.Reload");

    on Enable() { RefreshAmmo(); }                            // 활성화 전 적용·late join 상태 반영
    on Ammo.Changed() { RefreshAmmo(); }                      // 모든 기기에서 실행

    @rpc(Server, Reliable, RateLimit: 5, Burst: 10, Validate: CanReload)
    fn RequestReload(slot: int) {                             // full 프로필
        if (Reserve == 0) { return; }                         // 서버에서 다시 검증
        Reload(Caller, slot);                                 // Caller: 호출한 플레이어(없으면 null)
    }

    fn CanReload(slot: int): bool { return slot >= 0 && slot < 4; }

    @rpc(AllClients, Unreliable, SkipOwner)
    fn PlayReloadEffect() { Effects.Play(); }                 // 소유자는 이미 자기 화면에서 재생했다

    on ReloadKey.Triggered() { Server.RequestReload(0); }     // 호출 위치에 원격 호출이 드러난다
}
~~~

### 14.2 복제 필드(core)

- **쓰기:** `@net` 필드는 **권한 구역** 안에서만 쓸 수 있다(SD45). 권한 구역은 `if (Owner.HasAuthority) { … }`(Actor 파생은 `HasAuthority`)의 참 분기, `@authorityOnly` 이벤트의 handler, 서버 RPC 본문, `on Disable`·`on Destroy` 안의 `HasAuthority` 분기다(정확한 판정은 §3.15). 권한 구역 밖의 쓰기는 컴파일 오류이며 `if (Owner.HasAuthority)` 감싸기를 수정 예로 제시한다. 실행 시 권한이 없는데 쓰면(권한이 바뀐 경우) 쓰기를 무시하고 위치별 1회 보고한다(fault 아님, §8.4). 예외는 `NetStep` 실행 중의 예측 필드 쓰기 하나다(§14.6).
- `@authorityOnly event`는 권한 측에서만 `emit`할 수 있고 위반은 `ContractViolation` fault다.
- **허용 타입**은 저장 가능 타입(§15), 복제되는 객체 참조, 표준 복제 타입(§14.5)이다.
- **변경 표시:** `@net` 필드에 쓰는 자리마다 실행부가 복제 dirty를 세운다(GN 6.4절). 스크립트가 따로 부를 함수는 없다.

`@net` 인자(SD79):

| 인자 | 뜻 | GN |
|---|---|---|
| (없음) | 범위에 든 모든 연결 | 6.10절 |
| `OwnerOnly` | 소유 연결에만 | `NetCondition = OwnerOnly` |
| `SkipOwner` | 소유 연결을 뺀 전부 | `NetCondition = SkipOwner` |
| `InitialOnly` | 생성 레코드에만 실린다. 그 뒤의 변경은 가지 않는다 | `NetCondition = InitialOnly` |
| `Group: "이름"` | 그 객체의 그룹 인스턴스에 든 연결에만 | `NetGroup` |
| `Predicted` (full) | 예측 대상 필드(§14.6) | `Predicted` |
| `Min:`·`Max:` | 숫자 필드의 전송 범위. bit 수와 수신 검사에 쓴다 | `NetRange` |
| `Precision:` | 실수·`vec3`의 양자화 단위 | `NetPrecision` |
| `MaxCount:` | 문자열 byte·컨테이너 원소의 상한(65,535까지) | `NetMaxCount` |
| `MaxElementBytes:` | 컨테이너에 든 문자열 하나의 byte 상한(65,535까지. 생략하면 1,024) | `NetMaxElementBytes` |

- 자리는 조건, `Predicted`, 이름 지정 인자 순이다. `T?` 필드에는 `T`의 규칙을 쓴다(`null`인지는 따로 보내므로 범위·정밀도·상한은 값이 있을 때만 쓰인다).
- 조건 셋은 하나만 쓴다. `Group:`은 조건과 함께 쓸 수 있고, 둘 다 만족하는 연결에만 간다.
- `Predicted`는 `SkipOwner`·`InitialOnly`·`Group:`과 함께 쓸 수 없다. 조종하는 연결이 매 송신마다 값을 받아야 하기 때문이다(GN 9.4절). 표준 복제 타입(§14.5)에도 첫 단계에는 쓸 수 없다.
- 전송 범위의 두 끝은 달라야 하고, 실수 필드의 범위에는 `Precision:`이 있어야 한다. 칸 수(범위 ÷ 정밀도)는 2^32 − 1까지다.
- 컨테이너 필드 자체는 `?`일 수 없다(`Array<int>?` — S1002). 빈 컨테이너로 나타내거나 struct로 감싼다. 컨테이너의 원소·키·값에 바로 컨테이너나 `T?` 값을 둘 수도 없다(S1002). struct로 감싸면 된다. `Set`의 원소와 `Map`의 키는 bool·정수·enum·`string`·`Soft<T>`·`Class<T>`·`InputAction`이다. RPC 인자도 같다.
- struct의 `var` 필드에는 값을 줄이는 인자(`Min:`·`Max:`·`Precision:`·`MaxCount:`·`MaxElementBytes:`)만 쓴다(SD92). 예: `struct ItemStack { @net(MaxCount: 32) var Name = ""; var Count = 0; }`. 그 struct를 복제할 때 쓰인다. 받는 연결을 정하는 인자는 class 필드에만 쓴다.
- 그룹 이름은 보간 없는 문자열 리터럴이고 ASCII 식별자다. 클래스 사슬 하나에 서로 다른 그룹은 8개까지다(GN 6.10절).
- 전송 범위를 벗어난 값을 권한 측이 쓰면 필드의 값은 그대로이고 전송 값만 범위로 잘린다. 개발 빌드가 필드 이름과 함께 경고한다(GN 6.3절). `@edit(Min:, Max:)`의 편집 범위와는 따로다.
- `MaxCount:`(생략하면 문자열 1,024 byte, 보통 컨테이너 원소 64개, 표준 복제 타입 원소 1,024개 — GN 6.12·6.15절)를 넘긴 값을 권한 측이 쓰면 필드의 값은 그대로이고 **그 필드를 보내지 않는다**. 받는 쪽은 마지막으로 받은 값을 유지하고, 권한 측은 위치별로 보고한다. 앞부분만 잘라 보내면 받는 쪽이 온전한 값으로 오해한다. 표준 복제 타입은 넘치는 추가 자체가 실패한다: `BudgetExceeded` fault이고 필드는 그대로다. 이미 넘은 목록에서 지우거나 원소를 고치는 것은 된다.
- 양자화한 값이 그대로면 보내지 않는다. 받는 쪽 값은 양자화된 값이므로 권한 측 값과 그 단위만큼 다를 수 있다.
- 첫 단계에 없는 것: `NetQuantize`·`NetTolerance`·`NetApplyAtViewTime`·`NetSplit`(C++ 지정자). 필요가 확인되면 같은 자리에 인자로 더한다.

### 14.3 받은 값의 적용과 Changed

클라이언트가 받은 값은 필드에 직접 쓴다. 권한 구역 검사, 실행 중 권한 검사, dirty 표시를 거치지 않는다(GN 7.11절, SD80). 순서는 다음이다.

1. 수신 frame 하나의 모든 객체·필드 값을 쓴다. 조종 객체의 예측 필드만 예외다. 보정 대기에 넣어 두고 `NetReconcile` 단계에서 맞춘다(§14.6). 새로 생긴 객체는 값을 쓴 뒤 spawn을 끝내므로 Awake·Enable이 이때 실행된다. 이 frame을 §5.3의 "엔진이 적용하는 batch 하나"로 본다. 그래서 handler가 도는 때에는 같은 frame에 실린 다른 객체의 값도 이미 들어가 있다.
2. 필드마다 엔진의 필드 통지를 낸다: 반영 hook → 변경 통지 → C++ `OnReplicated`. Sparks의 `Changed`는 이 가운데 변경 통지를 받는다. Sparks에는 `OnReplicated`에 해당하는 표기를 따로 두지 않는다. `on X.Changed`가 그 일을 한다.
3. `Changed`를 전달한 뒤 같은 frame에 붙어 온 RPC 본문을 실행한다. 받을 때가 아닌 객체의 RPC는 대기열에서 기다린다(§14.4).

통지의 문맥은 `NetApplyContext`(GN 6.21절)다. 실행부는 여기서 종류, 원소별 변경, 이전 값을 읽는다. 이전 값(`previous`)은 null일 수 있다(복사할 수 없는 타입, 메모리가 없을 때). Sparks의 `Changed`는 이전 값을 주지 않으므로 영향이 없다. 표준 복제 타입의 `ItemAdded`·`ItemChanged`·`ItemRemoved`(§14.5)는 `NetApplyContext`의 원소 자리를 쓰지 않는다. VM이 받기 전 값과 받은 값을 원소 ID로 견주어 낸다. 자기가 바꾼 값과 받은 값이 같은 규칙으로 간다(ScriptRuntime 56.6절 7b-D26).

- 2와 3은 **네트워크 수신** 스크립트 단계다(§5.4 표의 0번). 그래서 RPC 본문은 자기보다 먼저 적용된 값과 그 `Changed`의 결과를 본다. 예측 필드만은 보정 전 값이다.
- 생성과 함께 온 RPC의 본문은 켜진 객체면 `on Start`를 부른 뒤에 실행된다(GN 6.19절). `on Start`가 `await`로 기다리는 중일 수는 있다. 꺼진 객체는 `on Start`보다 먼저 실행된다(§14.4). 그래서 RPC 본문이 기대는 준비는 `on Awake`에 둔다.
- **활성화 전 적용**(초기 복제·late join)은 `Changed`를 발행하지 않는다(§5.3). 초기 상태는 `on Enable`에서 반영한다. 생성과 함께 온 첫 적용은 엔진이 변경 통지를 내지 않고 C++ `OnReplicated`만 부른다. 변경 통지가 왔을 때 `Changed`로 바꿀지는 그 instance의 `on Enable`이 끝났는지로 정한다(GN 6.19절). `beforeBeginPlay`나 `Initial`이라는 까닭만으로 버리지 않는다. `on Enable`과 `on Start` 사이에 온 값을 버리면 `on Enable`이 옛 값으로 맞춘 화면이 그대로 남는다. `on Awake`·`on Enable`이 받은 첫 값을 덮으면 엔진이 받은 값으로 되돌리고 통지한다. 이것도 `on Enable` 뒤이므로 `Changed`가 간다.
- 미해결 객체 참조(대상이 아직 없음)는 null이다. 대상이 생겨 값이 채워지면 필드가 바뀐 것이므로 `Changed`가 간다. 그래서 필드 자체가 `?` 없는 객체 타입이면(`@edit @net var X: Door`) S1002다. 객체 원소 컨테이너는 `Array<Actor>`로 쓴다. 미해결 원소는 파괴된 원소와 같이 번호 읽기가 null이고 순회가 건너뛴다(§4.3). `InputAction`은 저장 가능 값이라 이 규칙의 객체가 아니다. RPC 인자의 `?` 없는 객체가 받는 쪽에 없으면 그 호출을 버리고 위치별로 보고한다(§5.4의 재검증과 같다).

### 14.4 RPC(full)

- 자기 객체의 RPC만 `Server.`·`AllClients.`·`OwnerClient.` 접두로 호출하며 static manifest(RpcId)로 등록한다(전체 계획 §23.2). C++의 `Send<이름>`과 뜻이 같다(GN 8.1절).
- 네트워크 소유 connection이 아닌 호출자의 서버 RPC는 실행하지 않는다. 객체 인자는 호출자의 범위(interest set) 안에 있어야 하며, 아니면 그 호출을 버리고 센다(위반으로 치지 않는다 — 보낸 뒤 대상이 사라진 엇갈림일 수 있다. GN 8.5절). 길이·유한성·enum 값을 검사한다. 원격 client가 유발한 fault는 instance·session으로 확대하지 않는다.
- 클라이언트가 보낸 `Soft<T>`는 자동 로드하지 않는다(전체 계획 §17.1·§17.3).

`@rpc` 인자(SD81):

| 인자 | 자리 | 뜻 |
|---|---|---|
| `Server`·`AllClients`·`OwnerClient` | 첫 자리, 필수 | 실행되는 곳(GN 8.2절) |
| `Reliable`·`Unreliable` | 둘째 자리, 선택 | 생략하면 `Unreliable` |
| `SkipOwner` | 그다음, 선택. `AllClients`만 | 소유 연결에는 보내지 않는다 |
| `RateLimit:` | 이름 지정, `Server`만 | 연결마다 초당 허용 횟수(양수). 생략하면 방향 기본값 |
| `Burst:` | 이름 지정, `RateLimit:`과 함께만 | 한꺼번에 허용하는 횟수(1 이상의 정수). 생략하면 `RateLimit:`의 2배를 올림한 값 |
| `Validate:` | 이름 지정, `Server`만 | 검증 함수의 이름 |

- **검증 함수:** 같은 클래스 사슬의 `async`가 아닌 Sparks `fn`이고, 매개변수 타입이 RPC와 같고, `bool`을 돌려준다. 본문은 `@pure fn`과 같은 효과만 쓸 수 있다(§3.13). 어긋나면 S1009다(판정 순서는 §3.15). 거짓은 "정상 클라이언트가 보낼 수 없는 값"이라는 뜻이고 **연결을 끊는다**. 게임 규칙에 따른 거절은 본문에서 `return`한다. 언어 서버의 hover가 이 차이를 알려 준다. 검증 함수의 fault는 거짓으로 보지 않는다: 그 호출만 버리고 보고한다. 이 fault는 §8.4의 원격 fault 집계(60초에 100회)에 넣지 않는다. 스크립트 버그로 정상 플레이어를 끊지 않기 위해서다.
- **빈도:** 넘친 호출은 버리고 센다. 보내는 쪽에도 같은 제한이 있어 개발 빌드는 보내기 전에 경고한다(GN 8.5절).
- **순서(SD82):** 신뢰 RPC는 **같은 루트 객체 안에서만** 부른 순서대로 실행된다. 루트 객체는 Actor와 그 component들이다. 서로 다른 Actor의 RPC 사이에는 순서가 없다. 순서가 필요한 호출은 한 Actor에 둔다. 비신뢰 RPC는 도착도 순서도 보장하지 않는다.
- `AllClients`는 부른 순간 범위에 든 연결만 받는다. 늦게 들어온 연결도 알아야 하는 것은 `@net` 필드로 둔다.
- 재정의(`override fn`)는 기반의 `@rpc` 인자를 모두 잇는다. 다시 쓰면 S0621이다. 재정의 본문에서도 아래의 문맥 이름을 쓸 수 있다.
- 매개변수마다 범위·정밀도·상한을 주는 표기(GN 8.1절)는 첫 단계에 두지 않는다. 받은 값의 범위는 `Validate:`로 검사한다.

**부른 쪽이 곧 실행 쪽일 때(SD83).** 서버가 부른 `Server.F()`, 소유 클라이언트가 부른 `OwnerClient.F()`, 단독 실행의 모든 RPC는 네트워크를 타지 않고 그 자리의 기기에서 실행된다. 이때 본문은 `emit`처럼 발행 큐에 들어가, 지금 조각이 끝난 뒤 같은 스크립트 단계에서 실행된다(깊이 d+1, §5.4의 연쇄 상한이 적용된다). C++의 `Send<이름>`은 그 자리에서 바로 부른다. `Validate:` 함수는 개발 빌드에서만 불러 보고, 거짓이면 본문을 실행하되 위치별로 보고한다(단독 개발에서 잘못된 인자를 일찍 찾는다. 끊을 연결이 없다). 이때 `Validate:` 함수의 fault도 보고만 하고 본문을 실행한다. 출시 빌드에는 이 검사가 없으므로 본문을 건너뛰면 두 빌드의 결과가 달라진다. 위의 "그 호출만 버린다"는 네트워크로 온 호출의 규칙이다. `RateLimit:`은 적용하지 않는다. Sparks가 다른 이유는 둘이다.

- RPC 호출은 부른 본문에 그 함수의 효과를 더하지 않는다(§3.15). 바로 부르면 `on Tick` 안에서 금지된 생성 등이 이 길로 실행된다.
- 원격일 때도 단독일 때도 "RPC를 부른 다음 문장은 본문보다 먼저 실행된다"가 성립한다. 단독 실행에서만 맞는 순서가 생기지 않는다. 다만 RPC끼리 주고받는 연쇄는 단독 실행에서 한 단계 안에 이어지므로 깊이 상한에 닿을 수 있다.

**실행할 때의 수신 객체.** 원격이든 자기 기기든 본문을 실행하기 직전에 수신 instance를 다시 본다. 이미 끝난 instance(파괴됨, spawn이 실패해 되돌려짐, 격리됨)면 버리고 위치별로 보고한다. 비활성 instance에서는 실행한다. RPC는 이벤트 연결이 아니라 함수 호출이고, 신뢰 RPC가 비활성인 동안 조용히 사라지면 안 되기 때문이다. 아직 시작하지 않은 비활성 instance는 첫 시작 처리가 지난 뒤에 실행한다. 켜질 때까지 기다리면 RPC가 끝없이 쌓이므로 `on Start`보다 먼저다. 켜진 instance는 시작할 때까지 기다린다(GN 6.19절 "RPC의 대기"). `on Start`가 돌기 시작했으면 시작한 것이다. `await`로 멈춘 `on Start`가 RPC가 낼 이벤트를 기다릴 수 있기 때문이다. 기다린 RPC는 새 연쇄로 돈다(깊이 1). `on Disable`·`on Destroy`에서는 `emit`처럼 RPC도 부를 수 없다(S0602 — 자기 기기에서 실행할 instance가 곧 없어진다). 파괴와 함께 보낼 RPC는 `RequestDestroy()`를 부르기 전에 부른다. 이때 신뢰 RPC는 파괴보다 먼저 간다(GN 8.3절).

**문맥 이름.** 서버 RPC 본문에만 있다. `Validate:` 함수에는 없다.

| 이름 | 타입 | 뜻 |
|---|---|---|
| `Caller` | schema `SessionPlayer`의 `?` | 호출한 플레이어. 네트워크로 온 호출이면 보낸 연결의 플레이어, 권한 측이 스스로 부른 호출이면 이 객체의 소유 플레이어다. 소유 플레이어가 없으면 null이다(AI가 같은 요청 함수를 쓰는 경우) |
| `RpcTime` | schema `NetRpcTime` | 보낸 쪽이 호출한 시각: `Tick`(보낸 쪽 tick), `Fraction`(tick 안 진행률, 0–1), `ViewTime`(그때 화면에 보던 시각 — GN 9.10절의 되감기 질의에 넘긴다). 권한 측이 스스로 부른 호출이면 지금 시각이다 |
| `FromNetwork` | `bool` | 네트워크로 온 호출이면 참. 플레이어가 보낸 요청과 권한 측이 스스로 부른 호출을 가른다 |

- `RpcTime`의 값은 클라이언트가 주장한 시각을 서버가 허용 범위로 자른 것이다(GN 8.4절). 판정에 쓰되 그대로 믿지 않는다.
- 서버가 받은 tick(GN 8.4절 `serverTick`)은 넣지 않는다. 판정에 필요한 것은 보낸 쪽의 시각이고, 서버의 지금 tick은 엔진 시계에서 읽을 수 있다.
- 세 이름은 예약 이름이고(§3.7) 이 자리 밖에서 쓰면 S0321이다.
- `SessionPlayer`는 C++ `Player`(로컬 플레이어와 네트워크 플레이어의 공통 기반 — GN 5.3절)의 Sparks 이름이다(`ScriptName`). 엔진 타입 이름은 게임 타입 이름으로 쓸 수 없는데(§3.1) `class Player`는 게임이 가장 흔히 쓰는 이름이라 비켜 둔다(SD88).
- 대기열에 있는 동안 호출한 플레이어가 없어진 호출은 실행하지 않고 버린다(GN 8.4절). 그래서 `FromNetwork`가 참이면 본문이 시작할 때 `Caller`는 null이 아니다.
- tick에 정확히 맞아야 하는 행동(발사, 능력 사용)은 RPC가 아니라 예측 입력에 싣는다(§14.6).

**실행 시점.** 서버가 받은 RPC는 다음 고정 스텝의 시작에, pause 중에는 수신 단계 끝에 실행된다. 클라이언트는 §14.3의 순서다. 스크립트 단계로는 §5.4 표의 0번과 4번이다. pause 중에도 수신 단계의 `Changed`와 RPC 본문은 실행된다(pause를 푸는 요청이 실행돼야 한다).

### 14.5 표준 복제 타입

C++와 같은 타입이다(GN 6.12절, SD84).

| 타입 | 내용 | 쓰는 때 |
|---|---|---|
| `NetArray<T>` | 원소마다 안정 ID. 추가·삭제·변경을 원소 단위로 보낸다. **순서를 보장하지 않는다** | 인벤토리, 버프 목록 |
| `NetList<T>` | 순서 있는 배열. 연산 단위로 보낸다 | 채팅 줄, 대기열 |
| `NetMap<K, V>`·`NetSet<T>` | 키 단위로 보낸다. 순회 순서는 기기마다 다를 수 있다 | 점수표, 해금 목록 |
| `NetTimer` | 시작 tick·길이·멈춤만 복제한다. 남은 시간은 각 기기가 계산한다 | 재사용 대기, 라운드 시간 |
| `NetStopwatch` | 시작 tick·멈춘 시점 | 경과 시간 |

~~~text
class Inventory : ScriptableComponent {
    @net(OwnerOnly, MaxCount: 64) let Items = NetArray<ItemStack>();
    @net let Cooldown = NetTimer();

    on Items.ItemAdded(item: ItemStack) { ShowPickup(item); }

    @rpc(Server, Reliable) fn UseItem(itemId: int) {           // 순서가 기기마다 달라 번호를 보내지 않는다
        if (Cooldown.IsRunning) { return; }
        Cooldown.Start(1.5);
    }
}
~~~

- **자리:** class의 `@net let` 필드에만 둔다. 초기값은 그 타입의 빈 생성식이고 생략할 수 없다(`[]`도 안 된다). `var`, 지역 이름, 매개변수, 반환 타입, struct 필드, 이벤트 인자, 다른 타입의 인자, 초기값이 아닌 생성식에 쓰면 S1011이다. 필드 이름을 멤버 접근·원소 접근·`for`·이벤트 경로가 아닌 식에 써도 S1011이다(`let copy = Items;`). 필드가 네트워크 상태(원소 ID·변경 순번)를 쥐므로 값으로 복사할 수 없다. 이 타입에 한해 `@net`이 `let`에 붙는다. 이때 `let`은 재대입만 막는다: 변경 메서드, 원소 경로 쓰기, `on Items.Changed`는 된다(§3.2·§3.11·§3.12의 `let` 규칙에서 뺀다). 여섯 이름은 prelude 타입 이름으로 예약한다(§3.7).
- **멤버(SD93):** `NetArray`는 `Array`에서 순서를 다루는 `Insert`·`Sort`·`Reverse`를 뺀 것이고 `NetList`는 거기에 `Insert`가 있다. `NetMap`·`NetSet`은 `Map`·`Set`과 같다. `NetArray.RemoveAt`과 `Remove`는 마지막 원소를 빈자리로 옮긴다. `NetList.Insert` 뒤의 원소는 모두 다시 나간다.
- **쓰기:** 변경 메서드(`Add`·`Remove`·`Start` 등)는 그 필드의 쓰기다. 권한 구역 규칙(S1003)이 그대로 적용된다. `NetArray`·`NetList`·`NetMap`의 원소 안쪽 경로 쓰기(`Items[i].Count = 3`)도 그 원소의 변경으로 표시된다.
- **이벤트:** 모두 필드 전체의 `Changed`를 갖는다. 컨테이너는 여기에 `ItemAdded(item)`·`ItemChanged(item)`·`ItemRemoved(item)`을 더한다(`NetMap`은 키와 값). 이름이 C++의 `OnAdded`·`OnChanged`·`OnRemoved`와 다른 것은 `on Items.Changed`가 이미 필드 전체의 변경이기 때문이다. 전달 시점은 `Changed`와 같고 활성화 전 적용에는 내지 않는다. `NetSet`에는 `ItemChanged`가 없다. 필드 전체의 `Changed`가 먼저 나가고 지움, 더함, 바뀜이 뒤따른다. `ItemRemoved`는 지우기 전의 값을 받고, 객체 원소는 `T?`로 받는다. 한 조각 안에서 더했다가 지운 원소는 이벤트가 없다. 변경이 너무 많아 다 낼 수 없으면 원소 이벤트는 하나도 나가지 않고 `on Items.Reset()`이 한 번 온다. 경로의 대상이 바뀌었을 때도 온다(`on Target.Items.Reset()`). 꺼져 있던 객체의 목록이 그동안 바뀌었으면 그 객체가 다시 켜질 때 듣고 있던 다른 객체에 온다. 원소 이벤트로 목록을 따라가는 코드는 `on Enable`과 `Reset`에서 전체를 다시 만든다(SD94). 이 이벤트들의 handler는 `Changed`처럼 `await`와 재진입 attribute를 쓸 수 없다. 아직 없는 객체를 가리키는 원소를 받으면 `ItemAdded(null)`이 먼저 오고, 대상이 생기면 `ItemChanged(대상)`이 온다. 원소 객체의 이벤트를 묶어 받는 경로(`on Guards.Died` — §5.2)는 `Array<T>`에만 있고 `NetArray<T>`에는 첫 단계에 두지 않는다.
- `NetTimer`·`NetStopwatch`의 `Changed`는 연산(시작·멈춤·재개)에만 간다. 시간이 흐르는 것은 변경이 아니다.
- 원소 타입은 복제 타입이어야 한다(S1002). 멤버의 정확한 시그니처는 binding schema가 정한다.
- `@save`와 함께 쓸 수 없다(첫 단계). 저장할 값은 `@save` 필드에 옮겨 담는다.
- **보통 컨테이너:** `@net var X: Array<T>`·`Map<K, V>`·`Set<T>`는 지금처럼 쓸 수 있다. 한 원소만 바뀌어도 필드 전체를 보낸다. 최대 크기(`MaxCount:` × 원소의 최대 bit)가 16,384 bit를 넘으면 schema를 만들 수 없다(GN 6.12절) — 컴파일러가 S1012로 알린다(EI7b). 작은 목록에 맞고, 자주 바뀌거나 큰 목록은 표준 복제 타입을 쓴다.

### 14.6 예측과 `@deterministic`(full)

조종하는 객체를 클라이언트가 먼저 움직이고 서버 결과로 맞춘다(GN 9장). Sparks 클래스는 엔진 interface `NetSteppable`을 구현해 예측에 참여한다(SD85).

~~~text
class Dash : ScriptableComponent, NetSteppable {
    event Dashed();
    @net(Predicted) var Charge: float = 1.0;
    @net var UseCount: int = 0;

    @deterministic fn NetStep(step: NetStepContext) {
        let input = step.Input<DashInput>();
        if (input.Pressed && Charge >= 1.0) {
            Charge = 0.0;                                     // 예측 필드: 클라이언트도 쓴다
            emit Dashed();                                    // 재실행에서 두 번 나지 않는다
            if (Owner.HasAuthority) { UseCount += 1; }        // 게임 결과: 서버만
        }
        Charge = Math.Min(1.0, Charge + step.DeltaSeconds);
    }
}
~~~

- `NetStep`의 구현은 `@deterministic fn`이어야 한다. 아니면 S1010이다. 서버·클라이언트·단독 실행이 같은 함수를 고정 스텝마다 부른다.
- **쓰기 규칙:** `NetStep` 본문과 그 호출이 가져오는 효과 전체(다른 객체의 함수, 가상·interface dispatch 포함 — §3.13의 전이 폐포)에서
  - `@net(Predicted)` 필드는 권한 구역 밖에서도 쓸 수 있다. 다른 곳에서는 예측 필드도 권한 구역 안에서만 쓴다(S1003).
  - 그 밖의 필드 쓰기, 객체 쓰기, 생성, 자원 획득, 로드, 엔진 호출(schema `pure`·`const`·`oneShot`이 아닌 것)은 권한 구역 안에서만 한다. 밖이면 S1010이다. 보정이 되돌리는 것은 예측 상태뿐이라, 다른 것을 바꾸면 재실행 때 두 번 쌓이고 클라이언트가 게임 결과를 바꾸게 된다(GN 9.6절).
  - 예측 상태만 바꾸는 엔진 함수(이동 등)는 binding schema가 `predicted`로 표시한 것만 권한 구역 밖에서 부를 수 있다. 그 상태의 되돌리기는 엔진 쪽 예측 대상이 맡는다.
- **읽기:** 예측 필드, 입력, tick, 정적 월드, `let`·`@edit` 값에만 기대야 한다(GN 9.14절). 다른 `var`를 읽는 것은 컴파일러가 막지 않는다. 실행 중 보정 기록이 어긋난 필드를 알려 준다.
- **부수 효과 장부:** `emit`과 binding이 일회성 효과로 선언한 호출은 장부에 key를 남긴다. key는 (instance, 소스 위치 ID, 그 tick에서 그 위치의 몇 번째 실행인지)다. 실행부는 이 key를 예측 이력의 tick별 key 집합(GN 9.5절 `Once`)에 넣고, 재실행에서 이미 있는 key면 효과를 내지 않는다. 스크립트가 `Once`를 직접 부르지 않는다. 원래 실행에서 났는데 재실행에서 나지 않은 효과를 취소하는 알림은 첫 단계에 두지 않는다.
- **재실행의 자리:** 클라이언트의 재실행은 수신 단계 바로 뒤의 `NetReconcile`에서 돈다(§5.4 표의 0번 다음). 재실행에서 처음 난 `emit`과 보정의 `Changed`는 재실행이 모두 끝난 뒤 그 단계에서 전달한다.
- **`Changed`:** 재실행 중의 중간 값은 전달하지 않는다. 보정이 끝난 뒤 보정 전 값과 다른 필드마다 한 번 전달한다. 스텝 끝에 예측 정밀도로 맞추는 쓰기(GN 9.4절)는 `Changed`를 내지 않는다.
- **난수:** `NetStep` 안의 `Random`은 instance stream을 쓰지 않는다. (tick, 객체의 네트워크 ID, 소스 위치 ID, 그 tick에서 그 위치의 몇 번째 뽑기인지)로 정해지는 값이다(GN 9.14절 `NetRandom`). 재실행과 서버가 같은 값을 얻고, stream 상태를 되돌릴 필요가 없다. 번호를 위치마다 따로 세므로 서버만 실행하는 권한 구역의 뽑기가 뒤의 뽑기를 어긋나게 하지 않는다. 바깥의 `Random` stream은 이 뽑기로 진행하지 않는다.
- `await`는 쓸 수 없다. `@deterministic fn`에 허용된 `NextFixedTick()` 대기도 `NetStep`에서는 금지다(interface 함수가 `async`가 아니다).
- 예측이 아닌 `@deterministic fn`(replay 대상)의 규칙은 §3.13 그대로다.
- **아직 정하지 않은 것:** 입력 struct(`DashInput`)를 Sparks에서 선언하는 표기, 입력을 만드는 함수(GN 9.2절 `ProduceInput`)의 자리, component를 예측 묶음에 넣는 방법(`AddToPredictionGroup`), `step.Input<T>()`에 Sparks struct를 넘기는 binding이다. 엔진 쪽은 묶음의 구성원마다 `NetInput` struct 하나와 `ProduceInput`이다(GN 9.2절). Sparks의 표기는 EI7b 앞에서 정한다. 위 예시의 그 부분은 모양을 보이기 위한 것이다.

### 14.7 빌드별 본문 제거

클라이언트 실행 파일에 서버 판정식이 실리지 않게 한다(GN 8.6절, SD86·SD89). 컴파일 설정 `CodeStrip: None | Server | Client`가 정하고 게임 타깃의 종류에서 온다(`.sparkc`는 쿠킹이 아니라 게임 타깃을 빌드할 때 만들고, 쿠킹은 그 결과를 묶기만 한다 — ScriptRuntime 33장, [출시](../SparksRelease.ko.md) 4절): Client 타깃은 `Server`, Server 타깃은 `Client`, 나머지는 `None`이다. `sparks build --strip server|client`이고 프로그램 목록이 그 값을 적는다(SparksTools 7.5절).

| 타깃 | 빼는 것 |
|---|---|
| 클라이언트 전용(`Server`를 뺌) | 서버 RPC 본문, 그 `Validate:` 함수(다른 곳에서 쓰지 않을 때), 복제 클래스의 권한 이벤트 handler 본문(아래), 복제 클래스의 권한 구역 |
| 전용 서버(`Client`를 뺌) | `AllClients`·`OwnerClient` RPC 본문 |
| 그 밖(에디터, Tryout, 개발 실행, 클라이언트 실행 파일의 단독 플레이를 지원하는 게임) | 없음 |

- **때:** 타입 검사와 모든 진단이 끝난 뒤, bytecode를 만들기 전이다. 그래서 진단은 대상과 무관하게 같다. 뺀 구역에서만 쓰는 import·상수·함수에 미사용 오류를 내지 않는다.
- **남는 것:** 호출하는 쪽, 필드, RPC 표, FunctionId·RpcId. schema 해시는 본문과 무관하므로 양쪽 빌드의 schema가 맞는다(GN 6.2절). 접속은 정적 토큰 표의 해시도 보므로, 그 표는 제거 전의 에셋 목록으로 만든다(GN 6.9절).
- 뺀 본문만 참조하던 함수·상수·에셋 리터럴은 도달 불가로 함께 지운다. 클라이언트 패키지에 서버만 쓰는 에셋이 하드 의존으로 딸려 가지 않는다. 함수는 번호와 시그니처를 남기고 본문만 뺀다(함수 표의 번호와 interface hash가 대상마다 같게).
- **도달 불가 판정:** 뿌리는 handler, 진입 본문(§3.15), attribute가 있는 함수(`@pure`·`@worker`·`@deterministic`만 있으면 뿌리가 아니다), 아무 데서도 부르지 않는 함수, 본문 밖(필드 초기값·const)에서 부르는 함수(지금은 상수식이라 없다)다. 에셋이나 엔진이 이름으로 부르는 `@pure fn`(UI binding 변환 함수, StateTree 조건 — §6.2·§10)은 아직 없다. 그 연결을 만드는 단계가 그런 함수를 뿌리에 더한다. 호출은 재정의와 interface 구현 모두로 간다. 빼기 전에는 뿌리에서 닿고 뺀 뒤에는 닿지 않는 함수의 본문을 뺀다. 원래부터 닿지 않던 함수(서로만 부르는 묶음)는 건드리지 않고, 그 함수가 부르는 것도 남긴다.
- **권한 이벤트의 handler:** `@authorityOnly` 이벤트와 schema `publisher: "server"` 이벤트의 handler는 발행자가 복제 클래스일 때만 뺀다. 발행자의 정적 타입이 복제 클래스이거나, 발행자가 자기 묶음(`this`, component의 `Owner`)이고 handler를 담은 클래스가 복제 클래스인 경우다. 그 밖의 발행자는 클라이언트의 로컬 객체일 수 있어(권한이 참이라 발행한다) 남긴다.
- **권한 구역의 범위:** `@net` 필드나 `@rpc` 함수가 있는 Sparks 클래스 사슬에서만 뺀다(엔진 기반 클래스의 복제 여부는 binding schema에 실리는 EI7b부터 함께 본다. 그때까지는 빼지 않는 쪽이다). `Actor`와 `Component` 자신의 복제 필드는 세지 않는다. 세면 모든 Actor가 복제 클래스가 된다(GN 6.22절). `Pawn`처럼 그 아래의 엔진 클래스는 센다. `HasAuthority`는 루트 Actor 묶음 단위로 정해진다(GN 6.14절, NWD57): 클라이언트에서는 복제로 받은 것이 아니고 Actor와 그 component·소유 객체 어디에도 복제 클래스가 없는 묶음만 참이다. 그런 묶음의 구역은 클라이언트에서도 돌아야 하므로 복제 클래스가 아닌 곳은 빼지 않는다. 복제 클래스의 instance는 클라이언트에서 언제나 거짓이므로(복제를 끊고 남긴 객체, 클라이언트가 직접 만든 것, 로컬 Actor에 붙인 component도) 빼도 동작이 같다. component가 물은 `Owner.HasAuthority`도 자기와 같은 답이다. 조건식은 권한 시험까지만 남긴다. `&&`에서 권한 시험 뒤의 항은 함께 뺀다(`HasAuthority && Roll < DropRate()`의 판정식이 실리지 않게). 뺀 항도 뺀 자리다: 권한 시험이 참이라 그 항을 평가하게 되면 아래의 fault다. 조기 반환 관용구(§3.15) 뒤의 나머지 블록도 같은 구역이다.
- **뺀 자리에 도달하면** fault `StrippedCode`(`FAULT 5`)다(SD89). 위 규칙에서는 도달할 수 없으므로 엔진 구현의 오류를 드러내는 안전망이다. 지나가면 뺀 구역의 `return`·대입이 정하던 흐름과 값이 조용히 달라진다. 복제되지 않는 Actor에 복제 component를 붙인 경우도 여기에 오지 않으며, 엔진이 개발 빌드에서 따로 경고한다(`net.repl.local_replicated_class`).
- **맞지 않는 실행 파일:** 서버 코드를 뺀 프로그램을 서버 코드가 있는 실행 파일(Game·Editor·Server)에서, 클라이언트 코드를 뺀 프로그램을 클라이언트 코드가 있는 실행 파일에서 시작하면 게임 session이 거부한다(`Unsupported`). 빼지 않은 프로그램은 어디서나 돈다. 쿠킹(`asset-cook --sparks-program`)은 실행하지 않으므로 뺀 프로그램도 받는다. 뺀 값이 다른 목록으로 reload하는 것도 거부한다.
- AOT(§12.5)도 같은 typed IR에서 생성하므로 같은 규칙이다.

### 14.8 복제 schema

- Sparks 컴파일러가 클래스마다 schema를 만들어 `.sparkc`에 싣는다: 필드 표(FieldId, 직렬화기와 인자, 조건, 그룹, 예측 여부)와 RPC 표(RpcId, 방향, 신뢰, `SkipOwner`, 인자 직렬화기, 빈도 제한). 형식과 해시(BLAKE3)는 C++ 메타 컴파일러와 같은 정규 표현이다(GN 6.2절). 실행부는 C++와 같은 descriptor 직렬화기 하나다.
- `.sparkc`에는 그 클래스가 더한 것만 싣는다. 엔진 기반 클래스의 schema 뒤에 잇는 일과 최종 해시는 등록할 때 한다. 엔진을 다시 빌드해 기반이 바뀌어도 `.sparkc`를 다시 만들지 않는다.
- 필드 순서와 RPC 번호는 선언 순서다. 해시는 타입·필드·RPC의 안정 ID로 계산하므로 `@formerly`로 이름만 바꾸면 해시는 그대로다. 빈도 제한 값도 해시에 넣지 않는다(GN 6.2절).
- schema 하나의 필드는 기반을 합쳐 256개까지다. Sparks 클래스 사슬만으로 넘으면 S1012이고, 엔진 기반과 합쳐 넘으면 클래스 등록이 이름과 수를 들어 거부한다. 그룹 8개도 같다.
- 실행 중 schema 교체는 §12.4의 R4다.

### 14.9 구현 순서

| 단계 | 내용 | 선행 |
|---|---|---|
| EI7a (완료 — 2026-12-22) | 컴파일러의 진단: `@net`·`@rpc` 인자(S0623, 인자 `Predicted`의 S1113), S1009, 재정의의 `@rpc` 금지와 `Caller`, `RpcTime`·`FromNetwork`의 이름·타입 판정(시험 schema), `?` 없는 `@net` 객체 필드의 S1002, `on Disable`·`on Destroy`의 RPC 금지, 진입 본문에 엔진 interface 구현 추가, 언어 서버 완성·hover | 없음. `FromNetwork`의 코드 생성은 EI7d1, `RpcTime`은 EI7d2다. 그때까지 `RpcTime`은 읽는 자리에서 `ContractViolation`으로 멈춘다. 엔진 schema에 `SessionPlayer`·`NetRpcTime`이 생기기 전에는 `Caller`·`RpcTime`이 S0321이다(지금 문맥 이름은 객체 참조만 낼 수 있고 `NetRpcTime`은 값 struct다) |
| EI7b1 | 복제 필드 등록: 인자 검사 보강, `MaxElementBytes:`, S1012, bytecode 형식 27, `FieldNetMeta` 변환([ScriptRuntime 56장](../ScriptRuntime/56-EI7b.ko.md)) | 없음 |
| EI7b2 | 표준 복제 컨테이너(S1011)와 원소 이벤트([ScriptRuntime 56.6절](../ScriptRuntime/56-EI7b.ko.md)) | EI7b1 |
| EI7b3 | `NetSteppable`·예측 필드(S1010), `NetTimer`·`NetStopwatch` | GN NW11 |
| EI7c (완료 — 2026-12-22) | 컴파일러·도구·적재: `CodeStrip`(§14.7) | BuildTargets의 `ROCKS_WITH_SERVER_CODE`(있음). 설치 SDK로 하는 게임 빌드는 아직 Game·Editor 타깃만 받으므로(`GamePlanning`), 실제 Client·Server 게임 빌드는 SDK가 그 변형을 실을 때부터다 |
| EI7d1 (완료 — 2027-01-01) | 자기 기기에서 도는 RPC: 발행 큐, 시작 전 객체의 대기, `Validate:`의 개발 빌드 검사, `FromNetwork`, bytecode 형식 29의 RPC 테이블([ScriptRuntime 58장](../ScriptRuntime/58-Rpc.ko.md)). 상대에게 갈 RPC는 버리고 알린다 | 없음 |
| EI7d2 | 네트워크 실행부: 복제·RPC 보내기와 받기·수신 단계·`Caller`·`RpcTime`·R4. 클래스를 등록할 때 복제 필드와 RPC를 TypeRegistry에 함께 알려 `World::IsReplicatedClass`가 Sparks 복제 클래스를 세게 한다. 그전에는 클라이언트가 만든 Sparks 복제 클래스 Actor의 `HasAuthority`가 참이므로, §14.7로 본문을 뺀 클라이언트 빌드는 이 단계 뒤에만 낸다 | EI7d1, GN NW15(`RpcTime`은 NW11) |
| EI7e | 실행부: 예측(장부·난수·`Changed` 묶기) | EI7d2, GN NW11 |

### 14.10 Networking과 맞춘 것

GN 8.8절의 답(2026-12-22)으로 모두 정해졌다. 위 절들에 반영하였다.

| 번호 | 정한 것 | 자리 |
|---|---|---|
| Q1 | C++는 `NetRateLimit = 값`(초당)과 `NetBurst = 값` 둘이다. 여기의 `RateLimit:`·`Burst:`와 같은 규칙이고 schema 해시에 넣지 않는다 | §14.4, GN 8.5절 |
| Q2 | `Caller`는 플레이어이고 없을 수 있다. 네트워크로 온 호출인지는 `FromNetwork`가 알린다 | §14.4, GN 8.4절 |
| Q3 | 권한 구역은 복제 클래스에서만 뺀다. 클라이언트에 있는 복제 클래스 instance의 `HasAuthority`는 언제나 거짓이다 | §14.7, GN 6.14절 |
| Q4 | 초기 적용은 BeginPlay 앞이고 변경 통지를 내지 않는다. 통지 문맥에 적용 종류와 `beforeBeginPlay`가 있다 | §14.3, GN 7.11절 |
| Q5 | 보통 컨테이너는 필드 전체 직렬화기를 쓴다. 원소 상한의 기본은 64, 필드 크기 상한은 16,384 bit | §14.2·§14.5, GN 6.12절 |
| Q6 | `NetRpcTime`의 멤버는 `Tick`·`Fraction`·`ViewTime` | §14.4 |
| Q7 | 재실행 중의 통지는 미루고 `NetReconcile` 끝에 필드마다 한 번 | §14.6, GN 9.5절 |
| Q8 | 정적 토큰 표는 쿠킹 대상과 무관한 입력(본문 제거 전)으로 만든다 | §14.7, GN 6.9절 |
| Q9 | 객체 인자가 보낸 연결의 범위에서 풀리지 않으면 그 호출을 버린다(위반으로 치지 않는다) | §14.4, GN 8.5절 |
| Q10 | schema 해시는 타입·필드·RPC 모두 안정 ID로 계산한다 | §14.8, GN 6.2절 |
| Q11 | 예측 묶음의 구성원마다 `NetInput` struct 하나와 `ProduceInput`. 표기는 EI7b 앞에서 여기서 정한다 | §14.6, GN 9.2절 |
