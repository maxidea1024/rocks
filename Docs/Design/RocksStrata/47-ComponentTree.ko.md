# Rocks Strata — 47. Inspector 컴포넌트 트리(CT 상세 설계)

[목차](README.ko.md)

## 47. Inspector 컴포넌트 트리(CT 상세 설계)

[29장](29-Inspector/README.ko.md) STD116이 "ST9b와 함께"로 미룬 구성 요소 트리의 기준이다. Actor를 고르면 Inspector 위쪽에 그 Actor의 컴포넌트를 보이고, 컴포넌트를 고르면 아래에 그 필드를 보인다. 상태: 개정 8(2026-12-22 — CT3 리뷰 반영). 개정 7(CT3 구현에 맞춤). 개정 6(CT3 구현 세부 47.6.1). 개정 5(CT2 구현 세부 47.5.1). 개정 4(CT1 리뷰 반영: 잠긴 탭·접힘·다시 짓기 실패). 개정 3(CT1 구현 세부 47.4.1, 이름 줄 자리와 viewport 고르기를 UE대로 정정). 개정 2(CT2의 UE 동작 확인). 개정 1(초안). 사용자 보고: "인스펙터에서 액터안에 있는 컴포넌트 선택이 안되다보니, 기본 필드들만 보여지고 있음". 순서는 지금 묶음(ST9c1d·ST7f2·ST9c2b) push 뒤, UD2 앞이다(사용자 확정).

### 47.1 확인한 UE 5.8 사실

경로는 `Engine/Source/Editor` 아래다.

| 사실 | 근거 |
|---|---|
| Details 탭은 위에서부터 이름 줄(더하기 단추 포함), 컴포넌트 트리, 검색 줄과 속성이다. 트리와 속성 사이는 세로 splitter다(처음 비율 0.2, 최소 높이 80, 손잡이 2 px) | `LevelEditor/Private/SActorDetails.cpp` `Construct` |
| 트리에서 고르면 선택 집합은 Actor와 고른 컴포넌트들이다. Actor 행이 고른 것에 들어 있으면 Actor만 남는다. Transaction 제목은 "Clicking on Component (tree view)"다 | 같은 파일 `OnSubobjectEditorTreeViewSelectionChanged` |
| 고른 것을 모두 푸는 일은 무시한다 | 같은 함수 |
| 선택 집합에 컴포넌트가 없으면 트리는 Actor 행을 고른다 | `UpdateComponentTreeFromEditorSelection`, `SSubobjectEditor::SelectDefaultSubobject` |
| 속성은 고른 컴포넌트들을 보인다. Actor 행을 골랐으면 Actor를 보인다 | `RefreshSubobjectTreeElements` |
| 잠근 Details의 트리 선택은 속성만 바꾸고 편집기 선택은 그대로 둔다 | 같은 파일(`IsLocked` 갈래) |
| 컴포넌트 행을 두 번 누르면 viewport를 그 컴포넌트에 맞춘다 | `OnSubobjectEditorTreeViewItemDoubleClicked` |
| Play 중에는 트리를 편집할 수 없다 | `GetAllowComponentTreeEditing` |
| 고른 최상위 원소가 하나가 아니면 더하기 단추를 숨긴다 | `RefreshTopLevelElements` |
| 더하기 단추 툴팁은 "Adds a new component to this actor"다 | `SubobjectEditor/Private/SSubobjectInstanceEditor.cpp` `Construct` |
| 끌어 놓기 문구: "Drop here to attach {0} to {1}.", "Drop here to detach {0} from {1}.", "Drop here to make {0} the new root.", "Cannot attach {0} to itself.", "Cannot attach {0} to one of its children.", "The selected component is not a scene component and cannot be attached to other components.", "Cannot attach Static components to movable ones." | `SubobjectEditor/Private/SSubobjectEditor.cpp` 1004–1263행 |
| 행 툴팁은 Class·Source·Mobility·Asset·Editor Only다 | 같은 파일 1529–1614행 |
| 이름 줄과 검색 줄은 보기 밖에 놓는다(`bCustomNameAreaLocation`·`bCustomFilterAreaLocation`). 그래서 이름 줄이 트리 위에 있다 | `SActorDetails.cpp` 450–454행 |
| 컴포넌트를 골라도 이름 줄은 소유 Actor를 보인다(`ComponentsAndActorsUseNameArea`). 이름 앞에 클래스 아이콘이 있다 | `PropertyEditor/Private/SDetailNameArea.cpp` `Refresh`·`BuildObjectNameArea` |
| 컴포넌트가 골라져 있으면 viewport에서 Actor를 Ctrl·Shift로 눌러도 그냥 누른 것과 같다 | `LevelEditor/Private/Elements/Actor/ActorElementLevelEditorSelectionCustomization.cpp` `AllowSelectionModifiers` |
| viewport에서 컴포넌트를 고르는 조건: 그 Actor만 골라져 있고, 고른 컴포넌트가 없으면 두 번 누르기, 있으면 한 번 누르기다. 아니면 Actor를 고른다. 시각화 컴포넌트는 붙은 부모로 본다 | `ComponentElementLevelEditorSelectionCustomization.cpp` `GetSelectionElementStatic` |
| 옮길 대상(정규화): 고른 컴포넌트가 있으면 Actor는 빠지고 컴포넌트만 쓴다. 루트 컴포넌트는 그 Actor로 바꾸고, 조상 컴포넌트가 함께 골라졌으면 자식은 뺀다 | 두 파일의 `GetNormalizedElements` |
| 외곽선: 컴포넌트가 골라져 있으면 고른 primitive만 보통 선택색이고, 그 Actor의 나머지는 약한 색이다 | `Runtime/Renderer/Private/SceneHitProxyRendering.cpp` `GetStencilValue`(`Engine/Source` 기준) |
| 컴포넌트를 고르려면 소유 Actor도 골라져 있어야 한다(고르면 함께 고른다) | 같은 파일 `SelectComponentElement` |

