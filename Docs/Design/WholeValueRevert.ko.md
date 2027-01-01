# 값 통째 되돌리기 (B9n7·B9n8)

기준일: 2027-01-01, 개정 3(B9n7 구현 — 3.7절과 4절을 코드에 맞춤). B9n7은 구현했고 네이티브 빌드와 시험 실행은 아직이다. B9n8은 구현 전이다. 개정 2(2026-12-31)는 교차 검증 셋을 반영했다(7절).

배열·정적 배열·Set·Map·InstancedStruct·PropertyBag을 기준 값(클래스 기본값, 프리팹 원형 값)으로 되돌리는 방법을 정한다. 리플렉션 보강 [28.6절](ReflectionExtensions.ko.md)의 B9n5·B9n6 다음 단계다. 되돌리기 계획의 바깥 규칙(경로, 참조 풀기, setter)은 [Prefab 13.8.2절](Prefab/10-Pf4Override.ko.md)이 정한 그대로다.

## 1. 문제

이 절은 B9n7 전의 동작이다. 되돌리기는 기준 값을 원소마다 경로 연산으로 펼쳤다. 펼칠 수 있는 원소는 단일 값뿐이라 아래 값은 `Unsupported`로 거부한다.

| 값 | `PlanRevertTo`(인스펙터, 프리팹 되돌리기, 제자리 갱신) | `PlanRevert`(`asset-set`의 reset, 클래스 기본값 편집) |
|---|---|---|
| 단일 값 원소 배열·Set·Map | 됨 | 거부 |
| struct 원소 배열, struct 값 Map | 거부 | 거부 |
| 정적 배열 | 거부 | 거부 |
| InstancedStruct·PropertyBag·weak 참조 원소 | 거부 | 거부 |
| 비지 않은 InstancedStruct | 거부 | 해당 없음(클래스 기본값은 늘 비어 있다) |
| 비지 않은 PropertyBag | 위의 거부하는 멤버가 없으면 됨(B9n5) | 해당 없음(늘 비어 있다) |
| Registry 컨테이너, 강한 참조를 담은 정적 배열 | 거부 | 거부 |

- 인스펙터의 되돌리기 화살표를 눌러도 값이 그대로이고 로그에 Warning만 남는다. 사용자는 까닭을 알 수 없다.
- 프리팹 제자리 갱신은 이런 값이 하나라도 바뀌면 인스턴스를 다시 spawn한다.
- UE 5.8은 종류를 가리지 않는다. `FPropertyValueImpl::ResetToDefault`(PropertyHandleImpl.cpp 1157행)가 기본값 전체를 글자로 만들어 `ImportText`로 넣고, 배열은 비운 뒤 다시 채운다(`FArrayProperty::ImportTextInnerItem`, PropertyArray.cpp 1152행).

## 2. 결정

**기준 payload를 분리한 상자에 통째로 decode한다.** 원소마다 연산을 만들지 않는다.

payload는 저장 형식 그대로이고, 필드 codec은 이미 모든 종류를 읽는다. 선례가 둘 있다. `LoadStructRecord`는 객체를 만들지 않는 트랜잭션으로 분리된 struct 값에 decode한다. `ApplyPartialRecord`는 참조를 콜백으로 풀고 InstancedStruct까지 읽는다. 되돌리기는 두 방식을 합쳐 필드 값 하나(`DetachedValue`)에 쓴다.

버린 대안:

- **펼치기를 struct 원소까지 넓히기.** 중간 단계에 원소 번호와 key 선택자가 필요하고(지금 연산은 끝 단계에 key 하나만 가진다), 연산 하나가 경로 단계 17개를 담아 원소 1만 개 × 멤버 10개면 연산이 10만 개다. 종류마다 만들기·비우기 연산도 더해야 한다.
- **계획할 때 decode한 값을 연산에 담고 객체마다 복사하기.** 강한 참조를 담은 값은 복사할 수 없어 B9n8에 맞지 않는다.

### 2.1 단계 나눔

| 단계 | 내용 |
|---|---|
| B9n7 | 상자에 담을 수 있는 모든 값을 통째로 되돌린다: struct 원소 배열(안쪽 struct·컨테이너 포함), struct 값 Map, 정적 배열, InstancedStruct·PropertyBag·weak 참조 원소, 비지 않은 InstancedStruct. `PlanRevert`의 컨테이너 거부도 없앤다. 인스펙터가 실패를 알린다 |
| B9n8 | 상자에 담을 수 없는 값: Registry 컨테이너(`ObjectRefArray`·`StructRefArray`·`ObjectRefMap`)와 강한 참조를 담은 정적 배열. 강한 참조 간선을 함께 바꿔야 한다(5절) |

