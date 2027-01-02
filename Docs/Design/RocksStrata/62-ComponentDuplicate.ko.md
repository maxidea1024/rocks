# Rocks Strata — 62. 컴포넌트 복제(상세 설계)

[목차](README.ko.md)

## 62. 컴포넌트 복제(DC4 상세 설계)

고른 컴포넌트를 같은 Actor 안에 복제한다. Actor 복제는 [59장](59-ActorDuplicate.ko.md)과 [61장](61-DuplicateCommand.ko.md), 컴포넌트 트리와 그 편집은 [47장](47-ComponentTree.ko.md)이다.

상태: 개정 2(2026-12-29 — 교차 검증 두 갈래(UE 사실 확인, 반례 찾기)를 반영했다. 바뀐 것은 62.9절).

### 62.1 확인한 UE 5.8 사실

경로는 `Engine/Source/Editor` 아래다.

| 사실 | 근거 |
|---|---|
| 트리의 Duplicate는 고른 것이 모두 복사할 수 있을 때만 켜진다. 복사할 수 있는 것은 이름이 `DefaultSceneRoot`가 아니고 클래스가 `BlueprintSpawnableComponent`인 것이다. 추상 클래스는 안 된다. 클래스가 선언한 것과 루트도 된다 | `SSubobjectEditor.cpp:3048–3065`, `SubobjectDataSubsystem.cpp:2351–2394`, `ComponentEditorUtils.cpp:421–433` |
| 레벨에서 고른 컴포넌트의 Duplicate는 복사할 수 있는 것만 복제하고 나머지는 말없이 뺀다. 주인 Actor도 선택에 들어 있어 명령은 늘 켜져 있다. 옮기는 양은 쓰지 않는다. 주인 Actor는 복제하지 않는다 | `LevelEditorActions.cpp:2090–2095`, `ComponentElementEditorWorldInterface.cpp:72–87`, `EditorActor.cpp:827–848`, `ActorElementLevelEditorSelectionCustomization.cpp:74–79` |
| 새 gizmo의 Alt 끌기는 고른 것이 모두 복제될 때만 컴포넌트를 복제한다. 옮기기에서만 하고, 회전은 설정(기본 꺼짐)을 켜야 한다 | `EditorTRSGizmo.cpp:3989`, `4016`, `4049–4096`, `TypedElementCommonActions.cpp:141–169` |
| 사본은 같은 Actor의 instance 컴포넌트다. 자식은 함께 복제하지 않는다 | `ComponentEditorUtils.cpp:786–843` |
| 레벨에서 복제하면 원래 부모에 같은 socket과 상대 변환으로 붙는다. 트리에서 복제하면 떼었다가 World 자리를 지켜 다시 붙이면서 socket을 잃는다 | 같은 함수, `SubobjectDataSubsystem.cpp:2128–2134`, `2169–2171`, `2251` |
| 루트의 사본은 루트에 상대 변환 0으로 붙는다. 절대 표지가 있으면 World 원점에 선다 | `ComponentEditorUtils.cpp:817–827`, `SceneComponent.cpp:733–746` |
| 루트가 다른 Actor에 붙어 있으면 사본도 레벨에서는 그 다른 Actor에 붙고, 트리에서는 붙지 않은 채 남는다 | `ComponentEditorUtils.cpp:817`, `SubobjectData.cpp:1157–1162` |
| 부모가 없고 루트도 아닌 것의 사본은 레벨에서는 루트에 상대 변환 0으로 붙는다. 트리에서는 루트의 자리에 붙지 않은 채 남는다 | 같은 곳, `SubobjectDataSubsystem.cpp:2182–2237` |
| 부모와 자식을 함께 복제해도 자식의 사본은 원래 부모에 붙는다. 주석은 부모의 사본에 붙인다고 적었지만 코드는 늘 원래 부모를 준다. Blueprint의 붙여넣기는 부모의 사본에 붙인다 | `SubobjectDataSubsystem.cpp:2771–2781`, `2607–2622` |
| 이름은 원래 객체 이름 끝의 숫자를 하나 올린 것이다. 숫자가 없으면 1부터 붙인다. Actor 안의 어떤 객체도 쓰지 않는 이름이 나올 때까지 올린다 | `ComponentEditorUtils.cpp:307–313`, `348–403` |
| 사본을 고른다. 트리에서는 하나면 이름 편집을 열고, 여럿이면 첫 사본으로 스크롤한다. 제목은 "Duplicate Component"와 "Duplicate Components"이고 이름 편집까지 기록 하나다. 레벨에서는 이름 편집을 열지 않는다 | `SSubobjectInstanceEditor.cpp:302–377`, `UnrealEdSrv.cpp:2902–2934` |
| 메뉴의 차례는 Cut, Copy, Paste, Duplicate, Delete, Rename이다 | `ComponentEditorUtils.cpp:1066–1077` |