Actor를 골랐을 때 컴포넌트의 범주(Static Mesh·Materials 등)도 나오는 까닭은 다음과 같다(코드로 확인).

| 단계 | 근거 |
|---|---|
| `UActorComponent`가 `DefaultToInstanced`라서, 컴포넌트 형 필드에는 모두 `EditInline`이 붙는다 | `Components/ActorComponent.h` 159행, UHT `UhtObjectProperty.cs` 78–81행 |
| `EditInline` 필드는 `EditInlineNew` 노드가 되고 가리키는 객체의 속성을 자식으로 갖는다 | `PropertyEditor/Private/PropertyNode.cpp` 334–343행 |
| 필드가 읽기 전용(`VisibleAnywhere`)이면 한 줄로 그리지 않고 객체 안으로 들어가, 그 속성들을 각자의 범주에 넣는다 | `SPropertyEditorEditInline::Supports`(`!IsPropertyConst()`), `DetailLayoutHelpers.cpp` `UpdateSinglePropertyMapRecursive` |
| 필드를 고칠 수 있으면(`EditAnywhere`) 펼칠 수 있는 한 줄이다 | 같은 함수(`bIsEditInlineNew`면 안으로 들어가지 않는다) |
| 이름이 같은 범주는 하나로 합쳐진다. 어느 필드에서 왔는지는 instance 이름으로만 남는다 | 같은 함수(`DefaultCategory`, `InstanceName`) |
| 한 범주에 instance가 둘 이상이면(Actor 자신은 세지 않는다) instance마다 필드 이름을 단 묶음 행 아래에 모은다. 하나뿐이면 묶음 행이 없다 | `PropertyEditor/Private/DetailCategoryBuilderImpl.cpp` `GenerateChildrenForSingleLayout`, `FDetailLayoutMap::ShouldShowGroup` |
| 클래스 배치 함수(customization)는 instance마다 한 번씩 불린다 | `DetailLayoutHelpers.cpp` `QueryCustomDetailLayout`(`SetCurrentCustomizationClass(Class, Key)`) |
| Actor를 골랐을 때 컴포넌트의 위치·회전·배율과 절대 flag는 숨긴다. Transform은 Actor 배치가 루트의 것만 보인다 | `DetailCustomizations/Private/SceneComponentDetails.cpp` `MakeTransformDetails` |
| 컴포넌트를 골랐을 때는 같은 Transform 행(Location·Rotation·Scale)을 그 컴포넌트에 보인다 | 같은 함수(`SelectedActorsNum == 0`) |

CT3에서 쓰는 사실은 다음과 같다.

| 사실 | 근거 |
|---|---|
| 더하기 목록은 "Common"이 맨 앞이고 그다음 묶음은 이름순이다. 한 타입이 Common과 자기 묶음 두 곳에 나올 수 있다. 묶음이 없으면 "Custom"이다. 기본 도형은 "Basic Shapes" 묶음이고 StaticMeshComponent에 메시를 넣은 것이다 | `UnrealEd/Private/ComponentTypeRegistry.cpp` 315–580행 |
| 목록은 검색 칸("Search Components")과 폭 250의 목록이다. 검색하면 맞는 항목이 있는 묶음 제목만 남는다 | `UnrealEd/Private/SComponentClassCombo.cpp` |
| 새 컴포넌트의 부모는 트리에서 고른 첫 항목이고, 없으면 루트다. 만든 뒤 이름 편집을 연다. 만들기와 첫 이름은 되돌리기 하나다 | `SSubobjectEditor.cpp` `PerformComboAddClass`, `OnNameTextCommit` |
| 기본 이름은 타입 이름에서 "Component"를 뺀 것이고, 겹치면 1부터 가장 작은 번호를 붙인다 | `ComponentEditorUtils.cpp` `GenerateValidVariableName` |
| 이름이 겹치면 "Another component already has the same name."로 거부한다 | `SubobjectDataSubsystem.cpp` `IsValidRename` |
| 지운 뒤 고를 것: 같은 부모의 바로 앞 형제, 없으면 부모, 없으면 루트다. SceneComponent가 아니면 바로 앞의 같은 종류다. 지울 수 없는 것이 섞이면 그것이 골라진 채 남는다 | `ComponentEditorUtils.cpp` `DeleteComponents` |
| 상속·선언 컴포넌트는 옮겨 붙일 수 없다("The selected component is inherited and cannot be reordered here.") | `SSubobjectEditor.cpp` 1000–1030행 |
| 지금 부모에 놓으면 떼어 루트 아래로 옮긴다 | 같은 파일 1190행 |

### 47.2 Rocks 지금

- `SelectionSet`은 Actor와 Component handle을 모두 담을 수 있다(18장). 그러나 LevelEditor의 읽는 쪽(Outliner, 외곽선, gizmo, F 맞추기, 선택 명령)은 원소가 모두 Actor라고 본다.
- `InspectorPanel::Follow`는 선택 원소를 그대로 보기의 대상으로 준다. 형이 섞이면 공통 필드만 남는다.
- `Component`에는 표시 이름이 없다. 선언 subobject는 필드 이름이 있고, 더한 컴포넌트는 타입 이름뿐이다.
- `WorldCommands`에 `AddComponent`·`DestroyObjects`·`Attach`·`Detach`가 있다. 루트와 선언 subobject는 지울 수 없다.