비지 않은 InstancedStruct와 InstancedStruct·weak 원소는 처음에 B9n8로 잡았으나 B9n7로 옮긴다. codec이 이미 다룬다.

## 3. 규칙

### 3.1 어떤 값을 통째로 decode하나

계획(`RevertEmitter::Value`)은 필드 종류로 가른다.

- 단일 값, bitfield, `Optional<단일 값>`: 지금처럼 `Write` 하나다.
- struct, `Optional<struct>`: 지금처럼 멤버마다 내려간다. ReadOnly 멤버 거부와 강한 참조 멤버 쓰기가 그대로다.
- Array, StaticArray, Set, Map, InstancedStruct, PropertyBag: 새 연산 `DecodeValue` 하나다. 비어 있어도 같다.
- key 하나 되돌리기(`Key`): 지금 그대로다(`EraseKey`, `InsertKey`, `Write`). 프리팹에서 struct 값 Map은 key 단위가 아니라 필드 통째 단위이므로 struct 값 key는 오지 않는다.

`Optional<struct>`의 연산은 상자 하나로 묶는다(`boxSteps`를 Optional 자리에 둔다). 지금은 hook이 있을 때만 묶는다. 묶지 않으면 "값 만들기"만 게시되고 뒤의 배열 decode가 실패했을 때 반쯤 채운 값이 남는다. 강한 참조를 담아 상자에 넣을 수 없는 `Optional<struct>`는 지금처럼 연산마다 쓴다.

통째 재생 연산 `Clear`, `InsertElement`, `ClearInstanced`, `ClearPropertyBag`, `SetPropertyBagDescs`는 지운다. 같은 일을 하는 길을 둘 두지 않는다. `InsertKey`는 key 하나 되돌리기만 쓴다. 검사 모드(`CheckEditDefaults`)는 컨테이너와 내용에 아무 연산도 내지 않는다. 검사는 `Write` 연산만 본다.

### 3.2 연산의 내용

`DecodeValue` 연산은 경로와 아래 둘을 가진다.

- 기준 payload의 사본과 wire 종류. 계획은 기준 Record보다 오래 살 수 있으므로 복사한다.
- 계획할 때 푼 참조 목록(방문 순서, 저장 번호, weak 여부, handle).

연산은 적용해도 바뀌지 않는다. `EditRevertToClassDefault`는 타입마다 계획 하나를 여러 객체에 쓴다. InstancedStruct lease나 Name처럼 decode 2단계가 소비하는 기록은 적용마다 새로 만든다.

### 3.3 계획할 때

아무것도 쓰기 전에 거부할 수 있는 것은 여기서 거부한다. 단위가 여럿인 되돌리기는 전체가 원자가 아니기 때문이다.

1. **상자에 담을 수 있나.** 원소·값이 강한 참조이거나, 담은 struct의 `ContainsStrongReference` 또는 `ContainsReferenceArray`가 참이면 `Unsupported`다(B9n8). 복사할 수 없는 NATIVE 멤버를 담은 값도 `Unsupported`이고, 이것은 B9n8 뒤에도 남는다.
2. **decode 1단계.** 값 없이 payload 전체를 검증한다. **타입 함수표의 codec**(최상위는 `RuntimeFieldOps::decode`, 멤버는 `RuntimeStructFieldOps::decode`)을 트랜잭션과 대상 없이 부른다. 상자 함수를 쓰지 않으므로 상자에 담을 수 없는 값도 검증할 수 있고, B9n8이 이 단계를 그대로 쓴다. 참조는 `RevertReferenceResolver`로 풀어 기록한다. resolver가 없는데 0이 아닌 번호가 오면 지금처럼 InvalidArgument다.
3. **원소 수 상한.** 그래프 읽기는 필드의 `MaxElements`를 보지 않지만 저장은 넘으면 실패한다. 되돌리기가 보지 않으면 되돌린 객체를 저장할 수 없게 된다. 지금 계약대로 `CapacityExceeded`로 거부한다. codec은 컨테이너마다 `AddElements(count)`를 한 번 부르므로, 되돌리기 문맥이 거기서 지금 필드의 상한과 대조한다(안쪽 컨테이너 포함). 바이트 배열(`Array<uint8>`)은 원소 누계에 세지 않아 `AddElements`를 부르지 않는다. 그래서 읽기 전에 `CheckByteArray(count)`를 따로 부르고 같은 상한과 대조한다.
4. **대상 형식이 없음.** 담긴 struct가 등록되지 않았거나, 묶음 서술의 형식이 없거나, 생성 스레드 밖이라 묶음 배치를 만들 수 없으면 `Unsupported`로 바꾼다(B9n5와 같다). 제자리 갱신은 `Unsupported`일 때만 다시 spawn하고 다른 오류는 갱신을 실패시킨다. 등록되지 않은 `ClassRef`도 `NotFound`를 내므로, 문맥이 InstancedStruct 형식과 묶음 배치를 여는 두 함수에서 실패한 까닭을 기록해 가른다. `ClassRef`의 `NotFound`는 지금처럼 그대로 돌려준다.

