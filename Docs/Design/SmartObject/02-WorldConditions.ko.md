# Smart Object — 2. World condition

[목차](README.ko.md)

## 2. SMO1 — WorldConditions

"태그가 맞고, (낮이거나 불이 켜져 있으면)" 같은 조건 식을 데이터로 두고 싸게 평가한다. 조건의 답이 바뀔 때만 다시 계산할 수 있다.

UE 5.8 원본: `WC/Public/WorldConditionBase.h`·`WorldConditionQuery.h`·`WorldConditionContext.h`·`WorldConditionSchema.h`·`WorldConditionTypes.h`와 그 `Private` 구현.

### 2.1 저장

`WorldConditionQuery`(`ROCKS_STRUCT`)는 `ObjectRefArray<WorldCondition> conditions` 하나다. 조건 `WorldCondition`은 추상 `ROCKS_CLASS`(`Object` 파생)이고 에셋 하위 객체다. 식에서의 자리는 StateTree 조건처럼 조건 객체가 가진다:

| 필드 | 뜻 |
|---|---|
| `conditionOperator` | `And`(기본)·`Or` |
| `expressionDepth` | 괄호 깊이 0–4 |
| `invert` | 답을 뒤집는다 |

- 첫 조건의 operator는 읽지 않는다.
- 깊이는 앞 조건과 이 조건 사이가 몇 겹의 괄호 안인지다. 첫 조건의 깊이는 읽지 않는다. 예: 깊이 (–), 0, 1과 operator (–), And, Or는 `A && (B || C)`다. 깊이 (–), 1, 0이면 `(A && B) || C`다.
- 조건은 `CreateRuntimeCondition(WorldConditionBuildContext&)`로 실행 객체 `WorldRuntimeCondition`을 만든다. 상태가 있는 조건은 `WorldRuntimeConditionWithState<T>`에서 파생한다.
- 식을 필드로 둘 수 있는 곳은 객체다. 식을 여럿 두는 에셋은 식마다 하위 객체를 둔다(SMOD11).

### 2.2 문맥 스키마

`WorldConditionSchema`(추상 `ROCKS_CLASS`)는 문맥 data 서술 목록과 받는 조건 클래스를 정한다.

| 함수 | 뜻 |
|---|---|
| `ContextDataDescs()` | `{이름, TypeId, WorldConditionContextType}` 목록. 종류는 `Dynamic`(평가할 때만 있다)·`Persistent`(활성화부터 비활성화까지 같은 값이다) |
| `IsConditionAllowed(const TypeLease&)` | 받는 조건 클래스인지. 기본은 거짓이다 |

서술은 `WorldConditionContextLayout::Make(types, schema, owner, allocator)`로 불변 사본을 만들어 쓴다. 같은 스키마의 식들이 하나를 같이 쓰므로 문맥 하나로 객체와 자리의 식을 모두 평가한다. 빈 이름, 겹친 이름, 등록되지 않은 형식은 Error 뒤 `InvalidArgument`, 32개 초과는 `CapacityExceeded`다.

조건은 만들 때 `context.FindData(이름, TypeId)`로 `WorldConditionDataRef`(번호)를 받는다. 없으면 빈 번호다. `RequireData`는 없을 때 Error 뒤 `NotFound`다. 형식은 클래스면 파생까지, struct면 같은 것만 맞는다.

### 2.3 만들기

`BuildWorldConditionTemplate(ObjectRegistry&, access, const WorldConditionQuery&, const WorldConditionSchema&, layout, owner, Allocator&)` → `Result<SharedPtr<const WorldConditionTemplate>>`.

1. 조건이 없으면 빈 template이다. 늘 참이다.
2. 빈 참조, 스키마가 받지 않는 클래스, 깊이 4 초과는 Error 뒤 `InvalidArgument`다. 조건마다 알리고, 모두 본 뒤 첫 오류를 돌려준다. UE는 받지 않는 조건을 Warning 뒤 뺀다. 조건이 빠지면 뜻이 반대로 바뀔 수 있어 Rocks는 만들기를 거부한다.
3. 조건마다 실행 객체를 만들고 번호·operator·invert·다음 조건의 깊이를 template에 둔다.
4. 조건마다 상태 크기와 정렬(`StateSize`·`StateAlignment`)로 자리를 잡는다. behavior tree의 node memory와 같은 방식이다.
5. 조건 수 상한은 255다. 넘으면 `CapacityExceeded`다.

진단은 `World conditions ({Owner})`로 시작한다. Owner는 부르는 쪽이 준 에셋 이름이다.

### 2.4 문맥 값

`WorldConditionContext(ObjectRegistry&, access, layout)`에 값을 이름이나 번호로 넣는다. 다른 layout으로 만든 식에 넘기면 Error 뒤 거짓이다(조건이 없는 식은 문맥을 보지 않는다).

- struct 값은 `{TypeId, const void*}`를 빌린다. 객체 값은 `ObjectHandle`이다.
- 서비스는 `context.SetService<T>(T&)`와 `FindService<T>()`다. 열쇠는 `TypeKeyOf<T>()`다. World·`SmartObjectSubsystem`처럼 리플렉션하지 않는 것을 이 길로 준다(UE는 subsystem 객체를 문맥 data로 준다). 서비스는 4개까지다. 넣는 모듈과 찾는 모듈이 다르면 그 형식이 `ROCKS_DECLARE_NATIVE_TYPE_KEY`를 가져야 한다. 없으면 Modular 빌드에서 열쇠가 모듈마다 다르다. `World`의 선언은 SMO4에서 더한다.
- 형식이 서술과 다르면 넣지 않고 거짓이다.

