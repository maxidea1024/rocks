# StateTree — 6. 스키마·문맥 data·외부 data(SR2a)

[목차](README.ko.md)

## 6. 스키마·문맥 data·외부 data(SR2a)

UE 원본:
- 스키마: `ST/Public/StateTreeSchema.h`·`ST/Private/StateTreeSchema.cpp`.
- 서술과 handle: `ST/Public/StateTreeExecutionTypes.h:177-241`(`FStateTreeExternalDataDesc`·`IsCompatibleWith`), `ST/Public/StateTreeTypes.h:328-388`(`EStateTreeDataSourceType`).
- linker: `ST/Public/StateTreeLinker.h`·`ST/Private/StateTreeLinker.cpp`, 연결 순서 `ST/Private/StateTree.cpp:783-870`(`UStateTree::Link`).
- 컴파일: `STE/Private/StateTreeCompiler.cpp:485-489`(스키마 없음), `:534-570`(문맥 data 번호), `:914-933`(상태 종류·선택 방식 제한), `:1100`·`:1383`(완료 방식).
- 실행: `ST/Private/StateTreeExecutionContext.cpp:1109-1200`(문맥 생성·부모 문맥 생성자 `:1133-1162`·수집 콜백), `:1327-1390`(문맥 data 검사·이름 설정), `:1549`·`:1689`·`:1763`(Start·Stop·Tick 수집), `:3410-3530`(`CollectActiveExternalData`·`CollectExternalData`·`CollectedExternalCache`).

### 6.1 SR2 나눔

1.6절 SR2를 셋으로 나눈다(SRD41). 단계마다 설계 세부 → 구현 → 리뷰 → 커밋·push다.

| 단계 | 내용 | 장 |
|---|---|---|
| SR2a | 스키마(노드 형식·상태 종류·선택 방식 제한, 완료 방식, 문맥 data 서술, 연결), 문맥 data(번호·이름·실행 문맥 설정·검사), 외부 data(linker·수집 콜백·노드 접근), data view | 6장 |
| SR2b | property binding: 편집 데이터(대상 노드의 binding 목록 — 소스 id + 경로, 대상 경로), 경로 풀기·호환 판정(UE `GetPropertyCompatibility`)·복사 종류와 승격, 복사 묶음(노드·전환 condition), 실행 복사 시점(들어가기·tick·나가기·condition 평가 — task 마커 `bShouldCopyBoundProperties*`), 출력 binding. Core 경로 쪽 보강(값 자리 찾기)이 선행이다 | 7장 |
| SR2c | 전역 매개변수(에셋 묶음·Start 초기 매개변수·스키마 `GetGlobalParameterDataType`), 상태 매개변수(자리 기본값·binding·`copyParameterBindingsOnTick`), property ref | 8장 |

- 소스 struct 종류 중 event(`TransitionEvent`·`StateEvent`)는 SR3a(9.4절), property function은 SR4b1(10.7절), 연결 frame의 매개변수(`SubtreeParameterData`)는 SR4c2a(10.9절)다.

### 6.2 스키마

`StateTree/StateTreeSchema.h` — `StateTreeSchema : Object`(Abstract, UE `UStateTreeSchema`). 에셋 칸 `ROCKS_PROPERTY(Edit) ObjectRef<StateTreeSchema> schema`(UE `EditorData->Schema` — UE는 컴파일 때 `StateTree->Schema`로 복제한다. Rocks는 에셋 하위 객체 하나를 컴파일이 읽는다). 파생 스키마의 설정(UE `ContextActorClass` 등)은 그 클래스의 리플렉션 필드다.

- 없으면 컴파일 Error `State Tree ({Asset}) has no schema`와 `InvalidArgument`(UE `Missing Schema. Please set valid schema in the State Tree Asset settings.` — 컴파일 실패). 컴파일의 첫 검사다. 빌리지 못하면(다른 패키지 객체 등) 다른 하위 객체처럼 빌리기 오류 로그와 그 오류다(3.7절). Abstract 클래스는 객체가 될 수 없어 따로 검사하지 않는다.
- template은 스키마 클래스 `TypeId`를 `SchemaType()`으로 가진다(6.5절 부모 문맥 생성자가 같은 스키마인지 본다 — UE `bIsSameSchema`).
- 가상 함수(모두 `const noexcept`):