### 47.3 결정

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD292 | **선택 집합은 UE와 같다.** 컴포넌트를 고르면 `[Actor, 컴포넌트…]`이고 Actor가 늘 함께 있다. 읽는 쪽은 새 도우미 `LevelSelectionView`로 Actor와 컴포넌트를 나눠 읽는다 | 컴포넌트 선택을 Inspector 안에만 둠(gizmo·되돌리기가 따르지 않는다) | 확정(권장안) |
| STD293 | **트리는 `InspectorPanel`이 갖는다.** `InspectorView`는 대상만 받는다. 이름 줄은 보기가 만들되 `customNameArea`면 자기 자식으로 두지 않고 패널이 트리 위에 놓는다(UE와 같은 순서). 에셋 창·설정 창에는 트리가 없다 | `InspectorView` 안에 넣음 | 확정(권장안) |
| STD294 | **Component에 EditorOnly 필드 `label`을 둔다.** 도구 이름은 `componentLabel`이다(파생 컴포넌트가 `label` 필드를 쓸 수 있게 `componentTags`처럼 앞말을 붙인다). 비면 선언 필드 이름이나 기본 이름(47.6.1절 3)을 보인다. 한 Actor 안에서 겹치면 번호를 붙인다 | 이름 바꾸기 없음 | 확정(권장안) |
| STD295 | **gizmo는 고른 컴포넌트를 옮긴다.** 고른 것이 SceneComponent면 그 상대 Transform을 쓰고, 아니면 gizmo를 숨긴다. 루트를 고르면 Actor를 옮기는 것과 같다 | 늘 Actor를 옮김 | 확정(권장안) |
| STD301 | **만들기와 이름 짓기는 되돌리기 둘이다.** 만들 때 겹치지 않는 이름이 이미 붙으므로 이름 편집은 고르는 일이다 | UE처럼 하나로 합침(글을 쓰는 동안 범위가 열려 다른 편집이 막힌다) | 확정(권장안) |

### 47.4 CT1 — 트리와 선택

- **배치.** `InspectorPanel`은 위에서부터 이름 줄과 세로 splitter다. splitter의 위는 `ComponentTreeView`, 아래는 지금 보기다. 처음 비율 0.2, 최소 높이 80이고 비율은 사용자별로 저장한다. 트리는 Actor가 정확히 하나일 때만 보인다. 여럿이거나 없으면 접고 지금처럼 보인다.
- **모델 `ComponentTreeModel`.** 뿌리는 Actor 행이고, 그 아래 루트 컴포넌트와 부착 자식, 끝에 SceneComponent가 아닌 컴포넌트다. 다른 Actor에 부착된 것은 넣지 않는다. UE가 빼는 시각화 컴포넌트(`IsVisualizationComponent`)는 Rocks에 아직 없다. 아이콘과 방향선은 컴포넌트가 아니라 렌더 장면이 그린다(45장). 그런 컴포넌트가 생기면 트리에서 빼고 viewport에서는 붙은 부모로 본다. 문서 revision이 바뀌면 다시 짓고, 키는 객체라 펼침과 선택이 이어진다. 처음에는 모두 펼친다.
- **행.** 클래스 아이콘(16×16 SVG)과 이름이다. 선언 subobject는 이름 뒤에 필드 이름을 괄호로 보인다. 툴팁은 Class·Source·Mobility·Editor Only이고 Actor 행은 Class만이다. Asset 줄은 CT3에서 더한다.
- **고르기.** 47.1의 규칙이다. 선택은 되돌리기 기록 하나다. Ctrl·Shift로 여럿을 고르면 속성은 공통 필드를 보인다.
- **속성 대상.** 컴포넌트를 골랐으면 그 컴포넌트들, 아니면 Actor다. 이름 줄은 늘 소유 Actor의 아이콘과 이름이다(47.1).
- **이름 줄의 모양.** 여백은 (10, 4, 0, 0)이다(UE `SActorDetails`). 이름은 아이콘에서 8 떨어지고 뒤가 3이며, 크기 11의 흰색이다(UE "DetailsView.NameTextBlockStyle"). 패널이 아닌 보기(에셋 창)의 이름 줄은 아래에 4를 둔다(UE `SDetailsView`).
- **이름 고치기.** 이름을 눌러 초점을 준 뒤 다시 누르거나 F2로 고친다. 규칙과 기록은 Outliner의 이름 바꾸기와 같은 `ActorRename`이다. Actor를 여럿 골랐으면 이름 칸(모두 같은 이름일 때만 글이 있다) 뒤에 "N objects"를 보이고, 고친 이름을 모두에게 준다(기록 하나, "Rename Multiple Actors"). WorldSettings·LevelScript가 섞였거나 Actor에 속하지 않은 것을 골랐거나 Tryout 중이면 고치지 못한다. 툴팁은 UE와 같은 글이다. UE와 다른 점: 이름이 빈 Actor는 타입 이름을 보이므로, 바꾸지 않고 확정하면 적지 않는다.
- **트리의 바탕.** 트리는 둘레 (2, 4, 2, 0) 안의 둥근 바탕(Recessed, 반경 4)에 여백 4로 놓인다(UE "SCSEditor.Background"). 검색 상자는 UE처럼 Blueprint 창에만 있는 것이라 두지 않는다.
- **잠금.** 잠근 탭은 자기 Actor와 컴포넌트 선택을 따로 갖고 편집기 선택을 바꾸지 않는다.
- **읽는 쪽 고치기(STD292).** Outliner는 Actor 행만 맞춘다. 외곽선은 고른 컴포넌트가 보통 선택색(`SelectedComponent` — 그 컴포넌트만의 외곽선)이고 그 Actor의 나머지는 약한 색(`Subdued`)이다. 고른 컴포넌트가 없으면 Actor 전체가 보통 선택색이다. F는 고른 컴포넌트의 범위다. Actor 명령(복제·부착)은 Actor만 본다.
- **viewport 고르기.** 47.1의 UE 조건과 같다. 컴포넌트가 골라져 있으면 Ctrl·Shift를 무시한다.
- **gizmo(STD295).** 대상은 47.1의 정규화와 같다.

