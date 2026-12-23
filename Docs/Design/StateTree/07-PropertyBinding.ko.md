# StateTree — 7. property binding(SR2b)

[목차](README.ko.md)

## 7. property binding(SR2b)

UE 원본(경로 약어 `PBU/` = `Engine/Plugins/Runtime/PropertyBindingUtils/Source/PropertyBindingUtils/`):
- 경로와 복사 정보: `PBU/Public/PropertyBindingPath.h`(segment·indirection·`EPropertyCopyType`·`FPropertyBindingCopyInfo`·`FPropertyBindingCopyInfoBatch`).
- 호환과 승격: `PBU/Private/PropertyBindingTypes.cpp`(`GetPropertyCompatibility`).
- 경로 풀기·복사 종류·복사: `PBU/Private/PropertyBindingBindingCollection.cpp:349-622`(`ResolvePaths`·`ResolvePath`), `:623-760`(`ResolveCopyInfoBetweenIndirections`), `:917-1051`(`GetAddress`), `:1052-1287`(`PerformCopy`·`CopyProperty` — 주소가 없으면 Verbose 뒤 건너뜀).
- StateTree binding: `ST/Public/StateTreePropertyBindings.h`(`EStateTreeBindableStructSource`·`FStateTreePropertyPathBinding`), `ST/Private/StateTreePropertyBindings.cpp:21-27`(`AcceptTaskInstanceData`), `:223`(출력 binding은 대상 → 소스 복사).
- 컴파일: `STE/Private/StateTreePropertyBindingCompiler.cpp`(`CompileBatch` — 대상 배치 순 정렬), `STE/Private/StateTreeCompiler.cpp:1947-2020`(`CreateBindingsForStruct` — 입력 묶음·출력 묶음), `:2833-3150`(`GetAndValidateBindings` — 소스 접근·출력 판정·Input 필수·Context 자동 binding), `STE/Private/StateTreeEditorData.cpp:340-470`(`GetBindableStructs`·`GetAccessibleStructsInExecutionPath`), `:495-552`(`FindContextData`), `:35-39`(CVar `EnableBindingSelectionNodeToInstanceData` 기본 참).
- 실행: `ST/Private/StateTreeExecutionContext.cpp:3245-3332`(`CopyAllBindingsOnActiveInstances`), `:3347-3410`(`CopyBatchInternal`), `:3834`·`:3860`(EnterState 입력·출력), `:4041`(ExitState 출력), `:4188`·`:4209`(evaluator Tick), `:4403-4514`(전역 시작), `:4598`·`:4667`·`:4699`(전역 멈춤), `:4972`·`:5011`(task Tick), `:5225`(condition), `:5968`(TriggerTransitions).

### 7.1 SR2b 나눔과 범위

SR2b를 셋으로 나눈다(SRD47). 단계마다 구현 → 리뷰 → 커밋·push다.

| 단계 | 내용 | 절 |
|---|---|---|
| SR2b1 | Core 보강: struct 멤버 값 자리 thunk(주소·값 연산·bit 멤버), 값 자리 풀기 `ResolveValueLocation`·`ResolveValueSteps`, binding 용도 필드 플래그(MetaCompiler 지정자 넷·TypeRegistry 등록 검사), `LevenshteinDistance` | 7.2·7.3 |
| SR2b2 | 편집 데이터(에셋 binding 목록), 컴파일: 소스·대상 struct 목록, 소스 접근 규칙, 경로 풀기, 호환·복사 종류, 출력 판정, Input 필수, Context 자동 binding, 복사 묶음과 정렬, template 칸 | 7.4–7.7 |
| SR2b3 | 실행 복사: 복사 시점, 출력 복사, 아직 없는 소스, 복사 실패 처리 | 7.8·7.9 |

SR2b 밖(다른 단계가 같은 틀 위에 더한다):
- 상태·전역 매개변수 소스와 대상, `BindParameter` 용도, property ref·struct ref는 SR2c(8장)다. 묶음(`PropertyBag`) 멤버 값 자리도 SR2c가 런타임 struct 배치 위에 더한다.
- event 소스(`TransitionEvent`·`StateEvent`)는 SR3a(9.4절), delegate dispatcher·listener binding은 SR3c다.
- consideration 대상은 SR4a(10.5절)다. property function은 SR4b1(10.7절 — 묶음의 함수 범위 칸도), 연결 frame 소스(`SubtreeParameterData`)는 SR4c2a다.
- `FStateTreeAnyEnum`(enum 무관 binding)은 그것을 쓰는 표준 condition과 함께 SR5다.
- 객체 멤버로 들어가는 소스 경로(문맥 객체의 필드)는 SR6이다(SRD55). SR2b는 객체 통째 소스만 받는다.

### 7.2 Core 값 자리(SR2b1)

UE는 경로를 `FProperty` offset 사슬로 풀어 실행 중 `base + offset`으로 값 주소를 얻는다. Rocks 리플렉션은 offset을 공개하지 않는다(클래스 필드는 thunk로만 읽는다 — `Object/RuntimeTypeOps.h` RuntimeFieldOps 주석). struct 멤버는 객체가 아니라 값이므로, 생성 thunk가 멤버 주소와 값 연산을 주게 한다(SRD48). 클래스 필드 주소는 계속 공개하지 않는다.

**`RuntimeStructFieldOps` 칸 더하기**(`Object/RuntimeTypeOps.h`):

| 칸 | 뜻 | 채우는 곳 |
|---|---|---|
| `void* (*address)(void* structValue) noexcept` | struct 값 안 그 멤버의 주소(`&static_cast<Owner*>(v)->*Member`) | `detail::StructFieldOps<Owner, Member>`(생성 코드·수동 시험 공용 — MetaCompiler 변경 없음) |
| `const RuntimeValueOps* value` | 멤버 형식의 값 연산 표(`detail::ValueOpsOf<Member>()` — 크기·정렬·생성·소멸·복사·교환). 깊은 복사와 무할당 교환이 모두 되는 형식만이고 그 밖은 null이다(경로 Detach와 같은 조건 — 강한 참조·Registry 컨테이너를 담은 형식) | 같은 곳 |
| `void* (*element)(void* arrayValue, usize index) noexcept` | `Array<E>`·정적 배열 멤버의 원소 주소(범위 밖은 nullptr) | 같은 곳 — Registry 컨테이너(`ObjectRefArray`·`StructRefArray`)는 비운다 |
| `const RuntimeValueOps* elementValue` | 원소 형식의 값 연산 표(`value`와 같은 조건) | 같은 곳 — 배열 멤버만 |
| `void* (*instancedContent)(void* instancedValue, const TypeLease*& type) noexcept` | InstancedStruct 멤버(또는 원소가 InstancedStruct인 배열 멤버의 원소) 값의 담긴 struct 값 주소와 형식 lease(비면 nullptr) | 같은 곳 — InstancedStruct 멤버·원소만 |
| `bool (*readBit)(const void*) noexcept`·`void (*writeBit)(void*, bool) noexcept` | bit 멤버(`uint8 x : 1`)의 읽기·쓰기 | `detail::BitfieldStructFieldOps`(이미 받는 Get·Set 함수) |