| 함수 | UE | 기본값 | 쓰는 곳 |
|---|---|---|---|
| `bool IsNodeTypeAllowed(const TypeLease& nodeType)` | `IsStructAllowed`·`IsClassAllowed` | 거짓 | 컴파일: 노드 만들기(3.7절 7) 전에 노드 객체의 클래스로 묻는다. 거짓이면 Error `State Tree ({Asset}) node ({Node}) type {Type} is not allowed by the schema`와 `InvalidArgument`(그 노드는 만들지 않는다) |
| `bool IsExternalItemAllowed(const TypeLease& type)` | 같음 | 거짓 | linker(6.4절) |
| `bool IsStateTypeAllowed(StateTreeStateType type)` | 같음 | 참 | 컴파일 상태 만들기: 거짓이면 Error `State Tree ({Asset}) state ({State}): The State '{StateName}' has a restricted type for the schema.`와 `InvalidArgument` |
| `bool IsStateSelectionAllowed(StateTreeStateSelectionBehavior behavior)` | 같음 | 참 | 위와 같은 자리: Error `... The State '{StateName}' has a restricted selection behavior for the schema.`. Linked·LinkedAsset 상태는 선택 방식이 TryEnterState로 고정이라 묻지 않는다(10.9절) |
| `bool AllowTasksCompletion()` | 같음(UE `WITH_EDITOR`지만 컴파일이 쓴다) | 참 | 컴파일: 거짓이면 전역 task·상태의 완료 방식을 Any로 둔다(UE `:1100`·`:1383`) |
| `Span<const StateTreeExternalDataDesc> ContextDataDescs()` | `GetContextDataDescs` | 빈 값 | 컴파일(6.3절). 돌려준 배열은 스키마 객체가 사는 동안 유효해야 한다 |
| `Result<void> Link(StateTreeLinker& linker)` | `Link` | 성공 | 컴파일: 모든 노드 다음(6.4절) |

- UE는 노드 형식 허용을 편집기 선택기만 막고 상태 종류·선택 방식 제한은 Warning 뒤 컴파일을 실패시킨다. Rocks는 데이터가 다른 길(도구·import)로도 들어오므로 셋 다 컴파일 Error다(SRD42 — SRD20과 같은 까닭).
- 노드가 스키마를 고를 수도 있다: `StateTreeNode::RequiredSchema()`(기본은 빈 값)가 클래스를 주면 tree의 스키마가 그 클래스이거나 파생이어야 한다. 아니면 Error `State Tree ({Asset}) node ({Node}) type {Type} can't be used with schema {Schema}`와 `InvalidArgument`이고, 그 노드는 만들지 않는다. `IsNodeTypeAllowed` 바로 뒤에 본다. 대부분의 스키마는 task의 종류만 보고 허용하므로, 한 도메인의 문맥이 있어야 도는 노드(예: Smart Object의 상호작용 노드)가 이것으로 다른 tree에 놓이는 것을 막는다. UE는 도메인별 기반 struct를 그 도메인의 스키마만 허용하게 해서 편집기 선택기에서 막는다.
- 검사 순서: 상태 종류 제한은 SR1의 `Unsupported` 검사(3.5절) 뒤, 선택 방식 제한은 종류 제한 뒤다. 한 상태가 둘 다 어기면 둘 다 알린다(단계 안 Error 모으기 — 3.7절).
- 뒤 단계 함수: `IsScheduledTickAllowed`(SR3), `GetGlobalParameterDataType`(SR2c), `GetStateSelectionRules`(SR4e — 10.12절). UE 편집기 전용 `AllowEnterConditions`·`AllowUtilityConsiderations`·`AllowEvaluators`·`AllowMultipleTasks`·`AllowGlobalParameters`·`AllowQueuedCompilation`은 컴파일이 쓰지 않으므로 Strata StateTree 편집 단계에서 스키마에 더한다.
- 스키마는 template이 쥐지 않는다(template은 에셋 객체를 가리키지 않는다 — 1.3절). 실행에 필요한 것(문맥 data 서술)은 컴파일이 template에 옮긴다.

### 6.3 문맥 data 서술과 번호

`StateTree/StateTreeExternalDataDesc.h`:

```cpp
enum class StateTreeExternalDataRequirement : uint8 { Required, Optional };   // UE 값 순서

struct StateTreeExternalDataDesc {
    TypeId type;                 // 클래스(Object 파생·interface) 또는 리플렉션 struct
    StringView name;             // 문맥 data 이름(외부 data는 빈 값)
    Guid id;                     // binding 소스 id(외부 data는 빈 값)
    StateTreeExternalDataRequirement requirement = StateTreeExternalDataRequirement::Required;
};
```

스키마의 서술은 C++ 값이다(저장하지 않는다 — UE도 `GetContextDataDescs`는 코드다). 컴파일이 template 서술 `StateTreeDataDesc { TypeId type; TypeKind kind; StringView name(template 글자 테이블); Guid id; requirement; StateTreeDataHandle handle; }`로 옮긴다. `kind`는 등록 레코드 종류(Class·Struct·Interface — Enum이면 Error `... type {Type} is not a class, interface or struct`와 `TypeMismatch`)이고, 실행 접근이 빈 선택 data에서도 종류 위반을 잡는 데 쓴다(6.5절).

**컴파일 0단계**(상태 앞 — UE `:534-570` 순서): 스키마 서술 순서대로 번호를 준다. handle은 `{ContextData, 번호}`다.
- `type`이 빈 값이면 Error `State Tree ({Asset}) context data ({Name}) has no type`와 `InvalidArgument`(UE는 그 서술을 건너뛰되 배열에 남겨 handle이 빈 서술이 생긴다 — 고친 점).
- 등록되지 않은 형식은 Error `State Tree ({Asset}) context data ({Name}) type {Type} is not registered`와 `NotFound`.
- 이름이 비었거나 겹치면 Error `State Tree ({Asset}) context data has an empty name`·`State Tree ({Asset}) context data name {Name} is used twice`와 `InvalidArgument`(이름으로 설정하므로 — UE는 검사하지 않아 뒤 서술이 가려진다).
- id는 3.7절 8의 id 규칙을 따른다: 비면 Error, 겹치면 Error다. SR2a부터 3.7절 8의 겹침 검사는 종류 안이 아니라 **종류 사이**다 — 상태·전환·노드·문맥 data id를 한 집합으로 본다(binding 소스 id가 하나를 가리켜야 한다 — SRD20). 검사 순서는 상태 → 노드 → 전환 → 문맥 data(SR1a의 종류별 검사 순서 그대로, 각각 id 순)이고, 이미 나온 id를 다시 만난 쪽의 Kind·Name으로 Error `... {Kind} ({Name}) id {Id} is used twice`를 낸다. 문맥 data의 Kind 이름은 `context data`다. 찾기 테이블은 종류별 그대로다(`FindState`·`FindNode`·`FindTransition`과 이름 찾기 `FindContextData`).
- 수 상한은 6.5절 `StateTreeMaxDataViews`(문맥 + 외부)다. 넘으면 Error `State Tree ({Asset}) has more than {Limit} context and external data`와 `CapacityExceeded`.

`StateTreeDataSourceType`에 `ContextData`·`ExternalData`를 더한다(3.3절 — 저장하지 않는 값이라 뒤에 붙인다).

template 칸:

| 칸 | 뜻 |
|---|---|
| `ContextDataDescs()` | 문맥 data 서술(번호 순) |
| `ExternalDataDescs()` | 외부 data 서술(linker 순 — 6.4절) |
| `FindContextData(StringView name) → StateTreeIndex16` | 이름으로 번호(없으면 무효) |

### 6.4 외부 data와 linker

`StateTree/StateTreeLinker.h` — `StateTreeLinker`(UE `FStateTreeLinker`). 컴파일이 하나 만들고 노드 만들기 문맥 `StateTreeBuildContext::Linker()`와 스키마 `Link`에 준다. 컴파일 동안만 산다.

| 함수 | 뜻 |
|---|---|
| `Result<StateTreeExternalDataHandle> LinkExternalData(TypeId type, StateTreeExternalDataRequirement requirement)` | 외부 data 하나를 연결한다 |
| `template <class T> Result<StateTreeExternalDataHandle> LinkExternalData(requirement)` | `TypeIdOf<T>()`로 위를 부른다 |
| `uint32 FailureCount() const` | 지금까지 실패한 연결 수(UE `GetStatus`) |