#### 47.4.1 구현 세부

1. **`LevelSelectionView`**(EditorBackend `WorldEditing`)는 선택 원소를 고른 순서 그대로 Actor와 컴포넌트로 나눈다. 파괴 대기·이 World에 없는 것은 뺀다. `ManipulationRoots`는 옮길 SceneComponent 목록이다: 컴포넌트가 있으면 SceneComponent만(조상이 함께 골라졌으면 자식은 뺀다), 없으면 Actor들의 루트(조상 Actor가 함께 골라졌으면 뺀다)다.
2. **클래스 아이콘**은 LevelEditor의 `PlacementCatalog`에서 EditorFramework `Style/ClassIcons`로 옮긴다. Inspector와 LevelEditor가 같은 표를 쓴다. 컴포넌트 타입 이름도 표에 넣는다(광원·모양·메시·데칼·안개·반사 캡처는 Actor 그림을 같이 쓰고, `Component`·`SceneComponent`·`CameraComponent`·`AudioComponent`는 새 SVG다). 타입 사슬을 올라 처음 만나는 이름이다. `ClassIconCache`가 타입마다 이름을 기억하고 찾지 못하면 Warning 한 번과 기본 그림이다.
3. **행 이름.** 선언 subobject는 `이름 (필드 이름)`이고, 이름은 타입 표시 이름이다. 더한 컴포넌트는 `label`이고, 비면 기본 이름이다(47.6.1절 3). Actor 행은 이름이 `label`이고, 4 떨어져 "(Instance)"를 따로 보인다(`ComponentTreeItem::note`, UE `GetObjectContextText`).
4. **트리 키**는 객체 handle을 섞은 값이다. 새로 생긴 항목만 펼치고, 사용자가 접은 항목은 다시 지어도 접힌 채다. 접힌 부모 아래의 고른 컴포넌트는 고른 채로 남고 펼치면 다시 강조한다. 밖(viewport·되돌리기)에서 온 선택은 접힌 조상을 펼쳐 보인다. 트리를 짓지 못하면 Warning을 남기고 접었다가 다음 문서 바뀜에서 다시 짓는다.
5. **맞추기.** 문서 선택이 바뀌면 트리 선택을 알림 없이 맞춘다. 사용자가 트리에서 고르면 `EditCommands::Select`(Replace `[Actor, 컴포넌트…]`) 한 번이다. Actor 행이 고른 것에 들어 있으면 Actor만 보낸다. 모두 풀린 선택은 보내지 않고 앞 선택으로 되돌린다.
6. **비율**은 `InspectorUserSettings::componentTreeRatio`(0.05–0.95, 기본 0.2)다. 끌기가 끝날 때 한 번 저장한다. 탭 넷이 같은 값을 쓴다.
7. **잠근 탭**은 `[Actor, 컴포넌트…]`를 자기 목록에 둔다. 고른 컴포넌트가 사라지면 남은 것(없으면 Actor)을 보이고 잠긴 채로 있다. 그 Actor가 지워지면 보기가 스스로 풀린다(29장).
8. **viewport**는 맞은 컴포넌트와 소유 Actor를 함께 본다. 직교 사각형 빼기는 뺀 Actor의 고른 컴포넌트도 함께 뺀다(소유 Actor 없는 컴포넌트 선택을 남기지 않는다). gizmo는 선택 일련번호나 문서 revision이 바뀔 때만 대상을 다시 읽는다.
9. **트리의 두 번 누르기**(viewport 맞추기)와 삭제 키는 CT3이다.

### 47.5 CT2 — Actor 속성에 컴포넌트 범주

UE와 같다(47.1). 선언 subobject 컴포넌트의 범주를 Actor 속성에 함께 보인다. 이름이 같은 범주는 하나로 합친다. 선언 subobject는 바꿔 낄 수 없으므로 모두 UE의 읽기 전용 필드에 해당하고, 한 줄로 접어 보이는 경우는 없다. 실행 중에 더한 컴포넌트는 필드가 아니므로 Actor 속성에 나오지 않고 트리에서 골라야 보인다. 쓰기 대상은 그 컴포넌트다. 지금 Transform 구획(`AddObjectSection`)을 필드 전체를 보이는 구획으로 넓힌다. 같은 타입 Actor 여럿을 고르면 같은 필드의 컴포넌트끼리 묶어 함께 편집한다. 29장 범위라 물리 세션(ST6d8)과 순서를 맞춘다.

#### 47.5.1 구현 세부

