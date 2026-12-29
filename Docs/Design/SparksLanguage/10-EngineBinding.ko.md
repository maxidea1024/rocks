## 10. 엔진 바인딩

### 10.1 C++ 선언과 Sparks에서의 형태

기존 `ROCKS_CLASS`·`ROCKS_PROPERTY`에 함수 리플렉션(CU2)·enum·struct(CU8)를 더한 선언에서 바인딩을 생성한다. 노출은 opt-in이다(UE `BlueprintType`·`BlueprintReadOnly`와 같다 — 노출 지정자가 없는 타입·필드는 스크립트에 보이지 않는다, 2026-11-26 사용자 결정). 지정자·타입 대응·생성 규칙의 세부는 [Sparks 엔진 binding](../SparksBinding.ko.md)(EI1) 2절이다. 이벤트는 Core `MulticastDelegate` 필드에 `ROCKS_PROPERTY`를 붙이고, 메타 컴파일러가 필드 타입으로 `FieldKind::Event`를 판별한다(CU3 — 현재 `FieldKind`는 `Value`·`ObjectReference`뿐). 이벤트 인자 이름은 `Params` 지정자로 주며 이벤트 필드의 이름도 §10.3의 필드 이름 변환을 따른다. 매크로 이름은 현재 코드 기준이다(매크로 단축 개명은 보류 중이며 착수 시 함께 바꾼다).

C++ · `Health.h`:

~~~cpp
ROCKS_CLASS(ScriptExtensible)             // 신설 지정자. World 파생이므로 WorldOnly는 상속된다
class Health : public rocks::Component {
    ROCKS_GENERATED_BODY()

public:
    explicit Health(rocks::Allocator& allocator) noexcept
        : rocks::Component(allocator), Died(allocator) {}

    ROCKS_PROPERTY(Edit, SaveGame, ScriptWritable)  // Edit: CU1 편집 메타(신설), SaveGame: 현재 지정자
    rocks::int32 maxHealth_ = 100;

    ROCKS_PROPERTY(ReadOnly, ScriptReadOnly, Replicated)  // Replicated: 네트워크 단계에서 신설
    rocks::int32 current_ = 100;

    ROCKS_PROPERTY(Params = "killer", ScriptAssignable)  // CU3: 이벤트 필드 → FieldKind::Event(EventReflection ED8), Sparks 노출(SparksBinding B20)
    rocks::Event<rocks::WeakObjectRef<rocks::Actor>> Died;

    ROCKS_FUNCTION(Lane = Game, Effects = WriteWorld)   // CU2
    rocks::Result<void> ApplyDamage(rocks::int32 amount, rocks::WeakObjectRef<rocks::Actor> instigator);
};
~~~

Sparks에서는 `var MaxHealth: int32`(편집·저장), 읽기 전용 속성 `Current: int32`, `event Died(killer: Actor?)`, `fn ApplyDamage(amount: int32, instigator: Actor?): Result<void>`로 보인다(Strata hover 표기, 소스 문법이 아님).

| 예시의 이름 | 현재 상태 | 선행 |
|---|---|---|
| `ROCKS_CLASS`·`ROCKS_PROPERTY`·`ROCKS_GENERATED_BODY`, `SaveGame`·`ReadOnly`·`Name =` | 있음 | — |
| `ScriptType`·`NotScriptType`, `ScriptExtensible`·`NotScriptExtensible`, `ScriptWorldAccess`, `ScriptReadOnly`·`ScriptWritable`, `ScriptName` | 있음(EI1a — SparksBinding 2절 B1·6절) | — |
| `Params`, `FieldKind::Event` | 있음(EventReflection EV2) | — |
| `ScriptAssignable` | EI1c(SparksBinding 9절) | — |
| `Edit`(편집 메타) | 없음 | UiToolkit CU1 |
| `ROCKS_FUNCTION`, `ScriptCallable`·`ScriptEffects` | 있음(FR1·EI1b — SparksBinding 7절) | — |
| `Lane` 등 실행 계약 지정자 | 없음(`ScriptCallable`이 Game lane을 약속 — B12) | 실행 host(EI2) |
| `Replicated` | 없음 | 네트워크 단계(RX 0절 범위 밖) |