decode 정책은 지금 되돌리기와 같은 기본값(모두 Reject)이다.

ReadOnly 필드 자신은 지금처럼 거부한다(최상위 setter 필드는 예외). **통째로 바꾸는 값 안쪽의 ReadOnly 멤버는 막지 않는다.** 원소는 새로 만들어지고 ReadOnly 멤버는 그 초기값을 받는다. staged 객체와 같은 규칙이고 UE도 막지 않는다.

옛 버전 struct Record가 원소로 들어 있으면 codec이 그 struct의 등록 마이그레이션을 부른다. 멤버로 내려가는 struct는 지금처럼 현재 버전만 받는다.

### 3.4 적용할 때

연산마다 이 순서다.

1. 변경 표지(`MutationStamp`)를 읽고 그 자리를 상자에 분리한다(지금 값의 사본).
2. 정적 배열, InstancedStruct, PropertyBag이면 상자를 `ResetToDefault`로 비운다.
3. decode 1단계를 다시 하고(참조는 기록한 handle을 순서대로 준다), 빈 `ConstructionContext`로 2단계를 상자 값에 한다. 트랜잭션은 여기서 닫는다. 게시나 통지 때 열려 있으면 안 된다.
4. 값 트리의 검증 hook을 한 번 부르고 게시 자리를 준비한다.
5. 묶음 게시 구간에서 맞바꾸고 최상위 필드를 한 번 알린다.

- **기본값에서 시작하는 까닭(2)**: 이 세 종류의 codec은 형식이 같으면 지금 값 위에 덧쓴다. 비우지 않으면 payload에 없는 멤버(Transient, 원형을 저장한 뒤 더해진 멤버)에 인스턴스의 옛 값이 남는다. 되돌린 결과가 지금 값에 따라 달라지면 안 된다. 그래서 정적 배열 원소와 InstancedStruct·묶음 내용의 Transient 멤버는 기본값이 된다. 배열 원소도 같다.
- **배열·Set·Map은 비우지 않는 까닭**: codec이 스스로 비우고 채운다. 상자를 새 컨테이너로 바꾸면 복제 배열(`NetArray`·`NetList`)의 원소 ID가 1부터 다시 시작해, 클라이언트가 새 원소를 옛 원소로 여길 수 있다.
- **원자성**: 5 전에 실패하면 그 값은 그대로다. 할당 실패, hook 거부, 분리 뒤의 변경(Busy)이 모두 그렇다. 계획 전체는 전처럼 원자가 아니다.
- **hook 거부**: decode는 struct마다 hook을 부르고 거부를 `CorruptData`로 돌려준다. 되돌리기 문맥에서는 decode 안의 hook을 끄고(문맥 표지) 4에서 한 번 부른다. 오류는 지금처럼 `InvalidArgument`와 사유 `StructValidation`이고, 진짜 byte 손상만 `CorruptData`다. hook 거부는 적용할 때에야 드러난다. 단위가 여럿이면 앞 단위가 쓰인 채 멈출 수 있고, 이 한계는 B9n6과 같다.
- **바깥 상자가 있을 때**: hook struct·`Optional<struct>`·객체 밖 필드·getter 필드(`boxSteps`)와 setter 필드다. 연산이 하나뿐이어도 바깥 상자를 거친다. 상자 자리가 곧 `DecodeValue` 자리면 그 상자에 바로 decode한다. 더 안쪽이면 바깥 상자에서 다시 안쪽 상자로 분리해 decode하고 붙인다. hook은 바깥 상자를 객체에 붙일 때 한 번 부른다.
- **사라진 weak 대상**: 계획과 적용 사이에 죽었거나 파괴가 요청된 대상은 null이다.
- **한도**: 필드 수·원소 수·작업량 한도를 걸지 않는다. 지금 `RevertReadLimits`는 그래프 기본 한도라 레벨 저장 한도보다 작다(필드 2^20 대 2^24, 원소 2^22 대 2^26). 멤버가 10개인 struct라면 약 10만 원소부터 저장은 되는데 되돌리지 못한다. payload는 이미 메모리에 있고 필드와 원소마다 byte가 있어야 하므로 읽는 양은 payload 크기가 막는다. `Optional<struct>`와 Map 값을 여는 기본 16 MiB 한도, `FindChangedFields`의 같은 한도도 함께 고친다. `FindChangedFields`를 두면 인스펙터는 되돌리기 전에 비교에서 실패한다.