1. **어떤 컴포넌트인가.** 기준 타입 스키마의 선언 subobject 표(`TypeSchema::subobjects`) 순서다. 대상마다 `ObjectRegistry::ReadDeclaredSubobjects`로 읽고 같은 항목끼리 묶는다. 대상 하나라도 그 필드가 비었거나 파괴 대기면 그 항목은 보이지 않는다(남은 것만 보이면 고른 Actor 일부만 바뀐다). 타입이 다른 Actor를 함께 고르면 공통 타입에 선언된 것만 나온다.
2. **작성기 API.** `InspectorLayoutBuilder::AddObjectFields({필드, 객체들})`이다. 필드는 기준 타입의 필드이고, 그 도구 이름이 instance 이름, 표시 이름이 묶음 행 이름이다. 부르는 쪽은 Actor 배치다. 안쪽 작성기에서 다시 부르면 `Unsupported`다(UE도 한 단계만 들어간다).
3. **instance마다 작성기 하나.** 그 컴포넌트 타입의 배치 함수를 같은 등록부로 부른다. 배치 함수는 `Instance()`로 자기가 Actor 속성 안에 있는지 안다. 필드 숨김·범주 숨김·후보 좁히기는 그 instance에만 적용된다. UE는 범주 숨김이 보기 전체에 걸리지만, 컴포넌트 배치가 Actor의 범주까지 지우는 일을 막으려고 다르게 한다. Actor 배치가 숨긴 범주는 모든 instance에서 숨는다. 우선순위와 범주 표시 이름은 Actor 배치의 것이 먼저이고, 없으면 앞 instance의 것이다.
4. **순서.** 범주는 컴포넌트의 것이 먼저, Actor 자신의 것이 뒤다. UE는 파생 클래스 필드부터 훑어 Static Mesh 같은 범주가 Actor 범주보다 위에 온다. 한 범주 안도 같은 순서다. `PrioritizeCategories`와 배치 우선순위는 그 위에 적용된다.
5. **묶음 행.** 한 범주에 instance가 둘 이상이면 instance마다 묶음 행을 둔다. 객체 구획과 사용자 정의 행도 자기 묶음 아래에 놓인다. 묶음 행은 처음에 펼쳐 있다. 고급 필드는 고급 자리의 묶음 행(기억 이름 끝 `.advanced`)에 따로 모은다. 숨긴 범주의 객체 구획과 사용자 정의 행은 하위 범주만 보일 때도 짓지 않는다.
6. **키와 기억 이름.** persistId는 `{Actor 타입}/{범주}/{instance}/{필드}…`다. 두 컴포넌트의 같은 필드가 펼침을 나눠 갖지 않는다. 마디의 대상 묶음(`group`)이 읽기·쓰기·기본값·조건을 이미 가르므로 그쪽은 바꾸지 않는다.
7. **Transform.** SceneComponent 배치를 새로 등록한다. 컴포넌트를 골랐으면 Actor와 같은 Location·Rotation·Scale 행을 보이고 `relativeTransform` 행은 숨긴다. Actor 속성 안이면 `relativeTransform`과 절대 flag 셋을 모두 숨긴다.
8. **`Component`의 읽기 전용 표시.** Actor 필드가 읽기 전용이어도 컴포넌트 필드는 고칠 수 있다(UE `VisibleAnywhere` 컴포넌트와 같다).

### 47.6 CT3 — 편집

| 조작 | 하는 일 |
|---|---|
| 더하기 단추 | 이름 줄 오른쪽 "+ Add"다. 검색 칸과 범주별 컴포넌트 타입 목록을 연다. 고르면 고른 SceneComponent(없으면 루트) 아래에 만들고, 새 컴포넌트를 골라 이름 편집을 연다. 루트가 없으면 새 SceneComponent가 루트가 된다 |
| 이름 바꾸기 | F2, 문맥 메뉴. 빈 이름이면 기본 이름으로 돌아간다. 선언 subobject는 바꿀 수 없다 |
| 삭제 | Delete, 문맥 메뉴. 컴포넌트가 골라져 있으면 viewport의 Delete도 컴포넌트를 지운다(UE는 정규화한 대상을 지운다). 루트와 선언 subobject는 꺼진다. 자식은 지운 것의 부모에 다시 붙고 월드 변환을 지킨다 |
| 복제 | 클립보드를 쓰지 않는다. [62장](62-ComponentDuplicate.ko.md) |
| 복사·잘라내기·붙여넣기 | 클립보드 형식이 Actor 복사(PA6)와 같아야 하므로 PA6와 함께 한다 |
| 끌어 놓기 | 다른 컴포넌트에 부착, 부모에서 떼기(루트 아래로). 판정과 문구는 47.1이다. 새 루트로 만들기는 구조 명령이 없어 후속이다 |
| 두 번 누르기 | viewport를 그 컴포넌트에 맞춘다 |

- 모든 조작은 되돌리기 기록 하나다. Tryout 중에는 편집이 꺼진다.
- 더하기 목록은 구체 타입만 보이고, 추상·Transient·에디터 전용 도구 타입은 뺀다. 범주는 타입 메타에서 읽는다. 없으면 "Custom"이다(UE와 같다).

#### 47.6.1 구현 세부