**Sparks 필드와 엔진 필드 플래그.** Sparks 클래스의 필드는 C++ 필드가 아니라 스크립트 instance 저장소에 놓이며, 런타임에 등록하는 schema(동적 schema — 연동 요구 SE-O3)로 리플렉션·저장·override·Changed에 참여한다. attribute는 다음 플래그에 대응한다.

| Sparks | 엔진 필드 의미 |
|---|---|
| attribute 없는 `var` | Transient(패키지·세이브에 저장하지 않는 실행 상태) |
| `@edit` | 영속(패키지에 저장) + 편집 노출(CU1) + prefab override 대상 |
| `@save` | SaveGame(세이브 범위) |
| `@net` | Replicated. 인자는 GN의 필드 지정자에 하나씩 대응한다(§14.2) |
| `let` | 스크립트 쪽 재대입 금지(엔진 `ReadOnly`와 별개) |
| `@edit(Min:, Max:)` | CU1 강제 범위(편집 입력 범위이자 실행 계약, §15) |
| `@edit(UiMin:, UiMax:, Units:, Category:, EditIf:)` | CU1 편집 메타(편집기 전용) |
| `///` 문서 주석 | 편집기 tooltip |

### 10.2 binding schema

| 대상 | 기록 항목 |
|---|---|
| 타입 | TypeId, 기반 타입, `ScriptExtensible`, 수명 종류(엔진 객체·에셋·값), 외형 전용 여부(준비 mask), 구현한 interface 표(CU9) |
| 필드 | FieldId, 값 형식, 단위, nullability, 편집·저장·복제·ReadOnly·`ScriptWritable`, 변경 통지 지원(CU5) |
| 계산 속성 | getter·setter 함수 쌍으로 만든 쓰기 가능한 속성(예: `RelativeLocation` ← `SceneComponent`의 `relativeTransform`과 `SetRelativeLocation`). 손실이 생길 수 있는 왕복(quat 저장값 ↔ `RelativeRotation` Rotator)은 binding이 정규화 규칙을 선언한다. C++ 선언은 접근자 함수의 `ScriptGetter`·`ScriptSetter`, 경로 대입은 §4.4대로 getter 읽기 → 수정 → setter 쓰기, setter가 거부하면(예: Static 컴포넌트 이동) host가 원인을 경고 로그로 남기고 값은 그대로 두며 실행을 이어 간다(fault 아님 — SparksBinding B30–B35) |
| 함수 | FunctionId, 시그니처와 nullability, 초당 값 인자, lane, `ThreadSafe`, `Deterministic`, 부수 효과, 최대 작업량, 취소 가능 여부, `MaySafepoint`, 권한, 편집기·출시 가용성, 오류 타입, `NoFatalOnInput`(입력 오류로 Fatal하지 않음 — 선언이 없으면 노출 불가, §8.4), PendingDestroy 대상에서의 동작(읽기 허용·쓰기는 효과 없음 또는 `ContractViolation`). 노출 지정자 `ScriptCallable`이 `NoFatalOnInput`·Game lane을 함께 약속하고, PendingDestroy 대상에서는 실행 host가 `Const` 함수만 부르고 그 밖은 효과 없이 건너뛴다(EI1b — SparksBinding B12) |
| 자원 정책 | 반환하는 것의 종류: 유지 자원(로드 요청 `LoadRequest<T>` 포함) / 일회성 효과 / 값. 기다리는 API는 고립 완료 해제 경로를 선언. 선언이 없으면 노출 불가 |
| 파괴 지연 | 엔진 객체를 파괴하는 함수는 스크립트 단계 끝 deferred command로 처리함을 선언(SD3) |
| 이벤트 | `FieldKind::Event`, FieldId, 인자 이름(`Params`)·형식, 발행 lane, 발행 측(서버·소유 클라이언트·모든 기기), VM 연결 thunk(스크립트 단계 안 native 발행의 전달은 schema가 아니라 §5.4 규칙 — SD78) |