- bit 멤버는 주소가 없다(`address` null). 수동 함수표와 런타임 struct 멤버(XF10 — 배치 문맥)는 이 칸을 비워도 된다 — 그 멤버로 들어가는 값 자리 풀기가 `Unsupported(NoPathAccess)`다. 묶음 배치 멤버는 SR2c가 채운다.

**`ValueLocation`**(새 헤더 `Object/ValueLocation.h`, ObjectRuntime): struct 형식 하나의 경로를 실행 중 값 주소로 바꾸는 단계 목록과 끝 값의 정보다.

```cpp
// 사용 예(컴파일 때 풀고 실행 때 주소를 얻는다):
//   ValueLocation location;
//   auto resolved = ResolveValueLocation(types, instanceType, path, instancedTypes, location);
//   ValueLocationMiss miss;
//   void* value = ResolveValueSteps(location.Steps(), instanceMemory, &miss);
```

- `ResolveValueLocation(TypeRegistry& types, const TypeLease& root, PropertyPath path, Span<const TypeId> instancedTypes, ValueLocation& out, PropertyPathFailure* failure = nullptr) → Result<void>`. root는 struct lease다(아니면 `TypeMismatch(NotStruct)`). `instancedTypes`는 단계마다 하나(빈 Span 또는 단계 수와 같음 — 다르면 `InvalidArgument`)이고, InstancedStruct 멤버 단계에서 그 안에 담길 것으로 보는 struct 형식이다(UE segment `InstanceStruct`). 빈 경로는 struct 통째다(`IsWholeValue`).
- 단계 규칙(실패는 기존 `PropertyPathError` 사유를 쓴다):
  - 멤버 단계(selector None): 스키마의 멤버를 찾는다(없으면 `NotFound(UnknownField)`). 멤버 함수표에 `address`가 없고 bit 멤버도 아니면 `Unsupported(NoPathAccess)`(값 연산 표 `value`가 없는 것은 끝 값 `CanCopy` 거짓일 뿐이다).
  - 원소 단계(selector Index): 정적 배열은 원소 단계 하나이고 범위를 여기서 본다(`InvalidArgument(IndexOutOfRange)`). `Array<E>`는 실행 중 범위를 본다(UE `IndexArray`). 그 밖은 `TypeMismatch(NotArray)`.
  - key 단계(selector Key)는 `Unsupported(NotKeyed)`다(Map·Set은 binding 대상이 아니다 — UE도 없다).
  - 다음 단계로 내려가는 값은 struct(멤버 struct·struct 원소)이거나 InstancedStruct(그 단계의 `instancedTypes` 형식이 struct이고 비지 않아야 한다 — 비면 `NotFound(InstancedEmpty)`, struct가 아니거나 InstancedStruct의 `Base` 파생이 아니면 `TypeMismatch`), 또는 PropertyBag(그 단계의 `instancedTypes`가 묶음 struct 형식 — 8.2절)이다. Optional·Map·Set 안으로는 내려가지 않는다(`TypeMismatch(NotStruct)`).
  - 단계 수 상한은 `MaxPropertyPathSteps`(17)다.
  - 끝 값의 값 연산 표가 없거나 copy가 없으면(강한 참조·Registry 컨테이너·복사 의미가 없는 NATIVE 멤버를 담은 값 — `Object/ValueCopy.h`) 실패하지 않고 `CanCopy()`가 거짓이다. binding 쪽이 Error로 바꾼다(7.6절). 복사할 수 없는 struct 안의 복사할 수 있는 멤버로는 내려간다(주소 thunk만 쓴다).
  - 원소 단계가 아닌데 index가 있으면 `InvalidArgument(Syntax)`다. bit 멤버는 마지막 단계만이다(원소 단계 `NotArray`, 안으로 내려가면 `NotStruct`). InstancedStruct 단계의 형식이 등록되지 않았으면 `NotFound(NotStruct)`, Base 파생이 아니면 `TypeMismatch(StaticTypeMismatch)`다. `instancedTypes`의 마지막 단계 항목과 InstancedStruct가 아닌 단계 항목은 보지 않는다(끝 값이 InstancedStruct면 그 값 통째다).
  - 빈 경로(`IsWholeValue`)는 Kind Struct·root id이고 `Ops()`는 null이다 — 복사는 root `StructOps()`로 한다(`CanCopy`는 그 copy가 있는지).
- 끝 값 정보: `Kind()`(`ValueKind`), `TargetType()`(Enum·Struct 값의 형식 id, Weak·Soft·ClassRef의 대상 클래스 id, 배열이면 원소 기준 — 그 밖은 빈 값), `ElementKind()`·`ElementTargetType()`(`Array<E>` 끝 값의 원소), `Ops()`(값 연산 표), `CanCopy()`, `IsBit()`, `Flags()`(끝 필드의 유효 플래그 — `PropagateFieldFlags`), `RootFieldFlags()`(첫 단계 멤버의 자기 플래그 — 7.3절 용도 판정), `Steps()`(단계 목록 — `Span<const ValueLocationStep>`).
- 실행 쪽은 단계 목록만 쓴다: `ResolveValueSteps(Span<const ValueLocationStep> steps, void* base, ValueLocationMiss* miss) → void*`(정적 함수). 단계를 차례로 따라 끝 값의 주소를 준다. 실행 중 실패는 nullptr와 사유다: `ArrayIndexOutOfRange`(`Array<E>` 원소 단계 범위 밖), `InstancedTypeMismatch`(InstancedStruct가 비었거나 담긴 형식이 단계 형식의 파생이 아님 — UE `IsChildOf`), `BagLayoutMismatch`(묶음이 비었거나 배치가 바뀜 — 8.2절). bit 끝 값은 주소 대신 그 bit를 담은 struct 주소를 주고 끝 값의 `ReadBit`·`WriteBit`로 읽고 쓴다. 할당하지 않는다.
- `ValueLocationStep`은 공개 struct다(종류 `Member`·`StaticElement`·`ArrayElement`·`Instanced`, index, 멤버 주소 함수, 원소 주소 함수, InstancedStruct 담긴 값 함수, InstancedStruct 단계의 형식 id). 경로 단계 하나가 단계를 셋까지 낸다(멤버 → 원소 → Instanced). 함수 주소와 값 연산 표 주소는 등록 사본이 아니라 모듈 정적 표(`ValueOpsOf<T>()`·생성 thunk)라 모듈이 붙어 있는 동안 유효하다. 쓰는 쪽(template)은 단계를 자기 공용 단계 pool에 복사해 {시작, 수}로 가리킨다 — 복사 하나마다 고정 배열 17칸을 두지 않는다. `ValueLocation`(풀기 결과)은 컴파일 동안만 쓰는 지역 값이다.
- InstancedStruct에 단계 형식의 파생이 담기면 실행 중에 담긴 값의 리플렉션 base 하위 객체로 옮긴다(`RuntimeStructOps::reflectedBase` — 생성 코드 `GeneratedType<S>::ReflectedBaseValue`). 빈 비리플렉션 base가 앞에 있으면 MSVC 배치에서 base offset이 0이 아니므로 파생 값 주소에 base 형식의 멤버 thunk를 그대로 쓰지 않는다(UE는 USTRUCT 단일 상속이라 offset 0을 전제한다 — Rocks는 빈 base를 허용해 따로 옮긴다). InstancedStruct에 담을 수 없는 struct(`detail::CheckInstancedStructContent`)는 풀기가 `TypeMismatch(StaticTypeMismatch)`다. `ValueLocationMiss::step`은 경로 단계가 아니라 `Steps()` 안 번호다.
- 수명: 멤버 struct 기록은 바깥 struct 등록이 붙잡는다(`StructView` 주석 — Unregister는 Busy). InstancedStruct 단계의 담긴 형식은 붙잡히지 않으므로(`Object/TypeRegistry.h` 의존 목록은 `Base`까지) `ResolveValueLocation`이 그 형식 lease를 `out`에 쥐어 주고, template이 복사 표와 함께 lease를 가진다. template은 root(instance 형식·문맥 서술 형식) lease도 쥔다(3.8절).