### 62.2 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| STD443 | Actor 복제와 같은 메모리 그래프로 복제한다. 맨 위 노드(컴포넌트)의 이름만 새것으로 준다(`ObjectGraphInput::baseNames`) | 값, 이벤트 연결, 하위 객체, 사본끼리의 참조가 Actor 복제와 같은 규칙이 된다. 객체 이름은 Actor 안에서 겹칠 수 없어 원래 이름으로는 만들 수 없다 |
| STD444 | 고른 것이 모두 복제할 수 있을 때만 명령을 켠다. 레벨 쪽도 같다 | UE는 트리와 gizmo가 이렇고 레벨의 명령만 말없이 뺀다. 말없이 빠지는 것이 없는 쪽을 따른다 |
| STD445 | 부모도 함께 골랐으면 자식의 사본은 부모의 사본에 붙인다 | UE 주석이 적은 뜻이고 Actor 복제(59장)와 같다. UE 코드는 원래 부모에 붙이는 결함이 있다 |
| STD446 | 보이는 이름 끝의 숫자를 하나 올린다 | 올리는 규칙은 UE와 같다. UE의 바탕은 객체 이름이지만 여기서는 트리에 보이는 이름이 바탕이다. 더하기의 이름 규칙(47.6.1절 3)은 그대로다 |
| STD447 | 넣는 차례는 부모가 먼저이고, 그 밖에는 고른 차례다 | 등록도 이 차례다. 자식의 등록 hook이 등록을 끝낸 부모를 본다. redo의 부착은 이 차례에 기대지 않는다(62.4절 11) |
| STD448 | 옮기지 않고 같은 자리에 만든다 | UE와 같다. 하나면 이름 편집이, 끌기면 움직임이 이어진다 |
| STD449 | 이름 편집은 따로 기록한다 | 더하기와 같다(STD301) |
| STD450 | gizmo의 Alt 끌기는 컴포넌트를 골랐으면 컴포넌트를 복제한다 | UE와 같다. Actor 복제 끌기의 규칙(STD440–442)을 그대로 쓴다. 루트가 섞이면 하지 않는 것은 UE와 다르다(62.6절) |

### 62.3 World

공개한 컴포넌트를 Actor에 넣는 함수가 없다. `RestoreComponent`는 지운 것만 되살린다.

```cpp
// actor에 더할 Component의 비어 있는 이름을 짓는다(AddComponent와 같은 규칙과 번호). used에 든
// 이름은 건너뛴다. 한 번에 여럿을 지을 때 앞에서 지은 이름을 준다.
Result<void> MakeComponentName(ObjectHandle actor, TypeId type, Span<const String> used,
                               String& out) noexcept;

// 바깥 생성 허가로 만들어 공개한 Component들을 actor의 목록 끝에 차례로 넣는다. 편집 World 전용이다.
Result<void> AdoptComponents(ObjectHandle actor, Span<RootRef<Object>> components) noexcept;

// 열린 생성 문맥의 Component를 actor가 든 Level 클러스터에 가입시킨다(Commit 전). actor가 가입하지
// 않았으면 아무것도 하지 않는다.
Result<void> PrepareComponentCluster(ConstructionContext& transaction, ObjectHandle actor,
                                     Span<const ObjectHandle> components) const noexcept;
```

