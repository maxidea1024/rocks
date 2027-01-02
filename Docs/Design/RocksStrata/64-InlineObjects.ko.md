# Rocks Strata — 64. 속성 안에서 객체를 만들고 편집하기(상세 설계)

[목차](README.ko.md)

## 64. 속성 안에서 객체를 만들고 편집하기(IO 상세 설계)

객체 참조 속성에서 클래스를 고르면 그 객체를 에셋 안에 만들고, 만든 객체의 속성을 그 행 아래에서 고친다. UE의 `Instanced` 속성에 대응한다. 기록 생성과 삭제는 [63장](63-AssetSubobjects.ko.md)이 이미 한다. 이 장은 속성 표시, 편집 명령, Inspector의 행을 더한다.

상태: 개정 4(2027-01-03). IO1과 IO2의 코드와 시험을 씀(리뷰 반영, 빌드 전).

### 64.1 왜 필요한가

능력 효과의 `modifiers`, EQS의 `options`, IK Rig의 `solvers`처럼 에셋 안 객체를 담는 필드가 여럿이다. 에셋 창의 객체 참조 칸은 다른 에셋의 대표 객체만 고를 수 있어([29.7절](29-Inspector/29.07-Limits.ko.md)) 이런 필드는 채울 수 없다. 그래서 그 에셋 종류들은 만들기 메뉴에서 꺼 두었다([33장](33-AssetKinds.ko.md) 33.12절).

UE 5.8.4(f45729c0b6f0)에서 확인한 동작이다.

| UE 동작 | 근거 |
|---|---|
| 속성에 `EditInline`이 있거나, 그런 컨테이너의 원소이면 행이 클래스 콤보가 된다. `NoEditInline`이면 아니다 | `PropertyNode.cpp` 321–345 |
| 후보는 기대 클래스의 파생 가운데 `EditInlineNew`이고 Abstract·Hidden·HideDropDown·Deprecated가 아닌 것. 허용·금지 목록, interface, `ClassWithin` 조건도 본다 | `SPropertyEditorEditInline.cpp` 55–114 |
| 콤보는 지금 객체의 클래스 아이콘과 표시 이름을 보인다. 속성이나 그것을 담은 배열이 `NoClear`이면 None이 없다 | 같은 파일 135–200, 320–328 |
| 고르면 대상마다 새 객체를 만든다. Outer는 그 속성을 가진 객체다. 옛 객체는 임시 패키지로 옮긴다. 기본값에 같은 클래스의 객체가 있으면 그것을 본으로 쓴다 | `OnClassPicked` |
| 모든 대상의 값이 null이 아니면 그 객체의 속성이 행의 자식이다. 위 사슬에 이미 있는 객체면 펼치지 않는다 | `ItemPropertyNode.cpp` 419–467 |
| 자식은 범주 묶음으로 나뉜다. 클래스가 `CollapseCategories`면 묶음 없이 늘어놓는다 | `ObjectPropertyNode.cpp` 143–145, 695–757 |
| 원소를 지우거나 비우면 그 객체도 임시 패키지로 옮긴다. 원소를 복제하면 객체도 복제한다 | `PropertyHandleImpl.cpp` 1558–1611, 1854–1901, `PropertyNode.cpp` 4016–4030 |

### 64.2 결정