**SR2b2가 더하는 것**(binding 컴파일이 필요로 하는 끝 값 정보 — 개정 20):

- 끝 값이 컨테이너 통째일 때의 내부 형식: `ElementKind()`·`ElementTargetType()`가 `Array<E>`·정적 배열뿐 아니라 Map(값)·Set(원소)·Optional(내부)도 채운다. Map은 `KeyKind()`·`KeyTargetType()`도 채운다. 정적 배열 통째는 `ElementCount()`가 N이다(그 밖은 0). 같은 형식 판정(7.7절)이 값 종류·대상 형식·내부 형식·N을 비교한다. 값 연산 표의 `nativeType`은 쓰지 않는다 — native 등록 타입 키는 실행 이미지마다 다를 수 있다(`Object/Object.h` NativeTypeKey 주석).
- 끝 값이 InstancedStruct면 `InstancedContent()`가 그 값의 담긴 struct 주소·형식 함수다(멤버 함수표 `instancedContent` — 원소 끝 값이면 원소의 것). 컴파일이 instance 기본값의 InstancedStruct 단계 형식을 읽을 때 쓴다(7.6절 0).
- 끝 값이 `Array<E>` 통째면 `ArrayResize()`가 원소 수를 바꾸는 함수다(`Result<void> (*)(void* arrayValue, usize count) noexcept` — 배열이 자기 allocator를 쓴다. 늘어난 원소는 기본값, 줄면 뒤 원소 소멸, 실패하면 값 그대로). `RuntimeStructFieldOps::resize`(`Array<E>` 멤버 중 원소가 예외 없이 기본 생성되는 것만 — 정적 배열·Registry 컨테이너는 null)가 주고 `detail::StructFieldOps`가 채운다. `PromoteArray` 복사(7.7절)가 대상 배열 길이를 소스에 맞출 때 쓴다(UE `FScriptArrayHelper::Resize`). 끝 값이 `Array<E>`·정적 배열 통째면 `ElementAddress()`(멤버 함수표 `element` — 범위 밖은 nullptr라 원소 수도 이것으로 센다)와 `ElementOps()`(`elementValue`)도 준다 — 배열 승격이 원소마다 읽고 쓴다.

**TypeRegistry 등록 검사**: 새 플래그 넷(7.3절)을 `KnownFieldFlags`에 더하고, 등록이 MetaCompiler와 같은 규칙(용도 셋 중 둘 이상, `BindOptional` 단독, EditorOnly와 함께)을 `InvalidArgument`로 거부한다 — MetaCompiler를 거치지 않는 런타임 struct 등록도 같은 불변식이다.

### 7.3 binding 용도 필드 플래그(SR2b1)

UE는 instance data 필드의 용도를 편집 메타 `Category`(Input·Output·Context·Parameter)와 `meta=(Optional)`로 정한다. Rocks 편집 메타는 실행 빌드에 없으므로(SRD2 (1)) 실행 스키마에 남는 필드 플래그로 둔다(SRD49).

| `FieldFlags` | 지정자 | UE | 뜻 |
|---|---|---|---|
| `BindInput = 16384` | `ROCKS_PROPERTY(BindInput)` | `Category="Input"` | binding이 있어야 한다(없으면 컴파일 Error — 7.6절) |
| `BindOutput = 32768` | `BindOutput` | `Category="Output"` | 노드가 쓰는 값이다. 이 필드를 대상으로 하는 binding은 출력 binding이다(복사 방향이 대상 → 소스 — 7.8절) |
| `BindContext = 65536` | `BindContext` | `Category="Context"` | binding이 없으면 형식·이름이 맞는 문맥 data에 자동으로 묶는다(7.6절) |
| `BindOptional = 131072` | `BindOptional` | `meta=(Optional)` | `BindInput`과 함께 쓴다 — binding이 없어도 된다 |

- 플래그가 없으면 UE `Parameter`(기본)다 — binding해도 되고 값으로 둬도 된다. SR2c는 매개변수 묶음 용도에 따로 지정자를 더하지 않는다(UE `Parameter`가 기본값이라서).
- MetaCompiler 규칙(새 진단 RMC2214): `BindInput`·`BindOutput`·`BindContext` 중 둘 이상이면 Error, `BindOptional`이 `BindInput` 없이 오면 Error, EditorOnly 필드(`#if ROCKS_WITH_EDITOR_DATA`)에 오면 Error. 이벤트 필드에는 오지 않는다(RMC2805). 모듈 descriptor는 schema 23에서 이 flag 넷을 싣는다(파생 모듈이 상속 필드 flag를 잃지 않는다). 등록 검사와 MetaCompiler는 같은 판정 `ValidBindingFieldFlags`(`Meta/TypeSchema.h`)를 따른다. 클래스 필드·struct 멤버 모두 받는다(뜻은 binding 소비자가 정한다 — StateTree는 instance data struct의 최상위 멤버만 본다, UE도 root 속성만 본다).
- 안쪽으로 전파하지 않는다(`PropagateFieldFlags`의 전파 목록에 넣지 않는다). 지문·golden(`ClassDefaults_FingerprintGolden` 등 플래그를 쓰는 것)은 이 플래그가 있는 fixture가 생길 때만 바뀐다.
- MetaCompiler 세션에 착수 때 알린다(SR0b와 같은 절차).

### 7.4 편집 데이터(SR2b2)

에셋 칸 `ROCKS_PROPERTY(Edit, Category = "StateTree") Array<StateTreePropertyBinding> bindings;`(UE `EditorData->EditorBindings`). 새 리플렉션 struct(`StateTree/` 아래 struct당 파일, SRD50):

| struct | UE | 칸 |
|---|---|---|
| `StateTreePropertyBinding` | `FStateTreePropertyPathBinding` | `StateTreeBindingPath source`, `StateTreeBindingPath target` |
| `StateTreeBindingPath` | `FPropertyBindingPath` | `Guid structId`(binding 소스·대상 id — 노드 id·문맥 data id·매개변수 id(8.4절)), `Array<StateTreeBindingSegment> segments` |
| `StateTreeBindingSegment` | `FPropertyBindingPathSegment` | `Guid field`(필드 id — 리플렉션 안정 id), `int32 arrayIndex`(`StateTreeBindingNoIndex`(−1) = 원소 아님, 그 밖의 음수는 컴파일 Error), `Guid instancedType`(InstancedStruct 멤버 단계의 담긴 struct 형식 id, 그 밖은 빈 값 — `TypeId`는 `Guid`다) |