### 3.5 상자의 decode 함수

상자를 채우는 분리 끝 지점(`PathCursor::DetachValue`)에 decode 함수와 그 함수표 포인터를 함께 준다.

- 생성 필드·멤버: `DecodeExternalValue<T>`의 본체를 `DecodeDetachedValue<T>`로 떼어 둘이 같이 쓴다. 이 함수에는 PropertyBag 갈래가 없으므로 생성 멤버 codec과 같은 갈래를 더한다.
- 객체 밖 필드와 묶음 배치의 멤버: 그 필드 함수표의 `decodeValue`다. 이 함수는 함수표 자신도 인자로 받으므로 상자가 표 포인터를 쥔다.
- 단일 값, bitfield, struct는 비운다. 통째 decode의 대상이 아니고 불필요한 template 생성도 막는다.
- 상자의 뿌리 값을 다시 분리하는 길(`ErasedExternalArray`·`Map`·`Value`의 상자 진입)은 비운다. 3.4절에서 상자 자리에는 바로 decode하므로 이 길을 쓰지 않는다.

ObjectRuntime 공개 함수는 `DecodeDetached(ConstructionContext&, DetachedValue&, const FieldView&, FieldDecodeContext&)` 하나이고 2단계만 한다. 상자가 비었으면 InvalidArgument, decode 함수가 없으면 Unsupported다.

decode 문맥은 `PartialRecord.cpp`의 `PartialDecodeContext`를 비공개 헤더로 옮겨 같이 쓴다. 옮기면서 세 가지를 바꾼다.

- 1단계가 `ConstructionContext` 없이 돈다. 참조 대상, `ClassRef`, 담긴 struct, 묶음 배치를 Registry와 접근 문맥으로 연다.
- 바깥 RecordReader 없이 필드 payload 하나를 연다. 지금 1단계는 부모가 없으면 struct·목록·값 열기를 InvalidArgument로 거부한다.
- 되돌리기용 표지: 원소 수 상한 검사(3.3-3), 형식 없음의 까닭(3.3-4), decode 안 hook 끄기(3.4).

`ApplyPartialRecord`의 동작은 바뀌지 않는다.

### 3.6 바뀌는지 판정

`RevertWouldChange`(`EditRevertToClassDefault`만 쓴다)는 지금 컨테이너 연산을 무조건 "바뀐다"로 본다. `DecodeValue`가 있는 계획은 객체마다 `FindChangedFields`를 한 번 불러 정한다(`EditRevertToNodeBaseline`과 같은 판정). getter 필드는 늘 바뀐다고 본다. `FindChangedFields`는 메모리 값만 보아 getter 값이 다른 것을 놓친다. `asset-set`은 이 판정을 쓰지 않고 늘 저장하며, 그대로 둔다.

### 3.7 `asset-set`에서 reset과 대입을 함께 줄 때

`--reset=items`와 `items[2].x=1`을 함께 주면 쓰기 전에 InvalidArgument로 거부한다. 코드는 고치지 않는다. 배열 원소의 대입은 override 단위가 배열 필드 통째라, 같은 단위의 reset과 대입을 함께 거부하는 규칙(`UnitsOverlap`)에 이미 걸린다. 개정 2는 이 대입이 검사를 지난다고 잘못 적었다. 시험만 더한다.

### 3.8 프리팹

