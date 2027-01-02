# Rocks Strata — 64. 속성 안에서 객체를 만들고 편집하기(상세 설계)

[목차](README.ko.md)

## 64. 속성 안에서 객체를 만들고 편집하기(IO 상세 설계)

객체 참조 속성에서 클래스를 고르면 그 객체를 에셋 안에 만들고, 만든 객체의 속성을 그 행 아래에서 고친다. UE의 `Instanced` 속성에 대응한다. 기록 생성과 삭제는 [63장](63-AssetSubobjects.ko.md)이 이미 한다. 이 장은 속성 표시, 편집 명령, Inspector의 행을 더한다.

상태: 개정 1(2027-01-03 — 설계, 구현 전).

### 64.1 왜 필요한가

능력 효과의 `modifiers`, EQS의 `options`, IK Rig의 `solvers`처럼 에셋 안 객체를 담는 필드가 여럿이다. 에셋 창의 객체 참조 칸은 다른 에셋의 대표 객체만 고를 수 있어([29.7절](29-Inspector/29.07-Limits.ko.md)) 이런 필드는 채울 수 없다. 그래서 그 에셋 종류들은 만들기 메뉴에서 꺼 두었다([33장](33-AssetKinds.ko.md) 33.12절).

UE 5.8.4(f45729c0b6f0)에서 확인한 동작이다.

| UE 동작 | 근거 |
|---|---|
| 속성에 `EditInline`이 있거나, 그런 컨테이너의 원소이면 행이 클래스 콤보가 된다 | `PropertyNode.cpp` 336–345 |
| 후보는 기대 클래스의 파생 가운데 `EditInlineNew`이고 Abstract·Hidden·HideDropDown·Deprecated가 아닌 것. 허용·금지 목록과 interface 조건도 본다 | `SPropertyEditorEditInline.cpp` 55–114 |
| 콤보는 지금 객체의 클래스 아이콘과 표시 이름을 보인다. `NoClear`가 아니면 None이 있다 | 같은 파일 135–200, 347 |
| 고르면 대상마다 새 객체를 만든다. Outer는 그 속성을 가진 객체다. 옛 객체는 임시 패키지로 옮긴다 | `OnClassPicked` |
| 모든 대상의 값이 null이 아니면 그 객체의 속성이 행의 자식이다. 위 사슬에 이미 있는 객체면 펼치지 않는다 | `ItemPropertyNode.cpp` 419–467 |
| 자식은 범주 묶음으로 나뉜다. 클래스가 `CollapseCategories`면 묶음 없이 늘어놓는다 | `ObjectPropertyNode.cpp` 143–145, 695–757 |
| 원소를 지우거나 비우면 그 객체도 임시 패키지로 옮긴다. 원소를 복제하면 객체도 복제한다 | `PropertyHandleImpl.cpp` 1558–1611, 1854–1901, `PropertyNode.cpp` 4016–4030 |

### 64.2 결정

- **IO-D1 필드에 `Instanced`를 적는다.** `ROCKS_PROPERTY(Edit, Instanced, Category = "Modifiers") ObjectRefArray<EffectModifier> modifiers;`. 타입만 보고 정하지 않는다. 에셋 안의 다른 객체를 **가리키기만** 하는 필드와 구별할 수 없기 때문이다. 받는 곳은 `ObjectRef` 필드, `ObjectRefArray`, 값이 `ObjectRef`인 Map이다. 약한 참조와 Soft 참조는 받지 않는다. 기대 타입이 `Asset`의 파생이면 오류다(에셋은 패키지마다 하나). `Subobject` 필드에도 쓸 수 없다(그 객체는 타입이 만든다). MetaCompiler가 본다.
- **IO-D2 클래스 쪽 표시는 두지 않는다.** UE `EditInlineNew`의 몫은 후보 거르기다. Rocks는 후보를 기대 타입의 파생 가운데 만들 수 있는 것으로 정한다: Abstract, Deprecated, Transient, `HiddenInPicker`, 에셋, World 장부 타입은 뺀다. `AllowedTypes`·`ExcludedTypes`·`MustImplement`도 본다.
- **IO-D3 클래스 지정자 `CollapseCategories`를 더한다.** UE와 이름과 뜻이 같다. UE처럼 상속하지 않는다(`ObjectMacros.h` 292행 `CLASS_Inherit`에 없고 스크립트 클래스만 물려받는다, 302행). Sparks 클래스는 물려받는다.
- **IO-D4 Outer는 필드를 가진 객체다.** 안쪽 객체의 필드에서 만든 객체는 그 안쪽 객체의 Outer 아래에 있다. 바깥 객체를 지우면 함께 지워진다.
- **IO-D5 이름은 `{클래스 이름}_{번호}`다.** 번호는 그 Outer 아래에서 쓰지 않는 가장 작은 수다.
- **IO-D6 같은 클래스를 다시 골라도 새로 만든다.** 값이 기본값으로 돌아간다. UE와 같다.
- **IO-D7 참조가 끊긴 객체는 명령이 지운다.** 64.4절이다. 지우는 조건은 셋 모두다: 이 명령 전에 대상의 `Instanced` 필드에서 닿았고, 명령 뒤에는 닿지 않으며, 밖에서 강한 참조로 가리키는 객체가 없다. 마지막 조건이 틀리면 객체를 남긴다. 아직 쓰는 곳이 있다.
- **IO-D8 여러 대상은 UE처럼 함께 다룬다.** 고르면 대상마다 하나씩 만든다. 모든 대상에 객체가 있으면 공통 기반 타입의 속성을 보인다. 하나라도 비었으면 펼치지 않는다.