- **IO-D1 필드에 `Instanced`를 적는다.** `ROCKS_PROPERTY(Edit, Instanced, Category = "Modifiers") ObjectRefArray<EffectModifier> modifiers;`. 타입만 보고 정하지 않는다. 에셋 안의 다른 객체를 **가리키기만** 하는 필드와 구별할 수 없기 때문이다. 받는 곳은 `ObjectRef` 필드, `ObjectRefArray`, 값이 `ObjectRef`인 Map이다. struct의 멤버에도 적을 수 있다(`WorldConditionQuery::conditions`). 약한 참조와 Soft 참조는 받지 않는다. 기대 타입이 `Asset`의 파생이면 오류다(에셋은 패키지마다 하나). `Subobject` 필드에도 쓸 수 없다(그 객체는 타입이 만든다). MetaCompiler가 본다.
- **IO-D2 클래스 쪽 표시는 두지 않는다.** UE `EditInlineNew`의 몫은 후보 거르기다. Rocks는 후보를 기대 타입의 파생 가운데 만들 수 있는 것으로 정한다: Abstract, Deprecated, Transient, `HiddenInPicker`, 에셋, World 장부 타입은 뺀다. `AllowedTypes`·`ExcludedTypes`·`MustImplement`도 본다. 배열 필드의 `NoClear`는 UE처럼 원소에도 듣는다. 클래스의 `Within`(UE `ClassWithin`)에 대상의 타입이 맞는지도 본다.
- **IO-D3 클래스 지정자 `CollapseCategories`를 더한다.** UE와 이름과 뜻이 같다. UE처럼 상속하지 않는다(`ObjectMacros.h` 292행 `CLASS_Inherit`에 없고 스크립트 클래스만 물려받는다, 302행). Sparks 클래스는 물려받는다.
- **IO-D4 Outer는 필드를 가진 객체다.** 안쪽 객체의 필드에서 만든 객체는 그 안쪽 객체의 Outer 아래에 있다. 바깥 객체를 지우면 함께 지워진다.
- **IO-D5 이름은 `{클래스 이름}_{번호}`다.** 번호는 그 Outer 아래에서 쓰지 않는 가장 작은 수다.
- **IO-D6 같은 클래스를 다시 골라도 새로 만든다.** 값이 클래스 기본값으로 돌아간다. 기본값이 null인 필드에서 UE와 같다. 기본값에 객체가 든 필드(UE가 그것을 본으로 쓰는 경우)는 Rocks에서 타입이 선언한 하위 객체이고, `Instanced`를 적을 수 없다.
- **IO-D7 참조가 끊긴 객체는 명령이 지운다.** 64.4절이다. 지우는 조건은 셋 모두다: 이 명령 전에 대상의 `Instanced` 필드에서 닿았고, 명령 뒤에는 닿지 않으며, 밖에서 강한 참조로 가리키는 객체가 없다. 마지막 조건이 틀리면 객체를 남긴다. 아직 쓰는 곳이 있다. **한계:** 남긴 객체를 가리키던 마지막 참조가 `Instanced`가 아닌 필드이면, 나중에 그것을 비워도 객체는 파일에 남는다.
- **IO-D8 여러 대상은 UE처럼 함께 다룬다.** 고르면 대상마다 하나씩 만든다. 모든 대상에 객체가 있으면 공통 기반 타입의 속성을 보인다. 하나라도 비었으면 펼치지 않는다.
- **IO-D9 두 곳이 한 객체를 나눠 갖지 못한다.** `SetProperty`가 `Instanced` 필드에 쓸 수 있는 값은 null과, Outer가 그 대상인 객체뿐이다. 그 밖은 InvalidValue다. 참조는 값을 끌 일이 없으므로 끌기의 시작은 거부한다(NotEditable). 지금 에이전트의 쓰기 도구는 `SetProperty`를 부르므로 이 규칙에 걸리고, 객체를 만들 수는 없다. 에이전트의 만들기 도구는 IO6이다.
- **IO-D10 새 객체를 고치는 등록 함수를 둔다.** 새 SmartObject 슬롯은 겹치지 않는 id가 있어야 하고 복제한 슬롯은 새 id를 받아야 한다. 기능 모듈이 `InlineObjectInitializers`에 타입과 함수를 등록하면, 만들기와 복제가 참조를 쓰기 전에 부른다. 파생 타입에는 기반의 함수도 기반부터 차례로 부른다.

### 64.3 편집 명령

```text
// path(Instanced인 객체 참조 필드·배열 원소·Map 값)에 type의 새 객체를 넣는다. type이 0이면 비운다.
CommandResult EditCommands::SetInlineObject(const CommandHeader&, Span<const ObjectHandle> targets,
                                            PropertyPath path, TypeId type, StringView title = {});
```