- **`SoftEntityId`**: 지금은 `Write` 연산의 끝 필드만 보고 원형 Entity를 인스턴스 Entity로 바꾼다. payload 안의 값은 `RewriteWireValueGuids`(ObjectRecord)로 고친다. 크기가 같은 Guid라 제자리에서 바꾸고 InstancedStruct와 PropertyBag 안으로도 내려간다. 바꾸는 규칙은 같다: 살아 있는 Actor 노드면 파생 ID, 지운 노드면 빈 값, 표에 없으면 그대로다. 빠뜨리면 배열 안의 Actor 지정이 조용히 원형 ID로 남는다.
- **수집의 판정**: 배열·Map·InstancedStruct 통째 값은 원형 값 안의 지운 Actor를 같은 규칙으로 비운 뒤 견준다. 그래서 되돌리거나 새로 놓은 값은 지운 Actor를 가리키던 자리가 비어 있어도 override가 아니다.
- **제자리 갱신**: [Prefab 16장](Prefab/16-Pf7bInPlace.ko.md) C3의 "재생하지 못하는 값"은 Registry 컨테이너, 강한 참조를 담은 정적 배열, 복사할 수 없는 NATIVE 멤버를 담은 값, 형식이 등록되지 않은 값만 남는다. 묶음 저장 배열(PackedStructArray)도 제자리에서 갱신된다.

### 3.9 실패를 사용자에게 알리기

인스펙터의 되돌리기가 실패하면 셸 알림을 띄우고 지금의 Warning 로그도 남긴다. 버튼 실패(`NotifyFailedButton`)와 같은 방식이고 `InspectorSource::SetNotifications`로 받은 알림 창구를 쓴다.

- 알리는 경우: `EditCommands::ResetToDefault`가 `Rejected`·`Failed`, 기본값 제공자(`InspectorDefaultsProvider::Reset`)의 실패, 쓸 수 없는 행(읽기 전용, 끌기 중).
- `Conflict`는 알리지 않는다. 새 값을 다시 읽어 보이는 지금 동작이 답이다.
- 제목은 "Could not reset {행 이름} to its default"다. 대상 여럿 가운데 일부가 되돌아갔으면 "Reset {행 이름} on {성공 수} of {전체 수} objects"다.
- 본문은 확실히 아는 까닭만 적는다. `Rejected`는 오류 코드가 없을 수 있어 `CommandIssueName`을 쓴다(읽기 전용과 Busy는 버튼 알림과 같은 문장). `Unsupported`는 "This property does not support resetting its value.", 그 밖은 "Error: {오류 이름}."이다. 같은 오류가 여러 까닭에서 나오므로 까닭을 짐작해 적지 않는다. 문구는 `Loc("키", "원문")`이다.
- 화살표는 숨기지 않는다. 화살표는 "기본값과 다르다"도 뜻하고, 거부할지는 계획해 봐야 안다.

프리팹 되돌리기 메뉴는 아직 없다(Strata). 그 메뉴는 `RevertPrefabOverride`의 실패를 같은 방식으로 알린다.

## 4. 시험 (B9n7)

구현은 `StructArray`와 인스펙터 알림 시험을 먼저 써서 지금 거부되는 것을 확인하고 시작한다.