- 규칙(UE `LinkExternalData` 순서):
  1. 형식이 등록되지 않았으면 Error `State Tree ({Asset}) external data type {Type} is not registered`, `NotFound`. Enum이면 Error `State Tree ({Asset}) external data type {Type} is not a class, interface or struct`, `TypeMismatch`. 그 밖의 열기 실패(종료 중 등)는 Error `... external data type {Type} can't be acquired ({Code})`와 그 오류다(문맥 data도 같은 꼴 `context data ({Name}) type {Type} can't be acquired ({Code})` — 이어 갈 수 없는 오류라 컴파일이 바로 실패한다).
  2. 스키마 `IsExternalItemAllowed`가 거짓이면 Error `State Tree ({Asset}) External data of type '{Type}' used by current node is not allowed by schema '{Schema}' (i.e. rejected by IsExternalItemAllowed)`, `InvalidArgument`.
  3. 같은 (형식, 요구) 서술이 있으면 그 번호, 없으면 끝에 더한다(UE `operator==` — 같은 형식이라도 요구가 다르면 다른 서술이다). handle은 `{ExternalData, 번호}`다. 번호는 외부 서술 안 상대값이고 문맥의 view 자리는 `문맥 data 수 + 번호`다(6.5절).
  4. 문맥 + 외부 수가 상한을 넘으면 6.3절 Error.
  실패하면 실패 수가 늘고 그 오류를 돌려준다. 첫 실패 코드를 기억한다.
- 판정은 노드 단위다: 컴파일이 노드 만들기 앞뒤의 실패 수를 비교한다. 늘었는데 노드가 실패를 무시하고 실행 노드를 돌려줬으면 Error `State Tree ({Asset}) node ({Node}) failed to resolve its references`와 그 노드 안 첫 연결 오류로 Fail한다(UE `:836`). 노드가 실패를 전파하면 3.7절 7의 "can't be created" Error다(같은 노드에 둘을 함께 내지 않는다). 앞 노드의 실패가 뒤 노드의 Error가 되지 않는다(UE는 첫 실패에서 멈추고, Rocks는 단계 안 Error를 모은다 — 3.7절).
- 스키마 `Link`는 모든 노드 뒤(전환 condition까지 — 노드 번호 순 끝)에 부른다(UE는 노드 → 스키마 순). 실패하거나 그 호출 안에서 실패 수가 늘면 Error `State Tree ({Asset}) schema failed to resolve its references`.
- 스키마는 `const`라 `Link`가 받은 handle을 저장하지 않는다(UE `Link`는 non-const로 스키마에 둔다). 스키마 연결은 그 외부 data를 template 서술에 넣어 수집을 강제하는 몫이다 — 그 값을 읽는 쪽(SR6 컴포넌트 수집기)은 형식으로 찾는다.
- 번호가 연결 순서로만 정해지고 연결은 노드 번호 순이므로 결정적이다(SRD2 (3)).

`StateTreeExternalDataHandle`(`StateTree/StateTreeExternalDataHandle.h`) = `{ StateTreeDataHandle data; TypeId type; StateTreeExternalDataRequirement requirement; }`. 실행 노드가 칸으로 쥔다(UE `TStateTreeExternalDataHandle<T, Requirement>` — Rocks는 형식을 값으로 쥐고 접근 때 확인한다).

### 6.5 data view와 실행 문맥 API

`StateTree/Execution/StateTreeDataView.h` — `StateTreeDataView`(UE `FStateTreeDataView`):

| 만들기 | 뜻 |
|---|---|
| `StateTreeDataView::Struct(const TypeLease& type, void* memory)` | 리플렉션 struct 값. type이 struct lease가 아니거나 memory가 null이면 Fatal(계약 위반) |
| `StateTreeDataView::Object(const TypeLease& type, ObjectHandle object)` | 객체. type은 그 객체의 클래스 lease다. 클래스 lease가 아니거나 handle이 null이면 Fatal. 노드는 handle로 Registry에서 빌린다(문맥은 객체 주소를 쥐지 않는다) |
| 기본값 | 빈 view(`IsValid()` 거짓) |

- view는 lease·값을 빌린다. 설정한 쪽이 그 실행 문맥보다 오래 살게 한다(태그 사전과 같은 규칙 — SRD36).
- **호환**(UE `IsCompatibleWith`): `type.IsA(desc.type)`이거나, desc 형식이 interface이고 view 클래스가 그것을 구현한다(`TypeLease::FindInterface`). struct view는 struct 서술에만, 객체 view는 클래스·interface 서술에만 맞는다(IsA가 종류를 넘지 않는다).