1. **동작은 화면 없는 `ComponentActions`에 모은다**(EditorBackend `WorldEditing`). Inspector와 viewport가 같은 함수를 쓴다. 함수는 `Add`·`Rename`·`Delete`·`Drop`이고 각각 되돌리기 하나다. 부착 판정은 `CheckAttachComponents`(10)이고, `Drop`이 판정대로 붙이거나 뗀다. 여러 명령이 드는 동작은 범위 하나로 묶고, 중간에 실패하면 범위를 취소한다.
2. **`Component::label`.** `Actor::label`과 같은 규칙이다(EditorOnly, 상한 256 byte, 쿠킹 본문에 없음). 상한은 `WorldDocument::CheckEdit`이 건다. 비면 47.4.1의 이름을 보인다. 선언 subobject의 `label`은 화면에서 쓰지 않는다.
3. **기본 이름.** 타입의 도구 이름에서 끝의 "Component"를 뺀 것이다(UE처럼 클래스 이름이고 옮기지 않는다. 예: `PointLight`). 트리에 보이는 이름과 겹침을 보는 이름은 늘 같다(`ComponentActions::NameOf`). 그 Actor의 다른 컴포넌트가 보이는 이름과 겹치면(ASCII 대소문자 무시) 1부터 가장 작은 번호를 붙인다. 기본 도형은 도형 이름이 바탕이다. 만들 때 `label`에 적는다.
4. **더하기(STD301).** 부모는 트리에서 고른 첫 SceneComponent다. SceneComponent가 아니거나 Actor 행이면 루트다. 상대 변환은 0으로 붙인다. 붙이기 전에 이동성을 부모에 맞춘다(개정 11 — UE `SubobjectDataSubsystem.cpp` 1171–1179행): 부모가 Movable이면 새것도 Movable, 부모가 Stationary이고 새것이 Static이면 Stationary다. 만든 기록은 undo 직전의 값을 찍으므로 이동성은 따로 기록하지 않는다. 같은 일을 이미 연 범위 안에서 하는 것이 `ComponentActions::AddWithin`이다(선택은 바꾸지 않는다). AI 에이전트의 `edit` 도구가 쓴다. 만든 것이 SceneComponent가 아니면 붙이지 않는다. 한 범위 "Add Component"에 생성·부착·이름·도형 메시·선택이 들어간다. 이어서 여는 이름 편집은 따로 기록한다. UE는 하나로 합치지만, 그러려면 사용자가 글을 쓰는 동안 범위를 열어 두어야 하고 그 사이 다른 편집이 모두 막힌다.
5. **이름 겹침.** 선언 컴포넌트는 필드 이름으로 견준다. 더한 것은 `label`이고, 비었으면 3의 기본 이름이다.
6. **더하기 목록 `ComponentCatalog`**(Inspector). 묶음 순서는 Common, Basic Shapes, 나머지 이름순이다. Common은 `StaticMeshComponent`·`SkeletalMeshComponent`·`PointLightComponent`·`AudioComponent`·`SceneComponent` 가운데 있는 것이고, 자기 묶음에도 나온다. 고를 수 있는 타입은 `Component` 파생이면서 Abstract·Deprecated·NotPlaceable·HiddenInPicker가 아닌 것이다. 엔진 컴포넌트에는 `ROCKS_CLASS`에 `Category`(UE `ClassGroup`)와 `DisplayName`(끝의 "Component"를 뺀 이름)을 적는다. UE에서 `BlueprintSpawnableComponent`가 아닌 것(입력·경로 따라가기·캐릭터 이동·반사 캡처 등)은 `HiddenInPicker`다. 이 표시는 클래스 참조 필드의 고르기 목록에서도 그 타입을 뺀다. UE는 빼지 않지만, 지금 그런 타입을 받는 클래스 참조 필드는 없다. 생기면 "더하기 목록에만 없음" 표시를 따로 둔다. UE에 묶음이 없는 `CameraShakeSourceComponent`·`SplineNavModifierComponent`에는 묶음을 정해 주고, LOD Sync는 UE의 "Component" 대신 "Rendering"에 둔다. 기본값이 Static인 것(Spline Mesh)도 4의 이동성 맞추기로 어느 부모에나 붙는다. 도형 표는 LevelEditor의 `PlacementCatalog`와 같이 쓰도록 EditorFramework `Style/BasicShapes`로 옮긴다.
7. **더하기 단추.** 이름 줄의 잠금 단추 왼쪽에 "Add"와 더하기 아이콘(SVG)이다. 툴팁은 "Adds a new component to this actor"다. Actor가 하나이고, WorldSettings가 아니고, Tryout 중이 아닐 때만 보인다. 목록은 폭 250, 높이 400까지이고 열리면 검색 칸에 초점이 간다. 위·아래와 Enter로 고른다. 검색은 이름과 묶음 이름을 본다.
8. **이름 바꾸기.** 행의 이름 칸을 `InlineEditableText`로 바꾼다. 선언 subobject와 Actor 행은 읽기 전용이다. Actor 이름은 Outliner에서 바꾼다. 빈 이름은 `label`을 비운다. 겹친 이름과 너무 긴 이름은 거부하고 글을 보인다. 바꾸지 않은 이름은 다른 것과 같아도 거부하지 않는다.
9. **삭제.** 고른 것 가운데 지울 수 있는 것만 지운다. 하나도 없으면 명령이 꺼진다. 지운 뒤 고를 것은 47.1의 UE 규칙이고 같은 범위에 기록한다. 자식은 `DestroyObjects`가 부모에 다시 붙인다. viewport에는 지금까지 Delete가 없었다. 레벨 viewport 패널이 셸 Generic의 Delete를 받아 `LevelSelection::Delete`를 부른다. 이 함수는 컴포넌트가 골라져 있으면 `ComponentActions::Delete`, 아니면 Actor 삭제를 쓴다. Tryout 중에는 꺼진다. Outliner의 Delete도 같은 함수다. UE Outliner도 자기 Delete가 없으면 레벨 선택을 지우는 `DELETE` 명령을 부른다(`ActorBrowsingMode.cpp`). 그래서 검색이나 접힘으로 보이지 않는 고른 Actor도 지우고, 컴포넌트가 골라져 있으면 컴포넌트를 지운다. Edit 메뉴의 Delete는 PA6에서 같은 함수에 잇는다. 지울 수 없는 컴포넌트뿐이면 Actor를 지우지 않고 명령이 꺼진다(UE도 Actor를 지우지 않는다).
10. **부착 판정.** `ComponentAttachCheck`의 값마다 글이 하나다. 순서는 UE와 같다.