- 세그먼트는 이름이 아니라 필드 id다. UE는 이름과 redirect로 옛 경로를 고치지만 Rocks 필드 id는 이름을 바꿔도 같다.
- 출력 binding 여부는 저장하지 않는다. 컴파일이 대상 경로 첫 멤버의 `BindOutput`으로 정한다(UE는 저장한 마커를 대상 메타와 대조해 Info 로그로 고친다 — 고칠 저장 값이 없다).
- 같은 대상 경로의 binding이 둘 이상이면 컴파일 Error다(UE `AddBinding`은 같은 대상의 binding을 지우고 넣는다 — 편집기 밖에서 들어온 데이터도 같은 불변식을 갖게 한다).
- 대상 id는 instance data가 있는 노드(evaluator·전역 task·task·enter condition·전환 condition)여야 한다. 소스 id는 7.5절 표의 것이다. 대상 id가 에셋 어디에도 없는 binding은 Error `State Tree ({Asset}) binding target ({Id}) not found`다(UE는 대상별로 모아 걸러서 조용히 남는다 — Rocks는 다른 길로 들어온 데이터도 검사한다, SRD20).

### 7.5 소스·대상 struct와 접근 규칙(SR2b2)

컴파일은 binding 소스 struct 목록(UE `BindingsCompiler.AddSourceStruct`)을 만든다. 항목은 {id, 이름, 형식 lease, data handle, 종류}다.

| 종류(UE `EStateTreeBindableStructSource`) | 형식 | data handle |
|---|---|---|
| Context | 문맥 data 서술 형식(struct·클래스·interface) | `ContextData` 번호 |
| Evaluator | evaluator instance struct | `GlobalInstanceData` |
| GlobalTask | 전역 task instance struct | `GlobalInstanceData` |
| Task | 상태 task instance struct | `ActiveInstanceData` |
| Condition | condition instance struct(대상 전용 — 소스가 아니다) | `EvaluationScopeInstanceData` |
| 전역 매개변수(SR2c2) | 전역 묶음의 배치 struct(소스 전용) | `GlobalParameterData`(번호 없음) |
| 상태 매개변수(SR2c2) | 상태 묶음의 배치 struct | `StateParameterData` |

- 매개변수의 접근 규칙과 대상 규칙은 8.4절이다.

- instance data가 없는 노드는 소스도 대상도 아니다. 그 노드 id를 가리키는 binding은 Error `... binding source ({Id}) has no data`(대상이면 `... binding target ({Id}) has no data`)다.
- **접근 규칙**(UE `GetBindableStructs` — SRD51). 대상 T에 대해 볼 수 있는 소스는 다음 순서로 모은 것이다:
  1. 문맥 data 전부.
  2. 전역 노드(evaluator → 전역 task, 컴파일 순서)를 T를 만날 때까지. T가 전역 노드면 그 앞의 것만이다.
  3. T가 상태에 속하면 T의 상태에서 부모로 올라가며 경로를 만들되 종류가 Subtree인 상태에서 멈추고(그 상태는 포함 — UE `GetBindableStructs`), 그 경로의 위에서부터 상태마다 그 상태의 노드를 [enter condition → task → 전환 condition] 순서로 걷고, T를 만나면 멈춘다. 걸은 것 중 task만 소스다(condition은 소스가 아니다). 그래서 enter condition은 조상 상태의 task를, 전환 condition은 자기 상태와 조상의 task를, task는 조상과 자기 상태 앞쪽 task를 본다.
  - UE 기본(`StateTree.Compiler.EnableBindingSelectionNodeToInstanceData` 참)처럼 condition 대상도 task 소스를 받는다. 실행 중 그 소스 자리가 아직 없으면(선택 중인 조상 상태의 task) condition 목록이 거짓이 된다(7.9절 — UE와 같다).
  - 보이지 않는 소스는 Error `State Tree ({Asset}) node ({Node}): property {Target} cannot be bound to {Source} because the binding source is not updated before the node`(UE 문구 몸통)와 `InvalidArgument`다. 없는 소스 id는 Error `... could not find binding source ({Id})`다.

### 7.6 경로 풀기·호환·용도 검사(SR2b2)

binding마다(대상 노드별, 노드 만들기 순서 — 결정적):
0. InstancedStruct 단계 형식은 값이 있으면 값에서 채운다(UE `UpdateSegmentsFromValue` — 소스·대상 모두): 노드(소스·대상)는 그 노드의 instance 기본값을 경로대로 따라가 InstancedStruct에 지금 담긴 형식을 쓰고(비었으면 Error `... failed to resolve binding path {Path}: InstancedEmpty`), 저장된 `instancedType`은 쓰지 않는다. 값이 없는 문맥 data 소스는 저장된 형식을 쓴다. 실행 중 instance 값이 다른 형식을 담으면 7.9절의 실행 중 실패다.
1. 대상 경로를 대상 instance 형식에 `ResolveValueLocation`으로 푼다. 빈 대상 경로는 Error `... target struct can not be bound directly`(UE 같은 뜻)다. 실패는 Error `... failed to resolve binding path {Path}: {Reason}`다(`{Path}`는 필드 도구 이름 경로 — `FormatPropertyPath`와 같은 모양).
2. 소스 경로를 소스 형식에 푼다. 소스가 객체 형식(Context 클래스·interface)이면 경로가 비어야 한다(아니면 Error `... binding into object members is not supported yet` — SRD55).
3. 출력 binding이면(대상 첫 멤버가 `BindOutput`) 복사 방향을 뒤집어 호환을 본다(UE `bCopyFromTargetToSource`). 출력 binding의 소스는 struct 소스여야 한다(객체 소스면 Error — 쓸 자리가 없다). condition·consideration 대상의 출력 binding은 Error `... node ({Node}): output binding on {Kind} is not supported`다(UE는 묶음을 만들지만 실행하지 않는다 — `STE/Private/StateTreeCompiler.cpp:1914`. 돌지 않는 binding을 조용히 두지 않는다).
4. 호환과 복사 종류(7.7절)를 정한다. 안 되면 Error `... cannot copy properties between {Source} and {Target}, properties are incompatible`(UE 문구)다. 복사가 값 연산 copy를 쓰는데 끝 값이 `CanCopy()` 거짓이면(강한 참조·Registry 컨테이너 — 쓰기 barrier를 우회하므로 소스·대상 모두 금지) Error `... property {Path} can't be copied`다.
5. 대상 끝 값의 유효 플래그가 ReadOnly여도 막지 않는다(UE도 binding은 편집 가능 여부와 무관하다).