검사는 `SetInstancedType`과 같은 차례다: 문서, 대상, 필드, 값 모양, 타입, 원소 번호나 키, 판 번호. 타입이 후보 조건(IO-D2)에 맞지 않으면 InvalidValue다. `Instanced`가 아닌 필드면 TypeMismatch다. 비우기는 `NoClear` 필드에서 거부한다.

하는 일은 Transaction 하나다(제목 "Set Class").

1. 대상마다 객체를 만든다. 타입, 이름, 자리는 첫 객체를 만들기 전에 모든 대상에 대해 본다.
2. `EditObjects` 한 번으로 모든 대상의 참조를 바꾼다.
3. 끊긴 객체를 지운다(64.4절). 지우기가 마지막이라 되돌리기가 객체를 먼저 되살린다.

실패하면 이 명령이 연 Transaction이 가장 바깥일 때만 그것을 취소한다. 바깥 Transaction 안이면 취소가 바깥의 일까지 되돌리므로 쓸 수 없다. 이때는 1과 2에서 만들었지만 아무 대상도 가리키지 않는 객체를 같은 Transaction에서 지운다. 그러지 않으면 저장이 그 객체까지 파일에 쓴다.

만들고 지우는 일은 문서가 준다. `EditDocument`에 가상 함수 `InlineObjects()`를 두고 `InlineObjectEdits`를 돌려준다(없으면 null — 명령은 Unsupported). 에셋 문서의 구현은 63장의 진입점을 부른다. World 문서의 구현(IO5)은 40.13절의 진입점을 부른다. 명령은 문서의 종류를 모른다.

```text
class InlineObjectEdits {
    virtual Result<ObjectHandle> Create(ObjectHandle outer, Guid field, TypeId type, StringView name) = 0;
    virtual Result<ObjectHandle> Duplicate(ObjectHandle source, Guid field, StringView name) = 0;
    virtual Result<void> Destroy(Span<const InlineObjectRemoval> objects) = 0;
};
```

`field`는 대상의 **최상위** 필드 id다(경로의 첫 단계). 63장의 담는 자리가 최상위 필드만 받는다.

`Duplicate`는 63장에 새 진입점 `DuplicateAssetSubobjectRecorded`를 더해 만든다. 객체와 그 안의 객체를 메모리 그래프로 저장하고 새 이름으로 읽는다. 사본 안끼리의 참조는 사본을 가리키고 밖을 가리키는 참조는 그대로다. 59장의 `DuplicateGraph`는 World를 받으므로 Registry만 받는 부분을 꺼내 함께 쓴다.

### 64.4 끊긴 객체 지우기

참조가 끊기는 명령은 `SetInlineObject`만이 아니다. 명령마다 따로 적지 않고 도우미 `InlineObjectSweep` 하나가 쓰기 앞뒤를 견준다.

| 경로 | 지우기 |
|---|---|
| `SetInlineObject`, `EditContainer`, `ResetToDefault`, `SetProperty`, `EditFields` | 도우미가 지운다 |
| `EditRecorded`, `RecordObject`를 직접 부르는 코드, `PressButton` | 지우지 않는다. 무엇을 쓸지 명령이 모른다. 그 코드가 63장의 진입점을 부른다 |

`InstancedStruct`와 `Optional`은 강한 참조를 담을 수 없어 해당하지 않는다.