| 판정 | 글 |
|---|---|
| 끄는 것이 SceneComponent가 아님 | The selected component is not a scene component and cannot be attached to other components. |
| 끄는 것이 선언 subobject이거나 루트 | The selected component is part of the actor class and cannot be moved. |
| 여럿 가운데 옮길 수 없는 것이 있음 | One or more of the selected components cannot be attached. |
| 자기 자신 | Cannot attach {Name} to itself. |
| 자기 자손 | Cannot attach {Name} to one of its children. |
| 놓는 곳이 SceneComponent가 아님 | Cannot attach to this component as it is not a scene component. |
| 이미 루트에 붙어 있고 루트에 놓음 | {Name} is already attached to {Target}. |
| 지금 부모(루트가 아님)에 놓음 | 받는다: Drop here to detach {Name} from {Target}. |
| 게임 컴포넌트를 에디터 전용 아래로 | Cannot attach game components to editor-only ones. |
| Static을 Movable·Stationary 아래로 | Cannot attach Static components to movable ones. |
| Stationary를 Movable 아래로 | Cannot attach Stationary components to movable ones. |
| 받음 | Drop here to attach {Name} to {Target}. |

여럿이면 받는 글은 "the selected components"를 쓴다. Actor 행에 놓으면 루트에 놓은 것과 같다. 고른 것 가운데 조상이 함께 있으면 자식은 빼고 옮긴다. 월드 변환은 지킨다(UE `KeepWorldTransform`). 놓는 순간 다시 판정한다.
11. **두 번 누르기.** 알림 `EditorWorldSource::RequestFrame(objects)`를 새로 둔다. 레벨 viewport 패널마다 이 알림을 받아 자기 화면을 그 대상에 맞춘다. 트리는 누른 행의 객체를 보낸다(UE도 누른 컴포넌트를 넘긴다). 편집기 선택을 쓰지 않으므로 잠긴 탭에서도 누른 것에 맞춘다. Actor 행은 Actor에 맞춘다. Outliner는 지금 선택을 보내는 `RequestFrameSelection`을 부른다.
12. **키와 문맥 메뉴.** 트리에 초점이 있으면 셸 Generic 명령(Duplicate·Rename·Delete)을 먼저 받고, 받지 않은 키는 viewport로 넘긴다(37장 STD276). 고른 컴포넌트가 있으면 이 세 명령의 키는 꺼져 있어도 넘기지 않는다. 넘기면 잠긴 탭에서 편집기 선택(다른 Actor)을 복제하거나 지운다. Inspector는 LevelEditor 모듈을 모르므로 셸 객체 `LevelViewportKeys`(EditorFramework, `PanelContext::levelKeys`)로 보내고 LevelEditor가 받는 쪽을 건다. 문맥 메뉴는 Rename·Delete와 Undo·Redo다. Undo·Redo의 글은 File 메뉴·Outliner와 같은 `UndoMenuText`·`RedoMenuText`다. 행이 아닌 빈 자리를 누르면 메뉴를 열지 않는다. 잠긴 탭에서도 편집할 수 있다. 그때 `ComponentEditTarget::selects`가 거짓이라 편집기 선택은 그대로이고 그 탭의 고름만 바뀐다. 잠긴 탭에서 고른 것을 지우면 남은 고름을 보이고, 남은 것이 없으면 Actor를 보인다.
13. **Tryout 중**에는 단추를 숨기고 이름·삭제·끌기를 끈다.

### 47.7 시험

- EditorTests(`ComponentTreeModel`): 부착 계층, 비 Scene 컴포넌트 자리, 이름 규칙, 키 안정, 다른 Actor에 부착된 자식 제외.
- EditorTests(`InspectorPanel`): 컴포넌트를 고르면 대상과 선택 집합, Actor 행으로 돌아오기, 여럿 고르기, 되돌리기, 잠근 탭, Actor 여럿이면 트리 접힘, 레벨 닫기.
- EditorTests(LevelEditor): 컴포넌트가 든 선택에서 Outliner 행·외곽선·F·Actor 명령, gizmo로 자식 컴포넌트만 옮기기, 루트 옮기기, 비 Scene 컴포넌트면 gizmo 없음.
- EditorTests(CT2): 컴포넌트 범주가 Actor 속성에 나옴과 순서, 합친 범주, instance 둘이면 묶음 행과 persistId, 쓰기·되돌리기·기본값이 컴포넌트에 감, Actor 여럿의 같은 필드 묶기, 비운 필드 제외, 더한 컴포넌트 제외, 컴포넌트 배치가 instance에만 적용됨, 고른 컴포넌트의 Transform 행.
- EditorTests(CT3): 더하기 자리(고른 것·루트·루트 없음·Scene이 아님), 기본 이름 번호, 이름 겹침·빈 이름·상한, 삭제 뒤 자식과 고를 것, 지울 수 없는 것이 섞인 선택, viewport Delete, 부착 판정 문구마다 양성·음성, 각각 되돌리기 하나와 중간 실패의 취소, 더하기 목록의 묶음 순서·검색·거름, 두 번 누르기 알림.
- EngineTests: Component `label` 저장·다시 읽기, 쿠킹 본문에 없음.
- self-test(CT3): 더하기 목록 캡처(InspectorAddComponent.ppm), Cube를 더한 뒤 열린 이름 편집 캡처(InspectorRenameComponent.ppm), 되돌리면 앞 트리.
- 화면: 실제 에디터에서 큐브·점 광원·트리거를 놓고 컴포넌트를 골라 필드가 바뀌는지, 값을 바꾸면 viewport가 따라오는지 캡처한다.
- EditorTests(글자색): Message Log 행을 고르면 글과 위치 글이 흰색이고, 풀면 돌아온다.