- `components`의 Outer는 `actor`이고 아직 어느 World에도 들지 않은 것이다. 저장된 부착 부모와 socket은 비운다. 부르는 쪽이 `AttachTo`로 붙인다.
- 넣은 것은 `AddComponentDeferred`가 돌려준 것과 같은 상태다. hook을 부르지 않았고, `FinishAddingComponent`로 끝낸다.
- 검사는 `AddComponent`와 같다: 종료 중, 버튼 안의 구조 변경, 모르는 Actor, 파괴 대기 Actor, 레벨 스크립트의 충돌체, 타입 규칙. hook 안에서 부르면 `Busy`다.
- 타입 규칙은 모두 목록에 넣은 뒤 Actor 전체로 한 번 본다. 함께 넣는 것끼리 서로를 필요로 해도 된다.
- 큐와 목록의 자리는 넣기 전에 `components`의 수만큼 확보한다.
- 값은 이미 읽은 것이다. 클래스의 Tick 기본값을 다시 쓰지 않고 `externalDecoded_`를 세운다. 스크립트 컴포넌트의 생성 초기화가 복제한 값을 덮지 않는다. `RestoreComponent`에도 같은 것을 넣는다. 지금은 삭제의 undo와 추가의 redo가 스크립트의 생성 초기화를 다시 부른다. `AdoptActors`는 이미 세운다.
- 클러스터 가입은 부르는 쪽이 공개 전에 `PrepareComponentCluster`로 한다. 컴포넌트만 가입하고 하위 객체는 가입하지 않는다. `RestoreComponent`와 같다.
- 타입 이름이 다른 두 타입도 이름의 끝 조각이 같으면 같은 이름이 나온다(Sparks의 `A.Health`와 `B.Health`). 번호는 타입마다 따로 세기 때문이다. 그래서 `used`를 받는다.
- `components`는 늘 소비한다. 하나라도 실패하면 앞에 넣은 것도 모두 없애고 Actor는 그대로다.

`ActorDuplicateContext`는 사본 Actor의 새 Guid를 나눠 준다. 컴포넌트만 복제할 때는 그 Actor를 소스 없는 묶음으로 넣는다. `FreshGuid(GetOwner(), old)`는 새 값을 주고, `SourceOf(GetOwner())`는 null이다. Actor는 사본이 아니기 때문이다.

### 62.4 복제 함수(EditorBackend)

`WorldEditing/ComponentDuplicate.h`.

```cpp
// 복제할 수 없는 까닭이다.
enum class ComponentDuplicateRefusal : uint8 {
    None,
    TypeRefuses,  // 더하기 목록에 나오지 않는 타입
    OnlyOne,      // 같은 타입 둘을 둘 수 없는 것(ComponentTypeRules::unique, 자기를 막는 excluded)
    Transient,    // 저장하지 않는 것(저장하지 않는 Actor의 것 포함)
};

Result<ComponentDuplicateRefusal> CheckComponentDuplicate(World& world,
                                                          ObjectHandle component) noexcept;

// sources를 같은 Actor 안에 복제하고 기록 하나로 남긴다. copies는 같은 자리에 사본을 받는다.
Result<void> DuplicateComponentsRecorded(TransactionHistory& history, World& world,
                                         Span<const ObjectHandle> sources,
                                         Span<ObjectHandle> copies) noexcept;
```

파괴 대기인 컴포넌트와 WorldSettings Actor의 컴포넌트는 까닭이 아니라 오류(`InvalidArgument`)다. WorldSettings에는 컴포넌트를 더할 수 없다(`CheckSettingsTarget`).

prefab 인스턴스의 Actor에서는 컴포넌트를 더할 수 있으므로 복제도 된다. 사본은 인스턴스에 더한 컴포넌트다(47.6.1절의 더하기와 같은 저장).

더하기 목록에 나오는 타입인지는 `ComponentCatalog::IsAddable`의 조건이다. 조건을 EditorBackend의 `IsAddableComponentType`으로 옮기고 목록도 그것을 쓴다.

순서:

1. 진입 검사, 목록 검사(빈 목록, 크기가 다른 `copies`, 같은 것 둘, 여러 Actor의 것), 컴포넌트마다 `CheckComponentDuplicate`. 기록 자리를 확보한다.
2. 부모를 소스에서 읽고 넣을 차례(STD447)를 정한다. 부모는 같은 Actor에 그대로 있으므로 저장하지 않는 부모여도 원래 것과 같은 부모에 붙인다. Actor 복제처럼 건너뛰지 않는다. 자식 Actor 안에 붙어 있으면 그 자식을 만든 컴포넌트에 World 자리를 지켜 붙인다([EngineRuntime 47.8절](../EngineRuntime/47-ChildActor.ko.md)).
3. 보이는 이름을 짓는다(62.5절).
4. 노드는 컴포넌트마다 `World::CollectSubtree`다. 저장하지 않는 객체와 그 아래는 뺀다.
5. `SaveObjectGraphSet`으로 저장한다. 옵션은 59.4절 4와 같다. Actor 없이 저장하므로 선언 컴포넌트도 보통 객체로 적힌다. 사본은 더한 컴포넌트다.
6. 컴포넌트마다 `MakeComponentName`으로 이름을 짓는다. 앞에서 지은 이름을 `used`로 준다. 그래프를 읽을 때 `baseNames`로 준다. 하위 객체는 원래 이름이다. 그래프는 노드 표를 쓰므로 선언 하위 객체도 묶을 수 있지만, 지금 하위 객체를 선언하는 컴포넌트 클래스는 없다. `SubobjectList`가 있는 바탕 클래스가 Actor뿐이다.
7. `ScriptCreationScope`를 먼저 연다. 바깥 생성 허가의 문맥에서 `ObjectGraphStage`로 만들고 값을 채운다. Actor가 Level 클러스터에 들었으면 사본의 컴포넌트 노드도 가입한다(62.3절). Commit한 뒤 편집 데이터를 노드 하나씩 옮긴다(용도 `Duplicate`).
8. `AdoptComponents`, 부착, 이름.
9. `Component::OnDuplicated`, `BindEvents`.
10. 넣은 차례로 `FinishAddingComponent`.
11. 생성 기록 하나를 남긴다. `RecordSpawnedActors`와 같은 차례다: 루트를 더하고, 사본의 부착을 `AttachRecord::AddCurrent`로 더하고(한 부모 안에서는 색인이 큰 것부터), `DescribePresent`, `CheckRootLinks`, 기록. 사본끼리의 강한 참조는 59장 STD429의 규칙으로 끊고 잇는다.

부착을 따로 기록하는 까닭: 되살리기는 루트 하나를 되살릴 때마다 그 자식의 차례를 맞춘다. 자식이 뒤 루트의 것이면 아직 없어서 차례를 맞추지 못하고 Warning이 난다. 부착 기록은 모두 되살린 뒤 붙인다. 지금의 여러 컴포넌트 더하기(`RecordAddedComponents`)도 같은 함수를 쓰게 한다.

어디서 실패해도 사본을 모두 지우고 `copies`는 모두 null이다.

부착:

| 소스 | 사본 |
|---|---|
| SceneComponent가 아님 | 붙이지 않는다 |
| Actor의 루트 | 루트에 붙인다. 상대 변환은 0이다. 위치, 회전, 크기 가운데 절대인 것은 원래 값을 지킨다 |
| 부모도 함께 복제 | 부모의 사본에 같은 socket과 상대 변환으로 |
| 그 밖의 부모 | 같은 부모에 같은 socket과 상대 변환으로 |
| 부모가 없고 루트도 아님 | 붙이지 않는다. 원래 것과 같은 자리다 |

UE와 다른 점은 셋이다. UE는 두 길의 결과도 서로 다르다. UE가 막는 `DefaultSceneRoot`는 여기서 보통 `SceneComponent`라 막지 않는다.

- 절대 표지가 있는 루트의 사본은 World 원점이 아니라 루트의 자리에 선다.
- 다른 Actor에 붙은 루트의 사본도 자기 Actor의 루트에 붙는다. UE처럼 하면 컴포넌트가 다른 Actor의 아래에 붙거나 떨어진다.
- 붙지 않은 컴포넌트의 사본은 원래 것의 자리를 지킨다.

SceneComponent의 자식은 복제하지 않는다. 값의 규칙은 59.5절과 같다. `SoftEntityId`는 Actor를 가리키므로 바꾸지 않는다.

### 62.5 이름