### 2.5 상태와 평가

`WorldConditionState`가 template 하나의 상태(조건별 캐시와 조건 상태 memory)를 가진다.

| 함수 | 동작 |
|---|---|
| `Initialize(SharedPtr<const WorldConditionTemplate>)` | memory를 잡고 조건 상태를 만든다. 앞 상태는 버린다. 활성이면 Error 뒤 `Busy`다 |
| `Activate(context)` | 조건마다 `Activate`. 이미 활성이면 참. 하나라도 실패하면 앞에서 성공한 것만 거꾸로 `Deactivate`하고 거짓이다. 상태는 남아 다시 부를 수 있다(SMOD5) |
| `IsTrue(context)` | 식의 답. 활성이 아니면 Error 뒤 거짓. 빈 식은 활성 여부와 관계없이 참 |
| `Deactivate(context)` | 활성인 조건을 거꾸로 `Deactivate`하고 캐시를 지운다 |

조건의 콜백 안에서 같은 상태의 함수를 부르면 Error 뒤 아무것도 하지 않는다(거짓, `Initialize`는 `Busy`).

- 콜백이 상태를 없애도 안전하다. 활성화하던 중이면 활성화한 조건을 거꾸로 비활성화하고 거짓이다. 비활성화하던 중이면 남은 조건까지 비활성화한다. 평가하던 중이면 활성인 채 없앤 것이므로 Error다.
- 콜백이 같은 문맥으로 다른 상태를 평가해도 된다. 문맥은 부르고 있는 조건을 기억했다가 되돌린다.

`IsTrue`의 순서(UE `FWorldConditionContext::IsTrue`):

1. 식 전체의 캐시가 있으면 그 값이다.
2. 결과·operator 칸을 여섯 개(깊이 0–4와 하나 더) 둔다. operator 칸은 모두 `Copy`로 시작한다. 깊이 4에서 답을 다섯째 칸 뒤에 놓으므로 여섯이 필요하다. UE는 다섯 칸이라 깊이 4에서 넘친다. 조건마다:
   - `operators[depth] = 조건의 operator`(첫 조건은 `Copy`), `depth = max(depth, 다음 깊이)`.
   - 조건의 캐시가 있으면 그 값, 없으면 평가하고 invert를 적용한다. 평가가 "캐시해도 됨"이면 남긴다.
   - `results[depth + 1]`에 두고, 다음 깊이까지 한 칸씩 접는다. 접은 칸의 operator는 `Copy`로 되돌린다.
3. 모든 조건이 캐시해도 되면 식 전체의 답도 남긴다.

UE는 이번에 캐시에서 읽은 조건을 `bAllConditionsCanBeCached`에 넣지 않는다. 캐시에 있다는 것이 곧 캐시해도 된다는 뜻이므로 결과는 같다.

접기는 `Copy`면 오른쪽 값, `And`·`Or`면 두 값의 논리 연산이다. 조건은 모두 평가한다(UE와 같다). 짧은 평가를 하지 않으므로 조건의 평가는 부작용이 없어야 한다.

### 2.6 결과 무효화

조건은 활성화할 때 `context.MakeInvalidator()`로 `WorldConditionInvalidator`를 받아 event 구독에 넘긴다. `Invalidate()`는 그 조건의 캐시와 식 전체의 캐시를 지운다.

- invalidator는 상태를 약하게 가리킨다. 상태가 없어진 뒤 부르면 Warning 뒤 아무것도 하지 않는다. 구독을 풀지 않았다는 뜻이다.
- 평가하는 동안 무효화가 오면 그 답은 캐시하지 않는다. 조건과 식마다 무효화 번호를 두고 평가 앞뒤를 견준다. UE는 옛 답으로 캐시를 덮는다.
- 상태를 옮겨도 유효하다. memory는 힙에 있다.

### 2.7 시험

- 접기: 깊이 0–4의 And·Or 조합을 이름 붙인 식과 견준다. 조건 3개까지는 모든 조합(operator·invert·깊이·값)을 괄호를 직접 계산한 기준 함수와 견준다.
- 캐시: 캐시해도 되는 조건은 두 번째 평가에서 부르지 않는다. 섞이면 캐시할 수 없는 것만 다시 부른다. 무효화 뒤에는 그 조건만 다시 부른다. 평가하는 동안 무효화하면 조건과 식 모두 다음에 다시 부른다.
- 활성화 실패: 둘째가 실패하면 첫째만 비활성화한다. 그동안 거짓이다. 다음에 성공하면 참이 될 수 있다.
- 만들기: 빈 식, 빈 참조, 받지 않는 클래스, 깊이 5, 조건 256개, 할당 실패 주입.
- 문맥: 형식이 틀린 값, 파생 클래스 값, 없는 서비스.
- 콜백 안에서 같은 상태 부르기, 다른 layout의 문맥.
- 상태가 없어진 뒤 무효화, 활성인 채 파괴(Error 뒤 비활성화 없이 memory만 푼다).