- ObjectSerialization `ClassDefaultsRevert_WholeValue*`
  - `StructArray`: 원소 수가 늘고 줄 때, 원소 안 struct·배열·Map·문자열·Name·enum, 기준이 빈 배열.
  - `EveryKind`(원소 안 ReadOnly 멤버도 기준 값이 된다): struct 값 Map, 정적 배열(단일 값·struct), InstancedStruct·PropertyBag·weak 참조 원소, 비지 않은 InstancedStruct, Atomic struct와 `Optional<struct>` 안쪽의 배열. 되돌린 뒤 다시 encode한 byte가 기준 payload와 같다.
  - `StartsFromDefault`: 형식이 같은 InstancedStruct·묶음·정적 배열에서 payload에 없는 멤버와 Transient 멤버가 옛 값이 아니라 기본값이다.
  - `KeepsNetIds`: 복제 배열을 되돌려도 새 원소가 전에 쓴 ID를 받지 않는다.
  - `PropertyBags`: 묶음 원소 배열과 struct 배열을 담은 묶음.
  - `IsAtomic`: 할당 실패 지점마다 값이 그대로다. `Optional<struct>`도 반쯤 채워지지 않는다. 분리 뒤 변경(Busy)은 적용 한 번 안에 다른 쓰기를 끼울 자리가 없어 시험하지 않는다.
  - `PlanAllocationFailures`: 계획의 할당 실패 지점마다 OutOfMemory이고 계획이 빈다.
  - `HookRejects`: 배열만 되돌려 hook이 거부하면 InvalidArgument·`StructValidation`이고 값이 그대로다. struct 통째면 된다.
  - `Boxed`: setter 필드·getter 필드의 struct 배열. 통지와 setter 호출은 한 번이다. 객체 밖 필드(최상위 자신과 안쪽)는 `ExternalFieldRevert_StructArrays`이고 host 확정이 한 번이다.
  - `PlanIsReusable`: 계획 하나를 객체 둘에 쓰고 두 번 쓴다(InstancedStruct·Name·weak 참조 포함).
  - `Rejections`: 등록되지 않은 담긴 struct와 ReadOnly 배열은 Unsupported, 잘린 payload는 CorruptData, 바깥·안쪽 `MaxElements` 초과는 CapacityExceeded, resolver 없는 참조 번호는 InvalidArgument. 모두 아무것도 쓰지 않는다. 생성 스레드 밖의 새 묶음 배치는 같은 갈래(문맥이 배치 열기 실패를 기록)라 따로 시험하지 않는다.
  - `ByteArrayLimit`: 바이트 배열의 상한 초과는 필드 자신과 안쪽 멤버 모두 CapacityExceeded이고, 상한까지는 된다.
  - `RejectsStrongReferences`: Registry 컨테이너 셋과 강한 참조를 담은 정적 배열은 Unsupported. `BesideStrongReference`: 강한 참조 멤버 옆의 배열은 된다.
  - `MigratesElements`: 옛 버전 원소가 마이그레이션을 거친다.
  - `ClassDefault`: `PlanRevert`로 배열·Set·Map·정적 배열이 되돌아가고, 기본값과 같으면 바뀌지 않았다고 답한다. getter 필드는 늘 쓴다.
  - `LargeValue`: 그래프 기본 필드 한도를 넘는 배열도 비교하고 되돌린다.
- AssetDatabase `AssetService_ResetContainer`: 컨테이너 reset이 저장된다. reset한 컨테이너 안쪽 대입은 거부하고 파일은 그대로다.
- PrefabEditor
  - `PrefabOverride_RevertStructArray`: 수집 → 되돌리기 → 빈 수집. 원소 안 `SoftEntityId`가 인스턴스 ID가 되고, 지운 Actor를 가리키면 비고, InstancedStruct 안의 값도 바뀐다.
  - `PrefabInPlace_StructArray`: 다시 spawn하지 않고 handle이 그대로다. 00ae67af5b의 `PrefabInPlace_PackedArrayRespawns`는 `PrefabInPlace_PackedArray`로 되돌리고 제자리 갱신을 기대한다.
- EditorBackend `ResetToDefault_TargetsUndoAndRejections`: struct 배열 되돌리기와 undo·redo.
- Inspector `Inspector_ResetFailureIsShown`: 실패에 알림 하나, 거부는 까닭 이름, 일부 성공 문구, Conflict에는 없음.
- 기대를 바꾸는 시험: `ClassDefaultsRevertTests`에서 컨테이너 거부를 단언하는 곳과 지운 연산 종류를 단언하는 곳, `AssetService_SetReset`과 `ResetToDefault_TargetsUndoAndRejections`의 거부.
- 측정: 원소 1만 개 × 멤버 10개 배열의 계획·적용 시간과 메모리를 같은 수의 단일 값 배열(고치기 전과 뒤)과 함께 적는다.

## 5. B9n8 — 강한 참조를 담은 값

UE는 이 값도 되돌리므로 끝까지 해야 한다. 상자는 강한 참조를 담지 못하고, decode 2단계의 참조 쓰기는 그 트랜잭션이 만든 공개 전 객체만 받는다. 그래서 **적용은 B9n7과 같이 쓸 수 없다.** 아래는 방향이고 세부는 착수 때 정한다.