### 64.3 편집 명령

```text
// path(Instanced인 객체 참조 필드·배열 원소·Map 값)에 type의 새 객체를 넣는다. type이 0이면 비운다.
CommandResult EditCommands::SetInlineObject(const CommandHeader&, Span<const ObjectHandle> targets,
                                            PropertyPath path, TypeId type, StringView title = {});
```

검사는 `SetInstancedType`과 같은 차례다: 문서, 대상, 필드, 값 모양, 타입, 원소 번호나 키, 판 번호. 타입이 후보 조건(IO-D2)에 맞지 않으면 InvalidValue다. `Instanced`가 아닌 필드면 TypeMismatch다. 비우기는 `NoClear` 필드에서 거부한다.

하는 일은 Transaction 하나다(제목 "Set Class").

1. 대상마다 객체를 만든다. 하나라도 실패하면 쓰지 않고 Transaction을 되돌린다.
2. `EditObjects` 한 번으로 모든 대상의 참조를 바꾼다.
3. 끊긴 객체를 지운다(64.4절). 지우기가 마지막이라 되돌리기가 객체를 먼저 되살린다.

만들고 지우는 일은 문서가 준다. `EditDocument`에 가상 함수 `InlineObjects()`를 두고 `InlineObjectEdits`를 돌려준다(없으면 null — 명령은 Unsupported). 에셋 문서의 구현은 63장의 진입점을 부른다. World 문서의 구현(IO5)은 40.13절의 진입점을 부른다. 명령은 문서의 종류를 모른다.

```text
class InlineObjectEdits {
    virtual Result<ObjectHandle> Create(ObjectHandle outer, Guid field, TypeId type, StringView name) = 0;
    virtual Result<ObjectHandle> Duplicate(ObjectHandle source, Guid field, StringView name) = 0;
    virtual Result<void> Destroy(Span<const InlineObjectRemoval> objects) = 0;
};
```

`Duplicate`는 63장에 새 진입점 `DuplicateAssetSubobjectRecorded`를 더해 만든다. 객체와 그 안의 객체를 메모리 그래프로 저장하고 새 이름으로 읽는다. 사본 안끼리의 참조는 사본을 가리키고 밖을 가리키는 참조는 그대로다. 59장의 `DuplicateGraph`는 World를 받으므로 Registry만 받는 부분을 꺼내 함께 쓴다.

### 64.4 끊긴 객체 지우기

참조가 끊기는 명령은 `SetInlineObject`만이 아니다. 원소 지우기, 비우기, 기본값으로 되돌리기, InstancedStruct의 형 바꾸기, Optional 끄기가 모두 그렇다. 명령마다 따로 적지 않고 도우미 `InlineObjectSweep` 하나가 쓰기 앞뒤를 견준다.

- 명령이 건드리는 최상위 필드의 타입 안에 `Instanced` 필드가 있을 때만 일한다. 없으면 비용이 없다.
- 쓰기 전에 대상의 그 필드에서 `Instanced` 참조를 모은다. struct, 배열, Map, Optional, InstancedStruct 안도 본다. 안쪽 객체의 필드로는 내려가지 않는다. 그 객체가 지워지면 안의 것도 함께 지워진다.
- 쓴 뒤 다시 모아 빠진 것을 찾는다. Outer가 대상이 아니거나 타입이 선언한 하위 객체면 뺀다.
- 밖에서 가리키는 강한 참조가 있으면 남긴다.
- 쓰기가 일부만 성공했어도 실제로 빠진 것만 지운다.

원소 복제는 반대로 사본의 참조를 새 객체로 바꾼다. 복제한 뒤 새 원소 안의 `Instanced` 참조마다 `Duplicate`를 부르고 그 자리에 쓴다.

에이전트의 명령도 같은 길을 지나므로 따로 할 일이 없다.

### 64.5 Inspector