`StateTreeExecutionContext`에 더하는 함수:

| 함수 | 뜻 |
|---|---|
| `bool SetContextDataByName(StringView name, StateTreeDataView view)` | 이름의 문맥 data를 설정한다. 없는 이름이면 거짓(UE). 빈 view로 지운다 |
| `StateTreeDataView ContextDataByName(StringView name) const` | 없으면 빈 view |
| `bool AreContextDataViewsValid() const` | 필수는 설정되고 호환, 선택은 설정됐으면 호환(UE `:1327`) |
| `void SetExternalDataCollector(StateTreeExternalDataCollector* collector)` | 수집기(UE `SetCollectExternalDataCallback`). 갱신 중이면 Error `SetExternalDataCollector can't be called while the tree is updating ({Tree})` 뒤 무시(UE `ensure`). 수집기는 문맥보다 오래 산다 |
| `StateTreeExecutionContext(const StateTreeExecutionContext& parent, StateTreeInstanceData& data)` | 부모 문맥에서 만드는 문맥(UE 복사 생성자 `:1133-1162` — RunParallel task·콜백 안 새 문맥). 태그 사전·수집기를 넘기고, 두 template의 `SchemaType()`이 같으면 문맥 data view를 복사한다(번호가 같다). 다르면 Error `State Tree ({Tree}) can't share the context data of '{Parent}': their schemas don't match` 뒤 문맥 data는 빈 채다. 외부 data 수집 결과는 넘기지 않는다(새 문맥이 자기 template으로 수집한다 — UE와 같다). 같은 스키마 클래스라도 문맥 서술(수·형식·이름)이 다르면 Error `State Tree ({Tree}) can't share the context data of '{Parent}': their context data descriptions don't match` 뒤 빈 채다(조용히 일부만 넘기지 않는다) |

- 문맥 data 설정은 언제든 된다(UE). 수집 뒤 바꿔도 다음 검사(6.6절)가 다시 본다 — 문맥 data 검사는 수집 결과에 기억하지 않는다.

노드 콜백이 쓰는 함수:

| 함수 | 뜻 |
|---|---|
| `StateTreeDataView ExternalData(const StateTreeExternalDataHandle&)` | 수집한 view. 선택 data가 없으면 빈 view |
| `template <class T> T* ExternalDataAs(const StateTreeExternalDataHandle&)` | struct 외부 data를 T로. 선택 data가 없으면 nullptr |
| `ObjectHandle ExternalObject(const StateTreeExternalDataHandle&)` | 객체(클래스·interface 서술) 외부 data의 handle. 선택 data가 없으면 빈 handle |

- 무효 handle(기본값 — 연결하지 않은 칸)은 빈 view·nullptr·빈 handle이다(UE `GetExternalDataPtr`·`GetExternalDataView`). 이 판정은 아래 Fatal 검사보다 먼저다(콜백 밖에서도 빈 값).
- Fatal(계약 위반): 지금 콜백 중인 노드가 없음(UE `check(CurrentlyProcessedFrame)`), 이 문맥의 외부 data 수집이 성공하지 않음(콜백 밖·수집하지 않은 문맥), handle 종류가 `ExternalData`가 아니거나 번호가 template 서술 밖, `handle.type`이 그 서술 형식과 다름, `ExternalDataAs`에서 서술 종류가 Struct가 아니거나 `handle.type`이 `TypeIdOf<T>()`가 아님, `ExternalObject`에서 서술 종류가 Struct. 종류 검사는 template 서술의 `kind`로 해서 빈 선택 data에서도 잡는다.
- UE는 필수 data를 `GetExternalData`(참조)로, 선택 data를 `GetExternalDataPtr`로 나눠 assert한다. Rocks는 둘 다 포인터·handle을 돌려준다(필수는 수집 검사가 null이 아님을 보장한다).

수집기 interface `StateTree/Execution/StateTreeExternalDataCollector.h`(UE `FOnCollectStateTreeExternalData`):