- 바탕은 보이는 이름(`ComponentActions::NameOf`)이다. 선언 컴포넌트는 필드 이름이다.
- 끝이 숫자면 떼고 하나 올린 수를 붙인다. 숫자가 없으면 1부터 붙인다. 같은 Actor의 다른 컴포넌트와 이번에 지은 이름이 쓰지 않을 때까지 올린다(ASCII 대소문자 무시).
- 앞의 0은 이름의 일부로 남긴다(UE). `Light01`은 `Light02`이고 `Light09`는 `Light010`이다. 숫자가 9자리를 넘으면 숫자가 없는 것으로 보고 뒤에 1을 붙인다. UE에는 이 상한이 없고, 아주 큰 수에서 값이 넘친다. 상한은 Actor 이름과 같다.
- `Component::MaxLabelBytes`를 넘으면 앞부분을 UTF-8 글자 경계에서 줄인다. 자르는 코드는 Actor 이름과 함께 쓴다.

### 62.6 명령과 화면

- `WorldCommands::DuplicateComponents(header, components, select, copies)`는 `DuplicateActors`와 같은 모양이다. 고르는 것은 `[Actor, 사본…]`이다.
- `ComponentActions::CanDuplicate(world, components)`는 빈 목록, 여러 Actor의 것, WorldSettings의 것, 복제할 수 없는 것이 하나라도 있으면 거짓이다. `Duplicate(target, revision, components)`는 47.6.1절의 다른 동작과 같다. 결과의 `created`는 첫 사본이고, 여럿이면 `copies`로 받는다. 잠긴 탭은 편집기 선택을 바꾸지 않고 자기 고름만 바꾼다. 보이는 대상은 더하기와 같이 `ShowOwnTargets`로 다시 읽는다.
- 컴포넌트 트리: Ctrl+D와 문맥 메뉴의 Duplicate다. 메뉴의 차례는 Duplicate, Delete, Rename이다. 지금의 Rename, Delete를 UE의 차례로 바꾼다. 하나를 복제했으면 이름 편집을 열고, 여럿이면 첫 사본으로 스크롤한다. 레벨에서 복제하면 이름 편집을 열지 않는다.
- 레벨: `LevelDuplication::CanRun`은 컴포넌트를 골랐으면 `ComponentActions::CanDuplicate`를 본다. 레벨 viewport, Outliner, 주 메뉴, Modes 패널의 Ctrl+D가 컴포넌트를 복제한다. 폴더(`LevelDuplication::CanRunWithFolders`)나 주인이 아닌 Actor를 함께 골랐으면 꺼진다. 컴포넌트만 복제하면 나머지가 말없이 빠진다(STD444). 실행하는 네 자리(Outliner의 행, 레벨 선택, 폴더 동작, gizmo)는 Actor를 읽기 전에 컴포넌트인지 본다. 보지 않으면 주인 Actor를 복제한다.
- 실패하면 61.4절의 알림 `The selection could not be duplicated.`를 낸다. 트리도 같은 알림을 쓴다.
- gizmo: `ReadDuplicateSources`가 복제할 것과, 그것이 Actor인지 컴포넌트인지를 담는다. 컴포넌트면 `DuplicateComponents`를 부른다. 끄는 중에 Alt를 새로 누르면 컴포넌트의 사본을 남긴다. 남긴 사본이 끄는 대상 아래에 붙으면 사본도 따라가므로 남긴 자리에 서지 않는다. 그런 것이 하나라도 있으면 남기지 않는다(`LevelDuplication::CopiesStayPut`). 루트의 사본은 루트에 붙으므로 여기에 든다. 부모를 고르지 않고 더 위의 조상을 고른 것도 든다. 부모도 골랐으면 사본이 부모의 사본에 붙으므로(STD445) 들지 않는다. Alt를 먼저 누르고 끌면 사본을 끌고 원래 것은 서 있으므로 이 조건이 없다.

### 62.7 단계

| 단계 | 내용 |
|---|---|
| DC4a | World의 세 함수, `RestoreComponent` 고침, `DuplicateComponentsRecorded` |
| DC4b | 명령, 컴포넌트 트리, 레벨의 Ctrl+D와 메뉴 |
| DC4c | gizmo의 Alt 끌기 |

### 62.8 시험