노드마다 용도 검사(UE `GetAndValidateBindings` 뒷부분 — 대상 instance 형식의 최상위 멤버를 스키마 순서로):
- `BindInput`(선택 아님)인데 그 멤버를 첫 세그먼트로 하는 binding이 없으면 Error `... input property '{Property}' on {Node} is expected to have a binding`.
- `BindContext`는 멤버 형식이 struct이거나 객체 참조(`WeakObjectRef`)여야 한다(아니면 Error `... the type of context property '{Property}' on {Node} is expected to be object reference or struct`). binding이 없으면 문맥 data 서술 중 형식이 맞는 것(struct는 IsA, 클래스는 서술 클래스가 멤버 대상 클래스의 파생, interface 서술은 받지 않음)을 찾는다: 없으면 Error `... could not find matching context data for context property '{Property}' on '{Node}'. Property must have manual binding`, 하나면 그것, 여럿이면 이름 점수가 가장 높은 앞의 것(UE `FindContextData` — ASCII 소문자 비교, 점수 = 1 − 거리 / (두 길이 합), 서술 이름이 비면 1, 같은 점수면 앞의 것). 거리는 UE와 같은 Levenshtein(한도 없음)이고 Core `Core/Text/EditDistance.h`에 `Result<usize> LevenshteinDistance(left, right, EditDistanceCase)`를 더한다(기존 함수는 맞바꾸기를 1로 세는 OSA·한도 32라 순위가 UE와 달라질 수 있다). 할당하지 않으려고 짧은 쪽 byte 수 상한 `MaxLevenshteinShorterBytes`(1024)를 두고 넘으면 `InvalidArgument`다 — binding 컴파일은 그것을 Error로 낸다. 길이는 byte다(UE UTF-16 — 이름은 ASCII 도구 이름이라 같다). 점수 비교는 교차 곱 정수 비교다(결정적). 찾으면 그 문맥 data 통째 → 그 멤버 binding을 더한다.

### 7.7 복사 종류와 승격(SR2b2)

UE `GetPropertyCompatibility`·`ResolveCopyInfoBetweenIndirections`를 Rocks 값 종류로 옮긴다(SRD52). 판정은 (복사 소스 끝 값, 복사 대상 끝 값)이다 — 출력 binding은 뒤집은 쌍이다.

| 소스 → 대상 | 복사 종류(`StateTreeCopyKind`) | UE |
|---|---|---|
| 소스 경로가 빈 struct 통째 → 같은 struct 형식 멤버 | `Struct`(값 연산 copy) | `CopyStruct` |
| 객체 소스 통째 → `WeakObjectRef<T>` 멤버(소스 서술 클래스가 T의 파생) | `ObjectHandle`(handle을 weak로) | `CopyObject` |
| 같은 값 종류·같은 형식(Enum·Struct·대상 클래스까지)이고 값이 평범(Bool·정수·실수·Guid·AssetId·Name·ClassRef·Digest256·Enum, 그리고 struct 값 연산에 할당이 없는 것은 따지지 않는다) | `Plain`(크기만큼 byte 복사) | `CopyPlain` |
| Enum 소스 → 그 enum underlying과 같은 정수 대상 | `Plain` | enum underlying `SameType` |
| Enum 소스 → `StateTreeAnyEnum` 대상(입력 binding만, 같은 enum — 11.8절) | `Promote`(underlying → `value`의 Int64) | AnyEnum의 `.Value` 경로 |
| `ClassRef<T>` 소스 → `Guid` 대상(클래스 id — 11.11절) | `Plain` | Rocks에만 있다 |
| 같은 값 종류·같은 형식이고 할당이 있을 수 있는 값(String·Text·Soft·Weak·Array·정적 배열 통째·Map·Set·Optional·InstancedStruct·묶음·struct) | `Complex`(값 연산 copy — 실패할 수 있다) | `CopyComplex`·`CopyStruct`·`CopyFixedArray` |
| `WeakObjectRef<S>` → `WeakObjectRef<T>`, `SoftObjectRef<S>` → `SoftObjectRef<T>`(S가 T의 파생 — 두 형식의 배치가 같다: 구현이 `static_assert`로 확인) | `Complex`(대상 값 연산 copy) | `CopyObject`·`FObjectPropertyBase` 호환 |
| bit 끝 값이 한쪽이라도 있음(Bool ↔ Bool) | `Bit` | `CopyBool` |
| Bool → UInt8·Int32·UInt32·Int64·Float32·Float64, UInt8 → Int32·UInt32·Int64·Float32·Float64, Int32 → Int64·Float32·Float64, UInt32 → Int64·Float32·Float64, Float32 → Int32·Int64·Float64, Float64 → Int32·Int64·Float32 | `Promote`(소스·대상 종류 쌍) | `Promote*`·`Demote*` |
| Enum 소스 → 위 표의 수(enum underlying이 그 행) | `Promote` | enum은 underlying으로 승격 |
| `Array<A>` → `Array<B>`(A → B가 승격이거나 `WeakObjectRef` 파생) | `PromoteArray`(대상 길이를 소스로 맞추고 원소마다 승격·대상 원소 copy) | `bPromoteArrayCopy` |

- `Promote`의 소스·대상이 bit 끝 값이면 `ReadBit`·`WriteBit`로 읽고 쓴다(UE `PromoteBoolTo*`도 bitfield bool을 받는다). 배열 원소는 bit일 수 없다.
- Enum 대상은 같은 enum 소스만 받는다(UE와 같다 — 수 → enum 없음).
- 객체 소스 통째 → `SoftObjectRef<T>`는 Error다(UE는 받는다 — Rocks 객체 handle에서 Soft 경로를 만들려면 Registry가 필요하다, SR6에서 객체 멤버 소스와 함께 다시 본다 — SRD55).
- Rocks에만 있는 Int8·Int16·UInt16·UInt64는 같은 형식끼리만이다(UE 승격 표에 없다).
- 실수 → 정수는 0 쪽으로 자르고 대상 범위로 포화하며 NaN은 0이다(UE는 C++ 변환 — 범위 밖은 미정의 동작. Rocks는 결정적으로 정한다). 정수 → Float32는 가까운 값으로 반올림한다(UE 주석의 손실 허용과 같다).
- String·Name·Text 사이 변환은 없다(UE도 없다).

**복사 묶음**(UE `FPropertyBindingCopyInfoBatch`): 대상 노드마다 입력 묶음 하나와 출력 묶음 하나(출력 binding이 있을 때). template 칸 `Copies()`(`StateTreePropertyCopy` 배열)·`CopyBatches()`(`StateTreeCopyBatch {uint16 begin, end}`)·`CopySteps()`(공용 단계 pool), 실행 노드 칸 `BindingsBatch()`·`OutputBindingsBatch()`(`StateTreeIndex16` — 없으면 무효). template은 binding이 쓰는 형식 lease(소스·대상 root와 InstancedStruct 단계 형식)를 `BindingTypes()`에 쥔다(7.2절 수명).
- `StateTreePropertyCopy`(struct당 파일): `sourceHandle`(Context는 문맥 번호, 노드는 그 노드 instance handle), `sourceType`(소스 root 형식 id — 실행 중 view 검사용, 7.9절), `source`·`target`(`StateTreeCopyEnd` — binding의 소스·대상 끝 값), `kind`(`StateTreeCopyKind`), `promoteFrom`·`promoteTo`(`Promote`·`PromoteArray`의 복사 방향 수 종류 — enum은 underlying 종류, 그 밖은 Opaque), `output`(참이면 복사 방향이 대상 → 소스).
- `StateTreeCopyEnd`(struct당 파일): `stepsBegin`(uint16 — `CopySteps()` 안)·`stepsCount`(uint8), `ops`(끝 값의 값 연산 표 — 통째 값·bit는 null), `elementAddress`·`elementOps`(`PromoteArray` 배열의 원소 주소 함수·원소 값 연산 표), `readBit`·`writeBit`(bit 끝 값), `arrayResize`(`PromoteArray` 대상 배열 길이 함수), `whole`(빈 경로 — struct 통째). 복사에 쓰는 크기·연산은 복사 방향의 대상 끝 값 것이다(`Struct`·`Complex`·`Plain` — 소스·대상이 같은 형식이라 같다. `Struct`는 통째 쪽 ops가 null이므로 멤버 쪽 ops를 쓴다).
- `StateTreeCopyKind`: `Struct`·`ObjectHandle`·`Plain`·`Complex`·`Bit`·`Promote`·`PromoteArray`(위 표)와 `BagContainer`(묶음의 형식 지움 컨테이너끼리 — 8.2절). 묶음 끝 값은 `StateTreeCopyEnd`의 칸 접근 표로 읽고 쓴다(8.2절).
- 묶음 안 순서(UE `CompileBatch` 정렬 — SRD54): 대상 경로를 단계마다 [멤버의 스키마 순번 → 원소 index(원소 아님이 먼저)]로 비교하고 공통 앞부분이 같으면 짧은 경로가 먼저다. 안정 정렬이다. 그래서 struct 통째 복사 뒤에 그 안 멤버 복사가 덮는다(앞부분 관계 — 통째 → 멤버, 배열 통째 → 원소 — 는 UE offset 순과 같다. 형제 멤버 사이는 스키마 순번이고 스키마는 필드 id 순이라 선언 순서·offset 순과 다를 수 있다 — 결정적이고 형제끼리는 겹치지 않아 결과가 같다).
- 묶음 수·복사 수가 `uint16`을 넘으면 Error `... too many property copies`(UE `IsValidIndex16`)다.