#### binding schema 파일 형식(LC2a 확정, SD61)

파일 하나는 엔진 C++ 모듈 하나의 바인딩이며 이름은 `<모듈>.sparkbind.json`이다. 엄격한 JSON(Core `JsonSyntax::Strict`, 생성기는 Canonical 출력)이고 알 수 없는 key·빠진 필수 key·값 종류 오류는 S1120이다(위치는 그 값의 시작, 빠진 key는 그 객체의 시작). 생성기(EI1, 연동 요구 SE-R4)는 이 형식을 쓴다. 표의 key는 LC2(이름·타입)가 쓰는 것이며, 효과·lane·자원 정책·파괴 지연 등 §10.2 표의 나머지는 그것을 쓰는 마일스톤(LC3 이후)이 key를 더하면서 이 표에 적는다(형식 번호는 EI1 출시 전까지 1을 유지한다).

| 위치 | key | 필수 | 값 |
|---|---|---|---|
| 최상위 | `format` | 예 | `1` |
| 최상위 | `package` | 예 | 패키지 이름. 지금은 엔진 패키지 `Rocks`뿐이다(엔진 플러그인 패키지는 그 단계에서 정한다 — 그 밖의 이름은 S1120). 여러 파일이 같은 패키지를 이룬다 |
| 최상위 | `module` | 예 | C++ 모듈 이름(ASCII 영문자·숫자, 영문 대문자로 시작) |
| 최상위 | `types` | 예 | 타입 객체 배열 |
| 타입 | `name` | 예 | 스크립트 타입 이름(영문 대문자로 시작하는 ASCII 영문자·숫자). 한 패키지 안에서 중복 불가 |
| 타입 | `id` | 예 | TypeId. `.rocksids.json`과 같은 32자리 소문자 16진(모두 `0`은 안 된다). 모든 schema에서 중복 불가(FieldId·FunctionId와도) |
| 타입 | `kind` | 예 | `object`(엔진 객체 — Actor·Component·Service·WidgetController 계열), `asset`(에셋 타입), `struct`(native 값 struct), `enum`, `interface`(CU9) |
| 타입 | `base` | 아니오 | 기반 타입 이름. `object`·`asset`·`interface`·`struct`만 쓴다. `struct`의 기반은 `struct`이고 필드만 물려받는다(struct 사이 변환·대입은 없다 — EI1a, C++ 리플렉션 struct 상속 B9k) |
| 타입 | `scriptExtensible` | 아니오 | bool(기본 false). Sparks class가 상속할 수 있는지. `object`·`asset`만 |
| 타입 | `worldAccess` | 아니오 | bool(기본 false). 이 타입의 객체가 World 안에만 있는지. 이 타입과 파생에서 온 Sparks class는 문맥 이름 `World`·`Session`·`Time`을 쓴다(§3.9). `object`만 |
| 타입 | `hiddenNames` | 아니오 | 이름 문자열 배열. Sparks에 보이지 않지만 이 타입을 상속한 class의 필드·이벤트가 쓸 수 없는 이름이다(대소문자 무시 — S0310, [SparksBinding](../SparksBinding.ko.md) 13절). `object`·`asset`만. ASCII 영문자로 시작하는 영문자·숫자이고 중복과 노출 필드·이벤트와의 겹침은 S1120이다. host 정의 schema에는 쓰지 않는다 |
| 타입 | `constructible` | 아니오 | bool(기본 true). 이름 지정 인자로 생성할 수 있는지. `struct`만 |
| 타입 | `fields` | 아니오 | 필드 객체 배열. `object`·`asset`·`struct`만 |
| 타입 | `functions` | 아니오 | 함수 객체 배열. `enum` 밖 |
| 타입 | `events` | 아니오 | 이벤트 객체 배열. `object`만 |
| 타입 | `held` | 아니오 | bool(기본 false). 이 타입의 값이 유지 자원인지(§3.14, LC3c). `object`만 |
| 타입 | `interfaces` | 아니오 | 구현한 interface 이름 배열(CU9 — [Interface 리플렉션](../InterfaceReflection.ko.md) 10절). `object`·`asset`만. 이름은 interface 타입이어야 하고 중복·자기 이름은 S1120이다. 기반 타입(`base`)과 나열한 interface의 `base` 사슬로 닿는 interface는 다시 쓰지 않는다(생성기의 최소 집합) |
| 타입 | `scriptImplementable` | 아니오 | bool(기본 true). Sparks class가 이 interface를 구현할 수 있는지(엔진 `NativeOnly` interface는 false — 구현하면 S0322). `interface`만 |
| 타입 | `cases` | `enum`이면 예 | case 이름 문자열 배열(선언 순서, 하나 이상, 중복 불가, 영문 대문자로 시작). `enum`만 |
| 필드 | `name` | 예 | §10.3 변환을 마친 스크립트 이름(영문 대문자로 시작) |
| 필드 | `id` | `computed`가 아니면 예 | FieldId |
| 필드 | `type` | 예 | 타입 표기(아래) |
| 필드 | `access` | 아니오 | `"read"`(기본) 또는 `"readWrite"`. 엔진 객체 필드의 `readWrite`는 `ScriptWritable`이고, struct 필드의 `readWrite`는 대입할 수 있는 경로(§4.4)로 쓸 수 있다는 뜻이다 |
| 필드 | `computed` | 아니오 | bool(기본 false). getter·setter로 만든 계산 속성(§10.2). `object`·`asset` 타입만 |
| 필드 | `getter` | `computed`면 예 | getter 함수의 FunctionId(계산 속성만 — 실행 host가 `GETF`에서 부른다, SparksBinding B34) |
| 필드 | `setter` | `computed`이고 `access`가 `readWrite`면 예 | setter 함수의 FunctionId(그 밖에는 쓸 수 없다 — `SETF`에서 부른다) |
| 필드 | `changed` | 아니오 | bool(기본 false). `X.Changed`를 받을 수 있는지(CU5) |
| 함수 | `name` | 예 | 스크립트 이름(영문 대문자로 시작, `TryX` → `X` 변환을 마친 것) |
| 함수 | `id` | 예 | FunctionId |
| 함수 | `static` | 아니오 | bool(기본 false). 타입 이름으로 부르는 함수 |
| 함수 | `async` | 아니오 | bool(기본 false). `await`로 부르는 함수 |
| 함수 | `overridable` | 아니오 | bool(기본 false). Sparks class가 `override fn`으로 재정의할 수 있는 가상 함수인지(LC2b). `object`·`asset` 타입의 `static`이 아닌 함수만 |
| 함수 | `abstract` | 아니오 | bool(기본 false, `overridable`과 함께만). C++ 본문이 없는 순수 가상 함수다. 그 타입을 바로 기반으로 둔 Sparks class는 재정의해야 하고(S0328), `base.F(...)`로 부를 수 없다(S0327) |
| 함수 | `const` | 아니오 | bool(기본 false, `overridable`과 함께만). C++ const 가상 함수다. 재정의는 const 재정의 문맥이고, `pure`·`oneShot`이 아니면 호출은 엔진 호출 대신 const 엔진 호출 효과다(§3.13) |
| 함수 | `interface` | 아니오 | 이름(`overridable`과 함께만). C++이 엔진 interface 함수를 이 타입에서 구현했다는 표지다(IR-D14). `id`는 그 interface 함수의 ID이고, 이 타입을 기반으로 둔 class는 그 interface를 base 목록에 다시 쓸 수 없다(S0329) |
| 함수 | `typeParameters` | 아니오 | `{ "name": 영문 대문자 하나로 시작하는 이름, "constraint": 기반 타입 이름(생략 가능) }` 배열(`Find<T: Component>` 꼴) |
| 함수 | `parameters` | 아니오 | `{ "name": lowerCamel 이름(키워드 아님), "type": 타입 표기, "perSecond": bool(기본 false) }` 배열. 이름 중복 불가 |
| 함수 | `returns` | 아니오 | 반환 타입 표기. 없으면 `void` |
| 함수 | `effects` | 아니오 | 효과 문자열 배열(`spawn`·`acquire`·`readiness`·`io`·`wallClock`, 중복 불가 — §3.13, LC3b) |
| 함수 | `pure` | 아니오 | bool(기본 false). 관찰 가능한 상태를 바꾸지 않는 함수(§3.13) |
| 함수 | `oneShot` | 아니오 | bool(기본 false). handle 없는 일회성 효과(§3.13·§7.1) |
| 함수 | `deferred` | 아니오 | bool(기본 false). 요청이 현재 스크립트 단계 끝에 적용된다(§4.3 — `RequestDestroy`·`SetEnabled`). 표지이며 컴파일러 검사는 없다. `pure`와 함께 쓸 수 없다 |
| 이벤트 | `name` | 예 | 이벤트 이름(영문 대문자로 시작) |
| 이벤트 | `id` | 예 | FieldId(`FieldKind::Event`) |
| 이벤트 | `parameters` | 아니오 | `{ "name": lowerCamel 이름(키워드 아님), "type": 타입 표기 }` 배열. 이름 중복 불가 |
| 이벤트 | `publisher` | 아니오 | `"server"`·`"owner"`·`"all"`(기본) |