```cpp
class StateTreeExternalDataCollector {
public:
    // descs 순서대로 out을 채운다(out 크기 = descs 크기, 처음은 모두 빈 view). 실패를 알리려면
    // 거짓 — 실행기는 따로 로그하지 않는다(UE: 오류 보고는 콜백 책임).
    virtual bool CollectExternalData(const StateTreeExecutionContext& context,
                                     const StateTreeTemplate& tree,
                                     Span<const StateTreeDataDesc> descs,
                                     Span<StateTreeDataView> out) noexcept = 0;
};
```

**view 저장**: 문맥이 고정 칸 `InlineArray<StateTreeDataView, StateTreeMaxDataViews>`를 가진다 — 앞은 문맥 data(template 수), 뒤는 수집한 외부 data다(UE `ContextAndExternalDataViews`). SR4d1b부터 칸은 `StateTreeMaxContextDataViews`(128)개이고 template마다의 외부 data가 이어 쌓인다. 외부 data view 자리는 `그 template 묶음의 시작 + 외부 번호`다(10.10절). 처음 쓸 때(설정·수집) 그 template의 수로 연다. 문맥마다 저장하므로 부모 문맥 없이 콜백 안에서 새로 만든 문맥(5.6절)은 문맥 data가 비어 있다 — 그 문맥은 부모 문맥 생성자로 만들거나 다시 설정한다. 실행 중 할당이 없다(SRD44).

### 6.6 수집과 검사 시점

`CollectActiveExternalData`(UE 같은 이름 — 문맥 private). frame이 없으면(Start의 시작 frame 앞 수집은 예외) 아무것도 보지 않고 성공한다 — UE는 frame마다 수집하므로 frame이 없는 tree(끝났거나 Stop된 tree)의 Tick·Stop은 수집기를 부르지 않는다.
1. **문맥 data 검사**(부를 때마다): `AreContextDataViewsValid`가 거짓이면 Error `State Tree ({Tree}) context data '{Name}' is missing or has an incompatible type`(번호 순 첫 서술 하나) 뒤 실패(Rocks가 더한 검사 — SRD45). 기억하지 않으므로 수집 뒤 문맥 data를 바꿔도 다음 호출이 다시 본다.
2. 이 문맥의 외부 수집 결과가 있으면 그 결과다(성공·실패 모두 — UE `CollectedExternalCache`는 실패도 남기고 문맥이 사는 동안 비우지 않는다. `:1749`의 마커 끄기 뒤에도 캐시가 같은 결과를 준다).
3. template 외부 서술이 없으면 성공(결과 기억).
4. 수집기가 없으면 Error `The StateTree asset has external data, expecting CollectExternalData delegate to be provided.`(UE `ensureMsgf` 문구) 뒤 view를 빈 채로 5로 간다(UE와 같다 — 필수가 있으면 5에서 실패, 선택뿐이면 성공).
5. 수집 동안 instance data에 수집 마커를 켠다. 수집기가 같은 instance data로 다른 문맥을 만들어 Start·Stop·Tick을 부르면 Error `State Tree ({Asset}) can't be updated while collecting external data` 뒤 Failed다(재진입 금지 — 그때 갱신 단계는 아직 Unset이다).
6. 수집기가 거짓을 돌려주면 실패. 아니면 서술마다 필수는 설정·호환, 선택은 설정됐으면 호환인지 본다. 하나라도 어기면 실패하고 외부 view를 모두 비운다(UE 되돌리기 `SetNum(BaseIndex)`). 결과를 기억한다.

부르는 자리(UE 그대로, 실패하면 Warning `{Function}: Failed to collect external data ({Tree})` 뒤 결과). 검사는 문맥 진입점이 아니라 실행 핵심의 Start·Stop·TickPrelude 안에 둬서 Start 안의 앞 실행 Stop과 Start·Tick 끝의 미룬 Stop도 같은 규칙을 탄다(같은 문맥이라 결과는 기억한 값이다):
- Start: 앞 실행 Stop(5.2절 3) → 실행 상태 되돌림(4a) → 시작 상태 찾기 → **수집**(UE `:1549` — 시작 frame 기준, 결과 Failed, 실행 상태는 시작 전) → frame 만들기(4b). 시작 상태를 못 찾으면 수집하지 않는다(UE `:1520-1529`가 먼저다).
- 앞 실행 Stop이 수집에 실패하면 그 Stop은 Failed로 끝나 나가기 콜백이 불리지 않고, 4a가 활성 자리를 소멸한다(UE `Stop()` 실패 뒤 `InstanceData.Reset`과 같은 결과). 그 뒤 Start 수집도 같은 결과로 실패한다.
- Stop: 처음(UE `:1689` — frame이 있을 때만. 실패면 Failed, 멈추지 않는다). 갱신 중 미룰 Stop도 먼저 수집한다(UE 순서 — 같은 문맥이면 기억한 결과).
- Tick·TickUpdateTasks·TickTriggerTransitions: prelude 처음(UE `:1763` — frame이 있을 때만. 실패면 Failed, 실행 상태는 그대로). Warning의 `{Function}`은 부른 함수 이름이다.