**SR2b2 구현 결정**(개정 20):
- 오류 코드(첫 데이터 오류가 컴파일 결과 — 3.7절 규칙): 대상·소스 id 없음과 문맥 data 못 찾음 `NotFound`, 데이터 없는 노드·같은 대상 둘·빈 대상 경로·보이지 않는 소스·출력 → 객체·음수 원소 번호·17단계 초과 `InvalidArgument`, 호환 아님 `TypeMismatch`, 복사할 수 없는 끝 값·객체 멤버·객체 → Soft·condition 출력 `Unsupported`, 경로 풀기 실패는 `ResolveValueLocation`의 코드, 상한 `CapacityExceeded`. 할당 실패만 Failure로 바로 끝낸다.
- 진단 문구(시험이 template으로 센다): 같은 대상 `... node ({Node}): property {Path} is bound twice`, 출력 → 객체 `... node ({Node}): output property {Target} cannot be bound to object {Source}`, 객체 → Soft `... node ({Node}): binding object {Source} to the soft reference {Target} is not supported yet`, 음수 원소 `... failed to resolve binding path: array index {Index} is negative`, 17단계 초과 `... failed to resolve binding path of {Count} segments: TooDeep`. 같은 대상 둘은 앞의 것만 푼다.
- 대상 노드가 아닌 id(문맥 data id 등)를 대상으로 쓰면 `binding target ({Id}) not found`다(노드 id만 찾는다).
- 노드 역할·상태는 컴파일러가 노드를 만들 때 함께 기록한다(`NodeBuild {role, state}` — 접근 규칙이 쓴다). 전역 노드끼리는 만든 순서(번호)로, 같은 상태의 task끼리도 번호로 앞뒤를 본다.
- 문맥 자동 binding은 합성 binding(소스 = 서술 id, 빈 경로 / 대상 = 그 멤버 한 단계)으로 같은 길을 탄다. 그 binding의 대상 경로도 정렬 키에 들어간다.
- 정렬 키는 단계마다 `(멤버 스키마 순번 << 32) | (원소 index + 1, 원소 아님은 0)`이고 같은 키는 만든 순서다.
- `PromoteArray`가 아닌 복사는 끝 값의 원소·길이 칸을 비운다. 객체 소스 끝 값은 단계가 없고 `whole`이다.
- 시험이 아직 다루지 못하는 것: 복사할 수 없는 끝 값(instance data가 될 수 있는 형식은 copy가 있다 — InstancedStruct 안 경로로는 닿지 않는다), 참조 원소 `PromoteArray`. Subtree에서 멈춤은 `StateTreeLinkedCompile_Visibility`가 본다.

### 7.8 실행 복사 시점(SR2b3)

`CopyBatch(target view, batch) → StateTreeCopyBatchResult`(UE `CopyBatchInternal`): 묶음의 복사를 차례로 한다(소스 자리가 없는 복사는 빼고 계속한다 — 7.9절). 결과는 셋이다(SR2c2): `Copied`(모두 복사), `Skipped`(빠진 복사가 있음), `Failed`(할당 실패로 멈춤). 시점은 UE 그대로다(SRD53):

| 시점 | 입력 묶음 | 출력 묶음 |
|---|---|---|
| Start — 전역 노드 시작 | evaluator `TreeStart` 앞, 전역 task `EnterState` 앞 | 각 호출 뒤(task는 결과가 Failed가 아닐 때) |
| Tick — evaluator | `Tick` 앞 | 뒤 |
| Tick — 전역 task·상태 task | `ShouldCopyBoundPropertiesOnTick`이고 그 task를 tick할 때 `Tick` 앞 | 뒤(Failed가 아닐 때) |
| TriggerTransitions(task) | 늘 앞 | — |
| 상태 들어가기(task `EnterState`) | 늘 앞 | 뒤(Failed가 아닐 때) |
| 상태 나가기 | 나가기 처음에 활성 노드 전체(UE `CopyAllBindingsOnActiveInstances(ExitState)`): evaluator 전부, 전역 task·상태 task는 `ShouldCopyBoundPropertiesOnExitState`인 것 — 모두 활성 노드 번호까지 | task `ExitState` 뒤(그 task의 상태 변화 호출을 했을 때만 — UE `bShouldCallStateChange`) |
| Stop — 전역 노드 멈춤 | 따로 없다 — Stop·완료 전환은 나가기 처음의 전체 복사를 받는다(UE 나가기 안 `StopGlobalsForFrameOnActiveInstances`와 Start 실패의 `StopTemporaryEvaluatorsAndGlobalTasks` 모두 전체 복사가 없다. 전체 복사가 있는 `StopEvaluatorsAndGlobalTasks`는 `ensure` 실패 길뿐이다) | 전역 task `ExitState`·evaluator `TreeStop` 뒤(Start 실패·Sustained 멈춤 포함) |
| condition 평가 | condition `TestCondition` 앞(평가 범위 instance를 만든 뒤) | — |
| 상태 매개변수(SR2c2) | 선택이 그 상태의 enter condition을 평가하기 앞, `copyParameterBindingsOnTick`이면 Tick마다 그 상태 task 앞(8.6절) | — |
| condition 상태 변화 event(4.9절 3·4.12절 3 — `EnterState`·`ExitState`·`StateCompleted`) | 각 호출 앞(평가 범위 instance를 만든 뒤 — UE `RunAllConditionsInternal`) | — |

- 전체 복사는 꺼진 task도 복사한다(UE `:3317-3327` — 켜기 검사 없음). 들어가기·Tick·나가기·TriggerTransitions는 꺼진 task를 부르지 않으므로 복사도 없다.
- Tick 복사는 tick하는 task만이다(UE CVar `StateTree.CopyBoundPropertiesOnNonTickedTask` 기본 거짓 — Rocks는 고정 거짓이고 CVar를 두지 않는다).
- 출력 묶음은 대상(task instance)에서 소스 자리로 복사한다. 소스 자리가 문맥 객체면 쓸 수 없으므로 컴파일이 막았다(7.6절 3).
- 입력·출력 사이 겹침은 없다: 대상 자신은 접근 목록에 없어 소스 자리와 대상 자리는 늘 다른 instance다.