- **이름(LC2b):** 타입 이름은 언어 소유 이름(내장 타입·prelude 타입·prelude 값 — §3.9 표)일 수 없다(S1120 — 그 파일을 쓰지 않는다). 타입 표기·`base`·`constraint`의 이름 해석과 그 오류는 §3.9 "타입 표기 해석"이다.
- **타입 표기:** §3.6 `Type`과 같은 문자열의 정규형이다(`int32`, `Actor?`, `Array<Actor>`, `Map<string, int32>`, `Result<void>`, `Soft<SoundSource>`, 타입 매개변수 `T?`). 소스 타입 표기와 같이 타입 인자 안에는 `?`를 쓸 수 없다(§4.2 — `Array<Actor?>`는 S1120, EI1a). 문법은 `표기 = 이름 {"." 이름} ["<" 표기 {", " 표기} ">"] ["?"]`이고 공백은 쉼표 뒤 한 칸만 쓴다(생성기 출력이 하나로 정해지게). 이름은 ASCII 영문자로 시작하는 영문자·숫자이며 키워드(§3.1)일 수 없고, 꺾쇠 중첩은 §8.1 구문 깊이 상한(128)까지다. schema reader는 표기의 문법만 검사하고(S1120), 이름이 가리키는 타입(같은·의존 패키지의 타입, prelude 타입, 내장 타입, 그 함수의 타입 매개변수)은 이름 해석(LC2b)이 검사한다.
- 한 타입 안의 필드·함수·이벤트 이름은 한 이름 공간이다(§3.1). 중복은 메타 컴파일러가 막지만 reader도 S1120으로 거부한다(손으로 쓴 schema·손상된 파일 방어).
- 타입의 `kind`가 허용하지 않는 key(표의 "만" 조건)는 S1120 하나만 내고 그 값은 검사하지 않는다(진단이 겹치지 않게). `kind`가 없거나 틀리면 어느 key도 거부하지 않고 모든 값을 검사한다(`cases`가 하나 이상이어야 한다는 규칙은 `enum`일 때만).
- 한 파일 안의 중복(타입 이름, 한 타입의 멤버 이름, 매개변수·타입 매개변수 이름, enum case, ID)은 원문에서 뒤에 나온 것마다 하나씩 낸다(세 번 나오면 둘).
- 한 컴파일의 schema 파일들은 패키지 하나의 타입 이름 공간과 ID 공간을 함께 쓰고, C++ 모듈 하나에 생성 파일 하나와 host 정의 파일(아래) 하나까지다. 파일을 더한 순서로 훑으며 앞서 받아들인 파일하고만 비교한다(이미 거부한 파일과 겹치는 것은 문제 삼지 않는다). 겹치는 타입 이름(그 `name` 값)·ID(그 `id` 값)·`module` 값(그 값)마다 S1120을 내고 그 파일을 쓰지 않는다. 형식 오류가 있는 파일과 원문 검사가 막은 파일(S0101·S0103)도 쓰지 않는다.