### 47.8 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| CT1 | 트리·선택·속성 대상·읽는 쪽·gizmo(47.4) | EditorTests, 실제 에디터 캡처 |
| CT2 | Actor 속성에 컴포넌트 범주(47.5) | EditorTests, 캡처 |
| CT3 | 더하기·이름·삭제·부착(47.6). `Component::label`은 Components 세션에 알린다 | EngineTests, EditorTests, 캡처 |

### 47.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-22 | 초안: UE 5.8 확인 사실, 결정 STD292–STD295, 단계 CT1–CT3 |
| 2 | 2026-12-22 | CT2의 UE 동작을 코드로 확인(47.1), 범주 합치기와 더한 컴포넌트 규칙(47.5) |
| 3 | 2026-12-22 | UE 고르기·정규화·이름 줄 확인(47.1), 이름 줄을 트리 위로(STD293), CT1 구현 세부(47.4.1), 삭제·두 번 누르기는 CT3으로 |
| 4 | 2026-12-22 | CT1 리뷰 반영(47.4·47.4.1 4·7): 접힘과 강조, 잠긴 탭의 사라진 컴포넌트, 짓기 실패 뒤 다시 짓기, 시각화 컴포넌트는 생길 때. UE와 다른 점: 컴포넌트를 고른 채 사각형으로 고르면 UE는 컴포넌트를, Rocks는 Actor를 고른다 |
| 5 | 2026-12-22 | CT2: UE의 instance 묶음 행·Transform 숨김 확인(47.1), 구현 세부(47.5.1), 시험(47.7). 리뷰 반영: 파괴 대기 컴포넌트, 묶음 행의 처음 펼침과 고급 묶음 |
| 6 | 2026-12-22 | CT3: UE 더하기 목록·이름·삭제 뒤 선택 확인(47.1), 구현 세부(47.6.1), STD301 |
| 7 | 2026-12-22 | CT3 구현에 맞춤(47.6.1 1·9·11·12): 부착 판정과 `Drop`, viewport Delete가 새 명령임, 맞추기 알림은 viewport 패널이 받음, 키 전달 `LevelViewportKeys`, 잠긴 탭의 편집 |
| 8 | 2026-12-22 | CT3 리뷰 반영(47.6.1 3·6·8·9·11): 보이는 이름과 겹침을 보는 이름을 하나로, 맞추기는 누른 것으로(잠긴 탭), 바꾸지 않은 이름은 받음, Outliner Delete, UE와 다른 묶음 |
| 9 | 2026-12-24 | 고른 행의 글자색: UE는 `TableView.Row`의 `SelectedTextColor`(흰색)로 바꾼다(`StarshipCoreStyle.cpp` 2192행). 컴포넌트 트리, Message Log, Projects, 클로딩 목록, 오디오 표가 회색 그대로라 파란 바탕에서 읽기 어려웠다. `EditorFramework/Style/ListRowColors.h`의 `ListRowTextColor`·`ListRowAccentColor`를 함께 쓴다. 강조색 글자(위치 링크)는 바탕과 같은 파랑이라 보이지 않던 것도 고침 |
| 10 | 2026-12-25 | 직접 고른 컴포넌트의 외곽선 표시가 `SelectedComponent`로 바뀜(렌더 45.2.13절 TNR1e) |
| 11 | 2026-12-31 | 더할 때 이동성을 부모에 맞춤(47.6.1 4·6): Spline Mesh를 움직이는 루트에 더하면 붙이지 못해 실패했다. 연 범위 안에서 더하는 `AddWithin` |
| 12 | 2027-01-02 | 행을 UE `SSubobject_RowWidget` 값으로 바꿈: 높이 24, 왼쪽 여백 4, 맨 위 행은 화살표 자리 없음, 아이콘 뒤 6, 계층 선 없음, 아이콘은 행 글자색. 바탕과 선택 색은 목록이 칠한다(UI 툴킷 53.16.3절) |
| 13 | 2027-01-02 | 이름 줄을 UE처럼 고침(47.4): 여백과 글꼴, 눌러서 이름 바꾸기(여럿이면 한꺼번에), "(Instance)"를 따로 보임, 트리의 둥근 바탕 |
| 14 | 2027-01-03 | 문맥 메뉴에서 Undo·Redo를 없애고 편집 묶음에 제목 "Edit"를 둠(UE 컴포넌트 메뉴). 고른 행의 조상을 강조함. UE의 Cut·Copy·Paste는 아직 없음 |