### 7.9 소스 view와 실패(SR2b3)

- 소스 handle 종류마다: `ContextData`는 문맥 view(struct 주소 또는 객체 handle), `GlobalInstanceData`·`ActiveInstanceData`는 instance 자리 주소다.
- **소스 자리 유효 판정**(UE `IsHandleSourceValid`·`IsActiveInstanceHandleSourceValid`): 전역 자리는 frame이 있고 그 자리가 있을 때(UE `GlobalInstanceIndexBase`·`IsValidIndex` — 시작 여부는 보지 않는다. 전역 노드의 소스는 앞 전역 노드뿐이라 늘 먼저 불렸다), 활성 자리는 그 handle의 상태가 지금 활성 상태에 있고 자리가 만들어졌을 때, 문맥 view는 비어 있지 않을 때 유효하다.
- **소스 자리가 무효**(enter condition이 지금 선택 중인 조상 상태의 task에 묶인 경우, 선택 문맥 data가 비었을 때): 그 복사만 하지 않고 나머지는 계속하며 `CopyBatch`가 `Skipped`다(UE 활성 경로 `CopyBatchOnActiveInstances` — `CopyProperty`가 무효 view에 거짓만 돌려준다. 빈 선택 문맥 data 하나가 같은 노드의 다른 입력을 막지 않는다. UE는 task 소스에 임시 instance를 만들지 않는다. 임시 instance는 전역 노드·상태 매개변수뿐이다 — SRD51).
- 실행 중 주소를 못 얻음(`ArrayIndexOutOfRange`·`InstancedTypeMismatch`·`BagLayoutMismatch`): Debug(UE Verbose — SRD28) `State Tree ({Asset}) copy {Index} skipped: {Reason}` 뒤 그 복사를 건너뛰고 `CopyBatch`가 `Skipped`다(UE `PerformCopy` Verbose 뒤 false).
- **`CopyBatch`가 `Copied`가 아닐 때**: condition 평가면 그 condition 목록이 거짓이고 Warning `State Tree ({Asset}): Evaluation forced to false: source data cannot be accessed (e.g. enter conditions trying to access inactive parent state)`(UE 문구 — `:5100-5118`)이며 남은 condition은 평가하지 않는다(UE `break`). 상태 변화 event는 복사 결과를 보지 않고 condition을 부른다(UE `RunAllConditionsInternal` — 반환값을 버린다). task·evaluator 대상은 결과를 보지 않는다(UE와 같다 — 실패한 복사의 대상 값은 그대로다). 선택 때의 매개변수 복사는 `Failed`만 그 걷기를 실패시킨다(8.6절).
- 값 연산 copy·배열 길이 바꾸기 실패(할당 실패): Error `State Tree ({Asset}) copy {Index} failed: {Code}` 뒤 묶음을 거기서 멈추고 SRD26 규칙대로 `requestedStop` = 우선순위(·, Failed)이며 `CopyBatch`가 `Failed`다. 대상 값은 copy 계약대로 그대로다(배열 승격은 길이를 바꾼 뒤 원소 copy가 실패하면 앞 원소만 바뀐 채다). condition 평가면 목록도 거짓이다. 완료 전환(Succeeded·Failed 대상)의 나가기 중 실패는 Error만 남고 트리 결과는 전환이 정한 완료 결과다(나가기가 이미 전역까지 멈춰 더 멈출 것이 없다 — UE도 끝난 트리의 `Stop`은 그 결과를 돌려준다).
- **출력 → 문맥 struct의 allocator**: 값 연산 copy는 instance data의 allocator로 대상 값을 만든다. 그래서 할당하는 값(Array·String·InstancedStruct 등)을 문맥 struct 멤버로 내보내면 그 멤버가 그 뒤 instance data의 allocator를 쓴다. 그런 문맥 값은 그 allocator보다 먼저 소멸해야 한다(`SetContextDataByName` 주석의 계약. UE는 전역 allocator라 대응이 없다).
- 형식 검사: 문맥 소스는 view 형식이 컴파일 때 형식의 파생이면 된다(SRD43 — UE `== || IsChildOf`, 수집 검사가 이미 확인했다). 파생 struct view는 `RuntimeStructOps::reflectedBase`로 컴파일 형식 하위 객체 주소를 얻는다(SR2b1 — offset이 0이 아닐 수 있다. 함수가 없거나 사슬에 없으면 소스 자리가 무효다). 노드 instance 소스는 template이 만든 자리라 형식이 다르면 Fatal `StateTree binding source type changed`(내부 오류)다.

**SR2b3 구현 결정**(개정 21·22):
- 실행 몫은 `StateTreeExecutionCore`의 새 파일 `StateTreeExecutionBindings.cpp`(묶음 복사·나가기 전체 복사·소스·대상 자리)와 값 변환 `StateTreeCopyValues`(복사 종류별 한 끝 값 복사 — 승격·bit·배열 승격)다.
- UE 두 길(`CopyBatchOnActiveInstances`·`CopyBatchWithValidation`)을 하나로 합쳐 늘 소스 자리를 검사하고, 무효면 그 복사만 뺀다(활성 경로와 같다). UE `WithValidation` 길은 첫 무효 소스에서 묶음을 멈추는데(`:3388-3396`), 그 차이가 드러나는 곳은 Start의 전역 노드 시작, 선택 앞 evaluator tick, 선택 때의 상태 매개변수 복사(SR2c2)뿐이다(condition은 어느 쪽이든 목록이 거짓이다). Rocks는 거기서도 계속한다 — 멈추면 정렬 순서에 따라 어느 입력이 빠질지 달라지고, 같은 묶음이 시작 때와 그 뒤 Tick에서 다르게 동작한다.
- 객체 소스 → weak: 대상 `WeakObjectRef<T>`에 handle을 쓴다(모든 T의 배치가 `ObjectHandle` 하나 — `static_assert`).
- 배열 승격의 소스 길이는 원소 주소 함수가 null을 줄 때까지 센다(정적 배열·`Array` 모두 범위 밖은 null).
- Float64 → Float32는 IEEE 변환이다(범위 밖은 ±무한, NaN은 NaN). 정수 → 실수는 가까운 값이다.
- 대상 노드 자리가 없으면 Fatal `StateTree binding target instance is missing`(컴파일이 데이터 없는 대상을 막는다 — 내부 오류).

### 7.10 시험