**host 정의 파일(`<모듈>.sparkbind.json5` — ScriptRuntime 53장, 2026-12-24).** 실행 host가 C++ 함수 없이 정의하는 함수·이벤트·유지 자원·enum(`World.Spawn`, `World.Audio.PlayAt`, `LoopHandle`, `Error` 등)은 메타 컴파일러가 모른다. 그래서 그것을 정의하는 모듈이 `<모듈>.Build.cs` 옆에 사람이 고치는 선언 파일을 둔다. 형식은 위 표에 최상위 `hostDefined: true`를 더한 JSON5다. 다른 모듈의 타입에 멤버를 더하는 항목은 `name`·`id`·`kind` 대신 `extends: "<타입 이름>"`을 쓰고 `functions`·`events`만 가진다. 빌드는 이 파일을 생성 schema와 같은 폴더에 옮기고, 컴파일러·CLI·언어 서버는 두 확장자를 함께 읽는다.

### 10.3 이름·노출과 API 규칙

- 타입 이름은 타입 도구 이름(`Name =` 지정값, 없으면 한정하지 않은 C++ 이름 — `rocks::Actor` → `Actor`)이고, 함수 이름은 함수 도구 이름(`ROCKS_FUNCTION(Name = …)`, 없으면 C++ 이름 — EI1b, 런타임 조회와 같은 이름)다. 리플렉션 필드(이벤트 필드 포함 — 이벤트는 `ScriptAssignable`, SparksBinding B22)는 도구 이름(`Name =` 지정값, 없으면 C++ 이름에서 끝의 `_`를 뗀 것)의 첫 글자를 대문자로 바꿔 노출하며(SD2), 그 밖의 `_`를 포함한 이름은 `ScriptName`으로 지정해야 한다. `ScriptName`은 도구 이름 위에 덮는 스크립트 전용 이름이다.
- `Result`를 돌려주는 C++ 함수 `TryX`는 Sparks에서 자동으로 `X`로 노출한다(SD44). 변환한 이름이 다른 멤버와 겹치면 메타 컴파일 오류이며 `ScriptName`을 요구한다. 엔진 수명 hook 이름과 겹치는 C++ 함수(`Actor::Destroy` 등)는 `ScriptName`(예: `RequestDestroy`)으로 노출한다.
- 메타 컴파일러는 타입별로 기반 체인을 포함한 최종 Sparks 이름을 계산한다. 이름이 중복되거나 예약 이름(부록 A)·hook 이름(컴파일러 `HookForMemberName`과 같은 집합 — hook, `On` + hook, Unity 별칭)과 같으면 메타 컴파일 오류이며 `ScriptName`을 요구한다(메타 컴파일러가 읽는 이름 표는 컴파일러 목록과 시험으로 대조한다 — SparksBinding B6). 스크립트에 노출하는 함수의 C++ 오버로드도 서로 다른 `ScriptName`이 없으면 메타 컴파일 오류다.
- C++ 수명 가상 함수(`On*`·`OnRegister`·`OnUnregister`)는 노출하지 않는다. 쓰기 가능한 속성이 있으면 같은 값을 쓰는 `SetX` 함수는 노출하지 않는다.
- **스크립트용 API 규칙:**
  - 이동 API는 초당 값을 받고 dt는 엔진이 적용한다. binding이 초당 값 인자를 표시하며 그 인자 식에 `dt`·`Time.Delta`를 곱하면 오류다.
  - 화면 표시 문자열은 `Text`만 받는다. 등록된 이름(socket·애니메이션 slot·태그·에셋)을 받는 인자는 검증 타입을 사용한다.
  - 유지 자원을 반환하는 API는 `Start*`, handle을 반환하지 않는 재생(일회성 효과와 `await`하는 재생)은 `Play*`로 이름을 짓고 위치·부착은 인자로 받는다. 로드 요청(`Load`·`LoadAll`)은 이 규칙에서 제외한다. 이름에 `Try` 접두를 쓰지 않는다.
  - 외형 전용 API는 전용 서버에서 효과가 없도록 구현한다.
  - 이벤트는 발행 측을 선언하고 언어 서버가 hover에 표시한다. 클라이언트에서만 실행되는 handler의 `@net` 필드 쓰기는 컴파일 오류다.