| 시험 | 보는 것 |
|---|---|
| `WorldAdoptComponents_*`(EngineTests) | 목록의 끝과 차례, hook을 부르지 않음, `FinishAddingComponent`, 오류마다 아무것도 남지 않음, 게임 World 거부, 서로 필요한 둘, 읽은 Tick 값이 남음, 생성 초기화를 부르지 않음(`RestoreComponent`도), 클러스터, 이름과 번호, 끝 조각이 같은 두 타입 |
| `ComponentDuplicate_*` | 필드, 하위 객체와 그 이름, 선언 컴포넌트의 사본이 더한 컴포넌트임, 이벤트 연결, 사본끼리의 강한 참조와 weak, 밖의 참조, 편집 데이터의 용도, 새 객체 이름, `OnDuplicated`의 새 Guid |
| 부착 | 위 표의 줄마다, 부모와 자식을 거꾸로 고름, socket, 절대 자리의 루트 |
| 이름 | 숫자 없음, 숫자, 앞의 0, 선언 컴포넌트, 여럿, 가장 긴 이름, 아주 큰 수 |
| 거부 | 까닭마다, 자기를 막는 excluded, 여러 Actor의 것, 같은 것 둘, 파괴 대기, WorldSettings |
| prefab 인스턴스 | 원형의 컴포넌트를 복제하면 사본의 출처가 `Default`(더한 것)임. 더한 컴포넌트의 저장과 읽기는 prefab의 시험이 본다 |
| undo와 redo | 구조 단계 하나, 같은 handle, 부착, 부모와 자식 여럿을 함께 복제했을 때 자식의 차례(Warning 없음), 서로 가리키는 강한 참조, redo 뒤 다시 undo |
| 실패 | 등록 실패, `OnDuplicated`의 실패, 편집 데이터의 실패, 할당 실패를 자리마다 |
| `ComponentActions_Duplicate*` | 기록 하나, 선택, 잠긴 탭, revision 다름 |
| `ComponentTree*` | Ctrl+D, 메뉴의 차례, 하나일 때의 이름 편집, 여럿일 때의 고름, Tryout 중 |
| `LevelDuplication_Components*` | 네 자리의 Ctrl+D, 섞인 것이 있으면 꺼짐, 폴더와 함께 |
| `LevelViewportGizmo_AltDragComponent*`, `LevelDuplication_CopiesStayPut` | 사본만 움직임, undo 하나, 끄는 중의 Alt, 부모나 먼 조상을 함께 끄는 중, 루트 |
| self-test | 트리에서 Ctrl+D 뒤의 이름 편집(`InspectorDuplicateComponent`), 문맥 메뉴 |

### 62.9 교차 검증에서 바뀐 것

| 지적 | 바꾼 것 |
|---|---|
| UE의 두 길(레벨, 트리)이 같은 결과를 낸다고 적었다 | 62.1절을 갈라 적고, 다른 점 셋을 62.4절에 적었다 |
| 폴더와 컴포넌트를 함께 고르면 명령이 켜지고 주인 Actor를 복제한다 | 네 자리에서 컴포넌트를 먼저 본다(62.6절) |
| redo가 자식의 차례를 맞추지 못한다 | 부착을 따로 기록한다(62.4절 11). STD447의 까닭을 고쳤다 |
| 스크립트 컴포넌트의 생성 초기화와 클래스 Tick 값이 복제한 값을 덮는다 | `externalDecoded_`를 세우고 Tick 기본값을 다시 쓰지 않는다(62.3절). `RestoreComponent`의 같은 결함도 고친다 |
| 이번에 지은 이름끼리 겹칠 수 있다 | `MakeComponentName`이 `used`를 받는다 |
| 끄는 중의 Alt가 남긴 사본이 조상을 따라간다 | 부모와 모든 조상을 본다(62.6절) |
| WorldSettings에 컴포넌트가 는다 | 거부한다(62.4절) |
| `PrepareActorCluster`는 Actor 노드가 있어야 맞다 | 컴포넌트만 가입시키는 `PrepareComponentCluster`를 더한다(62.3절) |
| 노드 표를 밖에서 주면 컴포넌트의 클래스가 선언한 하위 객체를 나타낼 수 없다(구현하며 찾음) | 그래프의 노드 표를 쓰고 이름만 바꾼다(STD443) |
| 하나만 넣을 만큼 자리를 확보하면 여럿에서 모자란다 | 수만큼 확보한다(62.3절) |
| 자기를 막는 `excluded`는 만든 뒤에야 거부된다 | `OnlyOne`으로 먼저 알린다(62.4절) |