| 시험 | 내용 |
|---|---|
| Core `ValueLocation_*`(Foundation) | 멤버·중첩 struct·정적 배열·`Array<E>` 원소(범위 밖 miss)·InstancedStruct(파생 형식 받음·형식 다름 miss·빈 값 miss)·bit 멤버 읽기·쓰기, 실패 사유(UnknownField·NoPathAccess·NotArray·NotKeyed·NotStruct·TooDeep·IndexOutOfRange·InstancedEmpty, root가 struct 아님, `instancedTypes` 길이 다름), 끝 값 정보(종류·형식·원소·플래그·`CanCopy`), 빈 경로 통째, InstancedStruct 단계 lease |
| Core `TypeRegistry` 등록 | 새 플래그 넷 받음, 용도 둘 이상·Optional 단독·EditorOnly와 함께는 InvalidArgument |
| Core `LevenshteinDistance` | UE 결과와 같은 값(맞바꾸기 2, 빈 문자열, 긴 문자열) |
| MetaCompiler(ToolTests meta) | 용도 지정자 넷의 플래그, 둘 이상·Optional 단독·EditorOnly Error |
| `StateTreeBinding_Compile*`(SR2b2 — Copies·References·Outputs·Visibility·Usage·Errors) | 접근 규칙(전역 순서·경로 상태·Subtree에서 멈춤·자기 상태 task 순서·condition 소스 거부·보이지 않는 소스 Error), 없는 소스·대상 id 없음·데이터 없는 노드, 경로 풀기 실패, InstancedStruct 형식은 기본값에서(저장 형식이 낡아도 성공·빈 값 Error), 호환 표 전부(승격 쌍·enum·Array 승격·형식 다름 거부·Rocks 전용 정수·Soft 파생·객체 → Soft Error), 복사할 수 없는 끝 값 Error, 출력 판정(방향 뒤집힌 호환·객체 소스 거부·condition 출력 Error), 같은 대상 둘 Error, Input 필수·Optional, Context 자동(하나·여럿 이름 점수·없음·형식 Error·파생 문맥 struct는 서술 형식이 달라 incompatible), 묶음 정렬, 결정성 |
| `StateTreeBinding_Exec*`(SR2b3 — Values·Saturation·Timing·NodeTargets·FailedOutput·Sustained·Conditions·OptionalContext·OptionalContextTask·AllocationFailure) | Start·Tick·Stop의 복사 순서와 값(evaluator·전역 task·상태 task의 입력·출력, `TriggerTransitions` 앞 입력, Failed 결과의 출력 생략, 상태 변화 호출이 없는 다시 고르기의 입력 복사·출력 생략, task 마커 Tick·ExitState 끔, 꺼진 task는 들어가기 복사 없고 나가기 전체 복사는 받음, Stop 출력은 전역 task ExitState 뒤·evaluator TreeStop 앞), condition 평가·상태 변화 event(EnterState·StateCompleted·ExitState) 앞 복사, enter condition의 아직 없는 소스와 빈 선택 문맥 data는 목록 강제 거짓 Warning(condition 안 부름), 빈 선택 문맥 data에 묶인 task 입력은 그것만 빠짐, 범위 밖 원소 Debug 건너뜀(대상 값 그대로), 할당 실패 → Error·Failed·누수 없음(할당 실패 allocator), 파생 문맥 view(base offset이 0이 아님)·객체 문맥 → weak, 값 변환(bit 소스·bit 대상·포화·NaN·Float32 반올림·배열 승격·Complex·InstancedStruct 경로·정적 배열 원소). 다루지 않는 것: 문맥 struct로 나가는 할당 값의 allocator 수명(계약) |

### 7.11 앞 장 변경

SR2b2가 1·3장에 반영했다(개정 20). 4장은 SR2b3이 4.17절로 반영했다(개정 21).

- 1.7절 SRD5: "offset"은 Core 값 자리(멤버 주소 thunk — SRD48)로, 경로 저장 "`PropertyPathBuffer`"는 에셋 struct `StateTreeBindingPath`(필드 id 세그먼트 — SRD50)로 읽는다. 컴파일은 저장 경로를 Core `PropertyPath`로 바꿔 푼다. 1.5절 대응 테이블의 경로 저장 칸도 같이 고친다.
- 3.4절: 에셋 칸 `bindings`.
- 3.6절: 실행 노드 칸 `BindingsBatch()`·`OutputBindingsBatch()`.
- 3.7절: id 검사 뒤(실행 데이터 마무리 앞 — 8a단계) binding 컴파일 단계.
- 3.8절: template `Copies()`·`CopyBatches()`·`CopySteps()`·`BindingTypes()`.
- 4장: 7.8절 시점의 복사 호출.

### 7.12 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD47 | SR2b를 SR2b1(Core 값 자리·용도 플래그)·SR2b2(편집 데이터·컴파일)·SR2b3(실행 복사)로 나눈다 | Core·MetaCompiler 변경을 먼저 따로 검증한다. 컴파일과 실행은 각각 시험 묶음이 크다 |
| SRD48 | 값 자리는 struct 멤버의 생성 주소 thunk와 값 연산 표로 푼다(offset 없음). 클래스 필드 주소는 공개하지 않는다 | Rocks 리플렉션은 offset을 내지 않고 클래스 필드는 thunk로만 읽는 규칙이다. 생성 helper가 Owner·Member를 알아 MetaCompiler 변경이 없다. 비용은 단계마다 간접 호출 하나다 |
| SRD49 | binding 용도는 Core 필드 플래그 `BindInput`·`BindOutput`·`BindContext`·`BindOptional`이다. 없으면 Parameter다 | UE `Category`·`meta=(Optional)`은 편집 메타라 실행 빌드에 없다(SRD2 (1)). 용도는 PropertyBindingUtils처럼 StateTree 밖에서도 쓰는 일반 개념이다 |
| SRD50 | binding은 에셋의 {소스 경로, 대상 경로} 목록이고 경로 세그먼트는 필드 id다. 출력 여부는 저장하지 않고 대상 플래그로 정한다 | 필드 이름 변경에 강하다. 저장 마커와 플래그가 어긋날 길이 없다 |
| SRD51 | 소스 접근 규칙은 UE `GetBindableStructs`(기본 CVar 참, Subtree에서 멈춤)다. 실행 중 소스 자리가 무효(아직 들어가지 않은 상태의 task·빈 선택 문맥 data)거나 복사가 실패하면 묶음이 거짓이고, condition 대상이면 목록을 거짓으로 하고 Warning이다 | UE 기본 동작이다(task 소스에는 임시 instance가 없다). 낡은 값이나 기본값으로 condition을 평가하지 않는다 |
| SRD52 | 호환·승격은 UE 표를 Rocks 값 종류로 옮긴다. Rocks 전용 정수는 같은 형식끼리만, 실수 → 정수는 0 쪽 자르기·포화·NaN 0이다 | UE 동작을 따르되 C++ 미정의 동작을 남기지 않는다 |
| SRD53 | 복사 시점은 UE 그대로다(입력은 호출 앞, 출력은 호출 뒤 Failed가 아닐 때, 나가기 처음의 전체 복사(전역 멈춤에는 따로 없다), task 마커 둘) | 노드가 기대하는 값이 UE와 같아야 표준 노드·사용자 노드가 같은 뜻이다 |
| SRD54 | 묶음 안 복사 순서는 대상 경로의 스키마 순번·원소 index·짧은 경로 먼저다 | UE offset 순 정렬과 같은 결과(통째 복사 뒤 멤버 덮기)를 offset 없이 낸다 |
| SRD55 | 객체 멤버로 들어가는 소스 경로와 객체 통째 → Soft 참조는 SR6(GameplayStateTree)이 Registry 읽기로 더한다. SR2b는 객체 통째 → weak 참조만 받고 나머지는 컴파일 Error다 | 객체 필드는 Registry thunk로만 읽는다. 실행 문맥이 Registry·access 문맥을 받는 것은 컴포넌트(SR6)가 정한다 |