- **행.** 마디 종류는 `Value` 그대로이고 `Instanced` 표시를 더한다. 값 칸은 클래스 콤보다(`InlineObjectValueEditor.cpp`). 아이콘과 클래스 표시 이름을 보이고, 대상마다 클래스가 다르면 "Multiple Values"다. 후보와 찾기는 클래스 참조 칸(`ClassValueEditor`)과 같은 부품을 쓴다.
- **자식.** 짓는 쪽이 원본에 안쪽 객체를 묻는다(`InspectorQueries::inlineObjects`). 원본은 대상마다 참조를 읽어 모두 객체가 있으면 대상 묶음을 하나 더 만들고 공통 타입을 준다. 자식 마디의 경로는 그 묶음의 객체가 기준이다. 읽기, 쓰기, 조건, 기본값, 후보는 이미 묶음을 기준으로 일하므로 그대로 쓴다.
- **묶음의 저장.** 짓는 동안 늘어나는 묶음은 `inlineGroups_`에 따로 둔다. 짓는 쪽이 `groups_` 안의 타입을 포인터로 쥐고 있어 그 배열은 늘릴 수 없다. 번호는 `groups_` 다음부터다.
- **범주.** 안쪽 객체의 필드는 범주 묶음 아래에 놓인다. `CollapseCategories`면 바로 아래다.
- **키와 펼침 기억.** 자식의 키와 persistId는 부모 행의 것에 이어 붙인다. 같은 클래스의 원소 둘이 섞이지 않는다.
- **순환.** 위 사슬에 있는 객체면 자식이 없다.
- **다시 짓기.** 읽을 때 대상마다 참조를 지을 때와 견준다. 다르면 표를 다시 짓는다. 실행 취소로 객체가 없어지거나 돌아온 것도 이것으로 안다.
- **클래스 배치.** 안쪽 객체에는 클래스 배치(`InspectorClassLayouts`)를 쓰지 않는다. UE도 속성 타입의 사용자 정의만 쓴다.
- **복사와 붙여넣기**는 하지 않는다. struct와 컨테이너의 복사가 생길 때 함께 한다(29.7절).

### 64.6 필드에 적기

`Instanced`를 적을 필드다. 구현할 때 헤더마다 다시 확인한다. 다른 에셋을 가리키는 필드(`cost`, `overflowEffects`, `rig`, `blackboardAsset` 등)에는 적지 않는다.

| 에셋 | 필드 |
|---|---|
| AbilityEffect | `duration`, `maxDuration`, `modifiers`, `executions`, `cues`, `rules`와 그 안쪽의 `magnitude`, `calculation`, `execution`, `captureModifiers`, `links`, `onApplied`, `grants`, `conditions` |
| AbilityCue | `executed`, `started`, `loop`, `removed` |
| TagEffectTable | `entries` |
| EnvQuery | `options`, `generator`, `tests`, 합성 생성기의 `generators` |
| IkRig | `solvers` |
| SmartObject, GameFeatureData, PoseRetarget | 헤더를 보고 정한다 |
| BehaviorTree, StateTree | 적지 않는다. UE에서도 전용 그래프와 트리 편집기가 만든다 |

그다음 이 종류들의 만들기를 켠다. 빈 에셋이 쿠킹되지 않는 종류는 사용자가 채운 뒤 저장할 수 있으므로 막을 까닭이 아니다. 저장까지 거부되는 종류는 따로 판단한다.

### 64.7 시험

- ToolTests: `Instanced`를 받는 필드와 거부하는 필드(값 타입, 약한 참조, 에셋 타입, `Subobject`), `CollapseCategories`의 위치와 상속하지 않음.
- EditorTests 명령(`InlineObjectCommandTests`): 만들기, 바꾸기, 비우기, 같은 클래스 다시 고르기, 배열 원소, Map 값, 안쪽의 안쪽. 저마다 undo와 redo를 두 번씩 하고 저장한 파일의 객체 수를 센다. 거부: 후보가 아닌 타입, `NoClear` 비우기, 읽기 전용, `Instanced`가 아닌 필드. 거부한 뒤에는 객체 수와 기록이 그대로다.
- EditorTests 지우기(`InlineObjectSweepTests`): 원소 지우기, 비우기, 기본값으로 되돌리기, 다른 곳에서 가리키는 객체는 남음, 원소 복제는 새 객체이고 안끼리의 참조가 사본을 가리킴.
- EditorTests Inspector(`InspectorInlineObjectTests`): 자식 행의 값 읽기와 쓰기, 여러 대상(같은 클래스, 다른 클래스, 하나가 빔), 범주 묶음, 순환, undo 뒤 다시 짓기, 펼침 기억.
- 화면: 능력 효과 에셋을 만들어 `modifiers`를 채우고 UE의 Gameplay Effect 창과 견준다.

### 64.8 단계

| 단계 | 내용 |
|---|---|
| IO1 | `Instanced`와 `CollapseCategories`(MetaCompiler, `EditorMetadata.h`, EditorMetadata 문서의 표) |
| IO2 | `InlineObjectEdits`, `SetInlineObject`, `InlineObjectSweep`, `DuplicateAssetSubobjectRecorded` |
| IO3 | Inspector의 행과 자식 |
| IO4 | 필드에 적고 만들기 메뉴를 켬 |
| IO5 | World 문서(컴포넌트와 Actor의 `Instanced` 필드) |

### 64.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2027-01-03 | 첫 판 |