- 명령이 건드리는 최상위 필드의 타입 안에 `Instanced` 필드가 있을 때만 일한다. 없으면 비용이 없다.
- 쓰기 전에 대상의 그 필드에서 `Instanced` 참조를 모은다. struct, 배열, Map 안도 본다. 안쪽 객체의 필드로는 내려가지 않는다. 그 객체가 지워지면 안의 것도 함께 지워진다.
- 쓴 뒤 다시 모아 빠진 것이 후보다. Outer가 대상이 아니거나 타입이 선언한 하위 객체면 뺀다. 쓰기가 일부만 성공했어도 실제로 빠진 것만 후보다.
- **남길 것을 가린다.** 63장의 지우기는 하나라도 걸리면 모두 거부하므로 먼저 거른다. 후보 밖에서 강하게 가리키는 후보를 남기고, 남긴 것에서 닿는 후보도 남긴다. 더 바뀌지 않을 때까지 되풀이한다. 열린 객체 전체를 도는 조회(`CollectStrongReferrers`)는 후보 전체에 한 번만 부르고, 찾은 필드를 읽어 어느 후보를 가리키는지 안다. 필드로 설명되지 않는 참조가 섞였을 때만 후보마다 `FindStrongReferrers`를 부른다.
- **지울 것끼리의 참조는 먼저 비운다.** 서로 가리키는 형제는 63장이 거부한다. 같은 Transaction에서 기록하며 null로 쓴 뒤(`TransactionHistory::CutStrongReferences`) 지운다.
- **지우기가 실패하면** 이 명령의 Transaction이 가장 바깥일 때는 전체를 취소하고 실패를 돌려준다. 바깥 Transaction 안이면 객체를 남기고 Warning을 적는다.

원소 복제는 반대로 사본의 참조를 새 객체로 바꾼다. 강한 참조를 담은 struct 원소는 지금 복제할 수 없으므로 `ObjectRefArray`의 원소만 해당한다. `Duplicate`로 만든 객체를 새 자리에 쓴다. 사본을 만들지 못했거나 아무 대상도 쓰지 못했으면 이 명령이 연 Transaction을 통째로 취소한다. 바깥 Transaction 안이면 사본만 지운다.

대상 하나가 다른 대상의 안쪽 객체이면 끊긴 객체 안에 또 끊긴 객체가 있을 수 있다. 안쪽 것은 바깥 것과 함께 지워지므로 따로 지우지 않고, 안쪽 것을 남겨야 하면 바깥 것도 남긴다.

**기본값으로 되돌리기.** 강한 참조의 배열과 Map은 코어가 통째로 되돌리지 못한다([값 통째 되돌리기](../WholeValueRevert.ko.md) B9n8). `Instanced` 배열과 Map은 기본값이 비어 있으면 비우기로 처리한다. 기본값에 객체가 든 것은 타입이 만드는 객체라 여기에 오지 않는다. 그 밖에는 지금처럼 실패를 알린다.

### 64.5 Inspector