- 편집기 버튼은 `@editorButton fn`(full), 치트 명령은 `@cheat fn`(full, CheatSet 대응 — 출시 빌드 제외, 권한 `Authority`, 이름 변환은 CVar 14.3절 규칙)으로 표시한다(SD44). EditorWorld 객체에는 편집기 문맥 함수만 Undo transaction 안에서 호출한다.
- VM 진입은 Game lane에서만 허용하며 모든 빌드에서 같은 검사를 수행한다.
- **CU9(규격 확정):** TypeInfo에 `Interfaces: Span<const InterfaceImpl>`를 두고 `InterfaceImpl{ TypeId Interface; Span<const FunctionId> Slots; }`로 구현한 interface와 slot 표를 기록한다. slot 순서는 interface 선언 순서이고 호환을 위해 메서드 추가는 끝에만 허용한다. 호출은 (interface TypeId → slot 번호) 조회 1회로 dispatch하며 스크립트·C++ 모두 이 표를 쓴다. C++ interface는 `ROCKS_INTERFACE` 선언과 구현 클래스의 base 목록(리플렉션 데이터 base 하나 뒤 interface base 여럿 — UiToolkit 7.3 (f))으로 등록하고 메타 컴파일러가 누락 구현을 오류로 낸다(생성 `static_assert` — [Interface 리플렉션](../InterfaceReflection.ko.md) IR-D10). 항목에는 interface 하위 객체의 this-offset과 flag도 있다(IR-D4). Sparks interface는 컴파일러가 같은 표를 `.sparkc`에 기록한다. UI 툴킷 CU1–CU8과 같은 리플렉션 확장 묶음이다. 엔진 객체 타입은 schema `interfaces`(§10.2)로 구현 interface를 알리고, 그 객체는 구현 interface와 조상 interface 변수에 대입·인자 전달·`as?`할 수 있다(기반 엔진 클래스가 구현한 interface 포함 — [Interface 리플렉션](../InterfaceReflection.ko.md) 10절). `scriptImplementable: false` interface(엔진 `NativeOnly`)는 Sparks class가 구현할 수 없다(S0322). Sparks interface에는 base 목록이 없다(InterfaceDecl 문법) — 엔진 interface를 상속하는 Sparks interface는 없다.