### 6.7 시험(SR2a)

새 파일 `StateTree/Tests/StateTreeDataCompileTests.cpp`·`StateTreeExecDataTests.cpp`(EngineTests). fixture에 시험 스키마 `state_tree_fixture::TestSchema`(허용하지 않을 노드 클래스·외부 형식·상태 종류·선택 방식, `allowTasksCompletion`, 문맥 서술 배열, `Link`에서 연결할 외부 형식(결과 무시)·`failLink` — 모두 `ROCKS_NATIVE` 칸)와 다른 스키마 클래스 `TestOtherSchema`, 외부 data를 둘까지 연결하는 task `TestExternalDataTask`(연결 형식·요구·실패 무시 칸, 실행 때 EnterState·Tick에서 시험 hook `TestDataCallback`을 부른다 — 시험이 외부 data를 읽거나 새 문맥을 만든다), 시험 형식(struct `TestContextValue`·파생 `TestDerivedContextValue`·무관 `TestOtherValue`, 객체 클래스 `TestContextObject`·파생 `TestDerivedContextObject`, interface `ITestContextInterface`와 구현 `TestInterfaceObject`, enum `TestContextEnum`)을 더한다. 기존 시험의 트리 만들기 도우미(`TreeScene::Tree`)는 모든 fixture 노드를 허용하는 시험 스키마(객체 이름 `Schema`)를 붙이고, `Tree(id, schemaType)`가 스키마 클래스를 고른다(빈 값은 스키마 없음).

| 시험 | 내용 |
|---|---|
| `StateTreeSchema_Compile` | 스키마 없음 Error(첫 검사), 허용하지 않는 노드 Error(그 노드는 만들지 않음 — 만들면 빈 포인터를 돌려주는 노드로 "can't be created"가 없음을 본다·생존 수), 상태 종류·선택 방식 제한 Error(둘 다 어기면 둘 다), `AllowTasksCompletion` 거짓이면 전역·상태 완료 방식 Any, template `SchemaType` |
| `StateTreeSchema_TasksCompletion`(ExecData 파일) | `AllowTasksCompletion` 거짓이면 에셋이 All이어도 task 하나의 완료로 상태가 끝나 성공 전환을 탐, 참이면 남음 |
| `StateTreeContextData_Compile` | 번호·handle·종류·이름 찾기, 빈 형식·미등록 형식·enum 형식·빈 이름·겹친 이름·빈 id Error, 종류 사이 id 겹침(문맥 data와 노드, 상태와 노드 — 뒤에 만난 쪽 문구를 서식된 본문으로 확인), 상한 |
| `StateTreeLinker_Link` | 같은 (형식, 요구) 하나로 합침, 요구가 다르면 둘, 연결 순서 번호, 미등록·스키마 거부 Error, 실패를 무시한 노드 Error와 그 뒤 정상 노드에는 Error 없음, 실패를 전파한 노드는 "can't be created"만, 스키마 Link 실패·스키마 안 연결 실패 Error, 상한(문맥 + 외부), 결정성 |
| `StateTreeExecData_ContextData` | 이름 설정·없는 이름 거짓·지우기, `AreContextDataViewsValid`(필수 빠짐·파생 형식·interface 구현·다른 형식·선택 빠짐), 필수 빠짐이면 Start·Tick·Stop이 Error·Warning 뒤 Failed이고 실행 상태가 그대로, 수집 뒤 필수 data를 지우면 다음 Tick이 Failed, 끝난 tree(frame 없음)의 Tick·Stop은 검사하지 않음 |
| `StateTreeExecData_ExternalData` | 수집기를 문맥마다 한 번 부름(Tick 여러 번·Stop 뒤 같은 문맥 Start 포함), 실패도 기억(같은 문맥 다음 Tick도 부르지 않고 Failed), 외부 서술 없으면 부르지 않음, 거짓·필수 빠짐·형식 다름이면 Failed와 외부 view 비움, 선택 빠짐은 성공하고 노드가 nullptr를 받음, 수집기 없음 Error(선택뿐이면 성공), 새 문맥은 다시 수집, 끝난 tree의 Tick·Stop은 부르지 않음, 시작 태그를 못 찾으면 부르지 않음, 노드가 struct·객체 외부 data를 읽음, 무효 handle은 nullptr, 갱신 중 수집기 설정 Error, 수집기 안 재진입 Start Error |
| `StateTreeExecData_ParentContext` | 부모 문맥 생성자가 문맥 data·수집기·태그 사전(Includes 시작 태그)을 넘김(같은 스키마), 스키마가 다르면 Error와 빈 문맥 data, 콜백 안 부모 문맥으로 만든 새 문맥의 Stop이 미뤄짐, 부모 없이 만든 새 문맥의 Stop은 필수 문맥 data 때문에 Failed |