- **행.** 마디 종류는 `Value` 그대로이고 표시 `inlineObject`를 더한다(`InspectorNodeKind::Instanced`는 InstancedStruct의 것이다). 값 칸은 클래스 콤보다(`InlineObjectValueEditor.cpp`). 부품은 클래스 참조 칸(`ClassValueEditor`)과 같다. 검색 칸이 있는 UE의 클래스 나무로 바꾸는 일은 두 칸을 함께 Strata가 한다.
- **값의 다름.** 대상마다 객체가 다르므로 handle이 아니라 클래스를 견준다. 클래스가 다르면 "Multiple Values"다. 검색 글자도 클래스 이름이다.
- **자식.** 짓는 쪽이 원본에 안쪽 객체를 묻는다(`InspectorQueries::inlineObjects`). 원본은 대상마다 참조를 읽어 모두 객체가 있으면 대상 묶음을 하나 더 만들고 공통 타입을 준다. 자식 마디의 경로는 그 묶음의 객체가 기준이다. 들여쓰기는 지금 행의 깊이 값을 그대로 쓴다.
- **묶음의 저장.** 짓는 동안 늘어나므로 `inlineGroups_`에 `UniquePtr`로 따로 둔다. 짓는 쪽이 `groups_`의 타입을 포인터로 쥐고 있고, 안쪽의 안쪽을 지을 때 바깥 단계도 자기 묶음을 쥐고 있어 주소가 바뀌면 안 된다. 번호는 `groups_` 다음부터다.
- **번호로 찾는 곳을 하나로 모은다.** 지금 `TargetsOf`와 `GroupType`은 모르는 번호에 보기 대상을 돌려준다. 그대로 두면 안쪽 행이 바깥 객체에 쓴다. 모르는 번호는 빈 목록이고, 모든 묶음을 도는 함수 하나를 둔다. 고칠 곳은 `TargetsOf`, `GroupType`, `ClearTable`, `HasMissingTargets`, `InspectorSourceDefaults.cpp`의 반복 넷(행 hook, 타입 잠금, 기본값 읽기 둘)이다.
- **기본값.** 안쪽 행도 저장 차이의 단위다. `MarkResettable`이 조상을 오를 때 묶음이 달라지는 곳에서 멈춘다. 기준값은 안쪽 객체의 클래스 기본값이다.
- **범주.** 안쪽 객체의 필드는 범주 묶음 아래에 놓인다. `CollapseCategories`면 바로 아래다. 지금의 범주 짓기는 모든 source와 배치 행을 함께 보므로 쓰지 않고, 객체 하나만 보는 함수를 따로 둔다.
- **키와 펼침 기억.** 안쪽 마디의 키 씨앗은 묶음 번호가 아니라 부모 행의 키다. 번호는 짓는 차례로 정해져 앞 원소를 지우면 밀린다. persistId는 부모 행의 것에 이어 붙인다.
- **순환.** 위 사슬에 있는 객체면 자식이 없다.
- **다시 짓기.** 읽을 때 대상마다 참조를 지을 때와 먼저 견준다. 다르면 나머지를 읽지 않고 표를 다시 짓는다. 실행 취소로 객체가 없어지거나 돌아온 것도 이것으로 안다.
- **클래스 배치.** 안쪽 객체에는 클래스 배치(`InspectorClassLayouts`)를 쓰지 않는다. UE도 속성 타입의 사용자 정의만 쓴다.
- **복사와 붙여넣기**는 하지 않는다. struct와 컨테이너의 복사가 생길 때 함께 한다(29.7절).

### 64.6 필드에 적기

`Instanced`를 적을 필드다. 구현할 때 헤더마다 다시 확인한다. 다른 에셋을 가리키는 필드(`cost`, `overflowEffects`, `rig`, `blackboardAsset` 등)에는 적지 않는다.

| 에셋 | 적을 필드 |
|---|---|
| AbilityEffect | `duration`, `maxDuration`, `modifiers`, `executions`, `cues`, `rules`와 그 안쪽의 `magnitude`, `calculation`, `execution`, `captureModifiers`, `links`, `onApplied`, `grants`, `conditions` |
| AbilityCue | `executed`, `started`, `loop`, `removed` |
| TagEffectTable | `entries` |
| EnvQuery | `options`, `generator`, `tests`, 합성 생성기의 `generators` |
| IkRig | `solvers` |
| PoseRetarget | `steps`, `goalSteps` |
| GameFeatureData | `actions` |
| SmartObject | `slots`, `defaultBehaviors`, `conditionSchema`, 슬롯의 `behaviors`, `WorldConditionQuery::conditions` |

적지 않는 것:

- 다른 에셋을 가리키는 필드: `cost`, `cooldown`, `overflowEffects`, `onCompleteAlways`, `onExpired`, `onRemovedEarly`, `EffectLink::effect`, `EffectAbilityGrant::ability`, `TagEffectEntry`의 효과 목록 둘, `rig`, `sourceRig`, `targetRig`, `blackboardAsset`.
- 가리키기만 하는 필드: `SmartObjectParameterBinding::target`.
- BehaviorTree와 StateTree: UE에서 전용 그래프와 트리 편집기가 만든다.
- Font의 보조 typeface: 전용 편집기가 스스로 지운다. 적으면 도우미와 두 번 지운다.

**UE와 다른 점.** UE의 EQS는 전용 그래프 편집기로 고치고 속성 창에서는 만들지 못한다. Rocks에는 아직 그 편집기가 없어 속성 창에서 만들게 한다. 편집기가 생기면 다시 정한다.