- **그대로 쓰는 것**: payload 사본, 푼 참조 목록, 1단계 검증(3.3-2가 상자와 무관한 까닭), 원소 수 상한, `SoftEntityId` 바꾸기, 실패 알림.
- **새로 만드는 것**: 게시 연산. B9n7의 연산은 바뀌지 않고 종류가 하나 더해진다. `ApplyRevertGroup`은 간선 변경을 빈 목록으로 넘기므로 따로 둔다.
  - `ObjectRefArray`·`ObjectRefMap`: 푼 handle 목록을 준비 사본(`PathTarget::WithReferences`)에 넣는다.
  - `StructRefArray`: 원소를 준비물(`PathPrepareStructElements`)에 더하고, 원소마다 struct 멤버 재생(`RevertEmitter::Members`)을 원소 기준 경로로 다시 쓴다. 원소 안의 값 컨테이너는 `DecodeValue`다. 그래서 B9n7은 `Members`와 그 decode 문맥을 지우지 않는다.
  - 정적 배열: 참조 원소는 `PathPrepareReference`, struct 원소는 멤버 재생이다.
- **살펴볼 대안**: undo의 `UndoReferencePlan`(ObjectRuntime)이 단일·배열·Map·struct 배열의 간선 변경을 이미 한 묶음으로 게시한다. 에디터 데이터 빌드 전용이고 최상위 필드 단위이며 정적 배열은 거부하므로 그대로는 모자란다.
- **겹치지 않는 것**: setter·getter 필드와 검증 hook struct는 강한 참조를 담지 못하므로 바깥 상자와 만나지 않는다.
- **죽은 대상**: 계획과 적용 사이에 죽은 대상은 null이다(지운 노드와 같다). 계획의 handle은 GC root가 아니다.
- **시험**: 참조 배열과 참조를 담은 struct 배열·정적 배열의 되돌리기, GC가 새 간선을 따라가는지, 지운 노드가 null이 되는지, 제자리 갱신이 다시 spawn하지 않는지.

끝나면 거부는 복사할 수 없는 NATIVE 멤버와 등록되지 않은 형식만 남는다.

## 6. 함께 고칠 문서

B9n7과 함께 고쳤다.

- [리플렉션 보강 28.6절](ReflectionExtensions.ko.md) B9n5의 재생 연산과 "재생하지 못하는 멤버".
- [Prefab 13.8.2절](Prefab/10-Pf4Override.ko.md)의 연산 종류와 컨테이너 거부, [16장](Prefab/16-Pf7bInPlace.ko.md) C3.
- PackedStructArray(00ae67af5b에 있음)의 "다시 spawn한다" 서술.
- RuntimeClassMetadata A5b2의 1차 범위, [ChangeNotification](ChangeNotification.ko.md) CN-D29, AssetSystem 14.1.85·14.1.119의 컨테이너 재생 후속 항목.
- [인스펙터 29.7절](RocksStrata/29-Inspector/29.07-Limits.ko.md)에 되돌리기 실패 알림.
- `ClassDefaults.h`의 `RevertOperation`·`PlanRevert`·`PlanRevertTo` 주석.

## 7. 교차 검증 기록 (2026-12-31)

독립 설계, 반례 찾기, 사실 확인을 따로 돌렸다. 셋 모두 코드를 읽기만 했고 시험은 돌리지 않았다. 통째 decode라는 방향은 독립 설계와 같았다. 개정 1에서 바꾼 것:

- 1단계를 상자가 아니라 타입 함수표로 한다. 개정 1대로면 B9n8이 1단계를 쓰지 못했다(3.3-2).
- 정적 배열·InstancedStruct·PropertyBag은 기본값에서 시작한다. 개정 1은 옛 값이 남았다(3.4).
- hook 거부의 오류 코드를 지금과 같게 한다(3.4).
- 원소 수 상한을 지킨다(3.3-3).
- 읽기 한도를 없앤다. "저장할 수 있던 값은 되돌릴 수 있다"는 개정 1의 말은 틀렸다(3.4).
- decode 문맥을 옮길 때 함께 바꿀 것과 상자의 함수표 포인터를 적었다(3.5).
- `Optional<struct>`를 상자 하나로 묶는다(3.1).
- `asset-set`의 reset과 안쪽 대입을 거부한다(3.7).
- 알림 문구에서 짐작한 까닭을 뺐다(3.9).

구현 리뷰(2027-01-01)에서 고친 것: 바이트 배열이 `MaxElements`를 지나치던 것(3.3-3), 준비나 기대값이 틀린 시험 셋.

받아들이지 않은 것: 계획할 때 임시 상자에 끝까지 decode해 hook 거부를 미리 찾자는 제안. 모든 되돌리기의 비용이 두 배가 되는데, 막는 것은 원형 값 자체가 hook을 어기는 드문 경우뿐이고 B9n6도 같은 한계를 둔다.