### 6.8 앞 장 변경

- 3.3절: `StateTreeDataSourceType`에 `ContextData`·`ExternalData`.
- 3.4절: 에셋 칸 `schema`.
- 3.6절: `StateTreeBuildContext::Linker()`.
- 3.7절: 0단계(스키마 없음 → 문맥 data), 상태 만들기의 스키마 제한, 노드 만들기 전 노드 형식 허용, 노드 앞뒤 linker 실패 수 비교, 노드 끝 다음 스키마 `Link`, 완료 방식의 `AllowTasksCompletion`. id 검사(8)는 종류 사이 겹침으로 넓히고 문맥 data id를 더한다.
- 3.8절: template `SchemaType()`·`ContextDataDescs()`·`ExternalDataDescs()`·`FindContextData`.
- 4.2절: 문맥 data·외부 data·수집기 함수, 부모 문맥 생성자. 4.5·4.6·4.7절 수집 자리, 수집 중 재진입 Error.

### 6.9 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD41 | SR2를 SR2a(스키마·문맥·외부 data)·SR2b(property binding)·SR2c(매개변수·property ref)로 나눈다 | binding은 Core 경로 보강이 선행이고 크다. 매개변수는 binding 위에 선다 |
| SRD42 | 스키마는 에셋 하위 객체이고 없으면 컴파일 Error다. 노드 형식 허용·상태 종류·선택 방식 제한은 컴파일 Error다 | UE도 스키마 없음은 컴파일 실패다. UE는 노드 형식을 편집기에서만 막는다 — Rocks는 데이터가 다른 길로도 들어온다(SRD20) |
| SRD43 | data view는 TypeLease와 값(struct는 주소, 객체는 handle)을 빌린다. 호환은 lease `IsA`·interface 구현이다 | 실행기가 Registry 없이 형식을 확인한다. 문맥이 객체 주소를 쥐지 않는다(Borrow 밖 보관 금지) |
| SRD44 | 문맥·외부 data view는 문맥 안 고정 칸 64개다. 넘으면 컴파일 Error다. 여러 template을 함께 도는 문맥의 상한은 SRD88(10.10절)이 정한다 | 문맥은 호출마다 만든다 — 실행 중 할당이 없다. UE는 상한 없이 문맥마다 heap 배열을 만든다 |
| SRD45 | 실행기가 수집 때마다 필수 문맥 data를 검사한다(Start·Stop·Tick이 Failed, Error 로그). 외부 data 수집 결과는 UE처럼 문맥마다 한 번 기억한다(실패 포함) | UE는 쓰는 쪽(컴포넌트)이 `AreContextDataViewsValid`를 부르고, 빠지면 노드가 빈 view를 역참조한다. Rocks는 잘못된 view로 노드에 닿지 않게 막는다. 문맥 data 검사는 싸므로 기억하지 않아 수집 뒤 바꾼 값도 잡는다 |
| SRD46 | 중첩 실행은 부모 문맥 생성자로 문맥 data·수집기·태그 사전을 넘긴다(같은 스키마일 때). 수집 중 같은 instance data 재진입은 Error다 | UE 복사 생성자와 같다. 부모 없이 만든 문맥은 문맥 data가 없어 Stop도 수집 검사에서 실패한다(UE 순서 — 수집이 미루기보다 먼저) |