### 10.4 엔진 서비스 연동

| 서비스 | Sparks 형태 | 엔진 쪽 계약 |
|---|---|---|
| 로그(SD36) | `Log.Info/Warning/Error/Debug("Opened by ${actor.Name}")`. `Fatal`·`Trace` 레벨은 스크립트에 주지 않는다 | 카테고리는 `Script.<manifest logCategory>`(LoggingSystem 6.2 문법). 컴파일러가 `${expr}`을 이름 있는 자리 `{Name}`(식의 마지막 멤버 이름, 중복이면 오류)으로 낮추므로 템플릿 해시(EventId)가 컴파일 시 정해지고 반복 집계·rate limit(LG13)이 동작한다. VM은 실행 조각마다 `LogContextScope`(모듈·함수·instance·Actor id)를 쌓는다. 호출 위치별 초당 10회 상한(§8.4) |
| CVar·설정 | 읽기: `let dist = CVar("game.door.speed")` → `CVarRef<float>`, `.Value`. 런타임 이름 조회는 `CVars.Find<T>(s)`. 설정 struct는 `Settings.Get<GameplaySettings>()` | 값은 World 범위 snapshot이며 Sync 지점에서만 바뀐다. 쓰기는 `@cheat`·`@editorButton` 문맥에서만 Code 층으로 권한 재검사 후 한다. 스크립트 정의 CVar는 WorldService 파생 class의 `@cvar("이름", Help: "...", Min:, Max:) var` 필드(full — §3.13)로 `RegisterDynamic` 등록하며, 필드 값은 World 범위 값의 거울이라 스크립트에는 읽기 전용이다(ScriptRuntime 21장 25.9절). 변경 알림은 Sync 뒤 입력 batch 단계의 큐 항목(`on CVars.Changed()`) |
| 입력(SD35) | `let JumpAction = Action("Gameplay.Jump")`, `on JumpAction.Started/Triggered/Ongoing/Completed/Cancelled()`, `JumpAction.Value` | 입력 상세안 21.2절 phase 어휘를 그대로 쓴다. 별칭(`Pressed`)은 두지 않는다. focus 손실·context 전환은 `Cancelled`로 온다 |
| 물리 | `on CollisionEnter(other: Actor, hit: HitResult)`, `HitResult`의 `ImpactPoint`·`ImpactNormal`·`Normal`·`Distance`(cm), 질의 `World.Physics.Raycast(from, to, channel: CollisionChannel): TraceHit?`(`TraceHit`은 `Hit: HitResult`·`HitActor: Actor?`·`HitComponent: PrimitiveComponent?` — ScriptRuntime 27장 31절), `World.Physics.OverlapSphere(center, radius, channel, max): Array<Actor>` | `HitResult`는 PhysicsJoltAdapter 5절(UE `FHitResult`와 같은 법선 의미). 접촉 이벤트의 법선 방향은 어댑터 J11 확정 전까지 미정. closure가 없으므로 질의는 결과 배열형이며 Tick 문맥에서 허용하고 최대 결과 수 `max`는 필수 인자다. `AddImpulse`의 속도 변화 판(UE `bVelChange`)은 `AddVelocityChange`로 따로 노출한다 |
| UI | `class X : WidgetController`, `Widget.이름` 경로, `on Widget.Ok.Clicked()` | UiToolkit 5.4절의 초기화·사전 구성·구성·해체·풀 반환이 각각 Awake·Validate·Enable·Disable·Destroy에 대응한다. WidgetPool의 비활성 항목은 Enable·Disable을 받지 않는다. Screen push/pop은 유지 자원(`World.Ui.StartScreen(...)`)이다. UI binding 변환 함수는 `@pure fn`(full)이다 |
| 커브 | `@edit var Falloff: TangentCurve;`, `Falloff.Eval(t)` | native 값 struct(§4.2), CurveData 14절. 회전 성분은 도(X = Roll) |
| 시계 | `Time.Delta` 등(부록 B), `Delay(s, Clock.Game\|Clock.UI)` | 엔진 `GameClock`(UI 시계는 그 unscaled 시간 — ScriptRuntime 22장 26.2절 e-D5) |