그다음 이 종류들의 만들기를 켠다. 33.12절 16은 만든 그대로 쿠킹을 통과하는 종류만 켠다. 안을 채울 방법이 생긴 종류는 Pose Retarget처럼 예외로 켤 수 있게 그 절과 `CreatedAssetCookTests`의 목록을 함께 고친다. 종류마다 만든 그대로의 쿠킹 결과를 적고, 저장까지 거부되는 종류는 켜지 않는다.

### 64.7 시험

- ToolTests: `Instanced`를 받는 필드와 거부하는 필드(값 타입, 약한 참조, 에셋 타입, `Subobject`), `CollapseCategories`의 위치와 상속하지 않음.
- EditorTests 명령(`InlineObjectCommandTests`): 만들기, 바꾸기, 비우기, 같은 클래스 다시 고르기, 배열 원소, Map 값, 안쪽의 안쪽. 저마다 undo와 redo를 두 번씩 하고 저장한 파일의 객체 수를 센다. 거부: 후보가 아닌 타입, `NoClear` 비우기, 읽기 전용, `Instanced`가 아닌 필드. 거부한 뒤에는 객체 수와 기록이 그대로다. 바깥 Transaction 안에서 둘째 대상의 만들기가 실패하면 첫째 객체도 남지 않는다. `SetProperty`로 다른 객체의 안쪽 객체를 넣으면 거부한다.
- EditorTests 지우기(`InlineObjectSweepTests`): 원소 지우기, 비우기, 기본값이 빈 배열의 되돌리기, 다른 곳에서 가리키는 객체와 거기서 닿는 객체는 남고 나머지는 지워짐, 서로 가리키는 형제, 등록 함수가 새 객체와 사본에 불림, 원소 복제는 새 객체이고 안끼리의 참조가 사본을 가리킴.
- EditorTests Inspector(`InspectorInlineObjectTests`): 자식 행의 값 읽기와 쓰기, 여러 대상(같은 클래스, 다른 클래스, 하나가 빔), 범주 묶음, 순환, 바깥과 안쪽의 타입이 같을 때 안쪽에만 씀, 앞 원소를 지워도 뒤 원소의 키가 그대로, 기본값으로 되돌리기, undo 뒤 다시 짓기, 펼침 기억.
- 화면: 능력 효과 에셋을 만들어 `modifiers`를 채우고 UE의 Gameplay Effect 창과 견준다.

### 64.8 단계

| 단계 | 내용 |
|---|---|
| IO1 | `Instanced`와 `CollapseCategories`(MetaCompiler, `EditorMetadata.h`, EditorMetadata 문서의 표. 그 문서 2.10절은 `Instanced`를 쓰지 않는다고 적고 있어 함께 고친다) |
| IO2 | `InlineObjectEdits`, `SetInlineObject`, `InlineObjectSweep`, `InlineObjectInitializers`, `DuplicateAssetSubobjectRecorded` |
| IO3 | Inspector의 행과 자식 |
| IO4 | 필드에 적고 만들기 메뉴를 켬 |
| IO5 | World 문서(컴포넌트와 Actor의 `Instanced` 필드) |
| IO6 | 에이전트의 만들기 도구 |

### 64.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2027-01-03 | 첫 판 |
| 2 | 2027-01-03 | 교차 검증 반영: 바깥 Transaction 안의 실패, 지울 것 거르기, 묶음 번호로 찾는 곳, 안쪽 행의 키와 기본값, 배열 되돌리기, 소유 규칙(IO-D9), 새 객체 등록 함수(IO-D10), 적을 필드의 표 |
| 3 | 2027-01-03 | IO2를 쓰며 고침: `Within` 조건, 끌기 시작 거부, 남길 것을 가리는 조회와 참조 끊기에 쓰는 함수 |
| 4 | 2027-01-03 | IO2 코드 리뷰 반영: 실패한 복제는 기록을 남기지 않음, 서로 안에 든 대상, 정적 배열(`ObjectRef<T> x[2]`)의 원소도 명령이 받음 |
