# Rocks Strata — 47. Inspector 컴포넌트 트리(CT 상세 설계)

[목차](README.ko.md)

## 47. Inspector 컴포넌트 트리(CT 상세 설계)

[29장](29-Inspector.ko.md) STD116이 "ST9b와 함께"로 미룬 구성 요소 트리의 기준이다. Actor를 고르면 Inspector 위쪽에 그 Actor의 컴포넌트를 보이고, 컴포넌트를 고르면 아래에 그 필드를 보인다. 상태: 개정 1(2026-12-22 — 초안). 사용자 보고: "인스펙터에서 액터안에 있는 컴포넌트 선택이 안되다보니, 기본 필드들만 보여지고 있음". 순서는 지금 묶음(ST9c1d·ST7f2·ST9c2b) push 뒤, UD2 앞이다(사용자 확정).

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

Actor를 골랐을 때 컴포넌트의 범주(Static Mesh·Materials 등)도 나오는 까닭은 다음과 같다(코드로 확인).

| 단계 | 근거 |
|---|---|
| `UActorComponent`가 `DefaultToInstanced`라서, 컴포넌트 형 필드에는 모두 `EditInline`이 붙는다 | `Components/ActorComponent.h` 159행, UHT `UhtObjectProperty.cs` 78–81행 |
| `EditInline` 필드는 `EditInlineNew` 노드가 되고 가리키는 객체의 속성을 자식으로 갖는다 | `PropertyEditor/Private/PropertyNode.cpp` 334–343행 |
| 필드가 읽기 전용(`VisibleAnywhere`)이면 한 줄로 그리지 않고 객체 안으로 들어가, 그 속성들을 각자의 범주에 넣는다 | `SPropertyEditorEditInline::Supports`(`!IsPropertyConst()`), `DetailLayoutHelpers.cpp` `UpdateSinglePropertyMapRecursive` |
| 필드를 고칠 수 있으면(`EditAnywhere`) 펼칠 수 있는 한 줄이다 | 같은 함수(`bIsEditInlineNew`면 안으로 들어가지 않는다) |
| 이름이 같은 범주는 하나로 합쳐진다. 어느 필드에서 왔는지는 instance 이름으로만 남는다 | 같은 함수(`DefaultCategory`, `InstanceName`) |

### 47.2 Rocks 지금

- `SelectionSet`은 Actor와 Component handle을 모두 담을 수 있다(18장). 그러나 LevelEditor의 읽는 쪽(Outliner, 외곽선, gizmo, F 맞추기, 선택 명령)은 원소가 모두 Actor라고 본다.
- `InspectorPanel::Follow`는 선택 원소를 그대로 보기의 대상으로 준다. 형이 섞이면 공통 필드만 남는다.
- `Component`에는 표시 이름이 없다. 선언 subobject는 필드 이름이 있고, 더한 컴포넌트는 타입 이름뿐이다.
- `WorldCommands`에 `AddComponent`·`DestroyObjects`·`Attach`·`Detach`가 있다. 루트와 선언 subobject는 지울 수 없다.

### 47.3 결정

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD292 | **선택 집합은 UE와 같다.** 컴포넌트를 고르면 `[Actor, 컴포넌트…]`이고 Actor가 늘 함께 있다. 읽는 쪽은 새 도우미 `LevelSelectionView`로 Actor와 컴포넌트를 나눠 읽는다 | 컴포넌트 선택을 Inspector 안에만 둠(gizmo·되돌리기가 따르지 않는다) | 확정(권장안) |
| STD293 | **트리는 `InspectorPanel`이 갖는다.** `InspectorView`는 대상만 받는 지금 모습 그대로다. 에셋 창·설정 창에는 트리가 없다 | `InspectorView` 안에 넣음 | 확정(권장안) |
| STD294 | **Component에 EditorOnly 필드 `label`을 둔다.** 비면 선언 필드 이름이나 타입 이름을 보인다. 한 Actor 안에서 겹치면 번호를 붙인다 | 이름 바꾸기 없음 | 확정(권장안) |
| STD295 | **gizmo는 고른 컴포넌트를 옮긴다.** 고른 것이 SceneComponent면 그 상대 Transform을 쓰고, 아니면 gizmo를 숨긴다. 루트를 고르면 Actor를 옮기는 것과 같다 | 늘 Actor를 옮김 | 확정(권장안) |

### 47.4 CT1 — 트리와 선택

- **배치.** `InspectorPanel`은 세로 splitter다. 위는 `ComponentTreeView`, 아래는 지금 보기다. 처음 비율 0.2, 최소 높이 80이고 비율은 사용자별로 저장한다. 트리는 Actor가 정확히 하나일 때만 보인다. 여럿이거나 없으면 접고 지금처럼 보인다.
- **모델 `ComponentTreeModel`.** 뿌리는 Actor 행이고, 그 아래 루트 컴포넌트와 부착 자식, 끝에 SceneComponent가 아닌 컴포넌트다. 다른 Actor에 부착된 것은 넣지 않는다. Transient 시각화 컴포넌트도 넣지 않는다. 문서 revision이 바뀌면 다시 짓고, 키는 객체라 펼침과 선택이 이어진다. 처음에는 모두 펼친다.
- **행.** 클래스 아이콘(16×16 SVG)과 이름이다. 선언 subobject는 이름 뒤에 필드 이름을 괄호로 보인다. 툴팁은 Class·Source·Mobility·Asset·Editor Only다.
- **고르기.** 47.1의 규칙이다. 선택은 되돌리기 기록 하나다. Ctrl·Shift로 여럿을 고르면 속성은 공통 필드를 보인다.
- **속성 대상.** 컴포넌트를 골랐으면 그 컴포넌트들, 아니면 Actor다. 이름 줄도 대상을 따른다.
- **잠금.** 잠근 탭은 자기 Actor와 컴포넌트 선택을 따로 갖고 편집기 선택을 바꾸지 않는다.
- **읽는 쪽 고치기(STD292).** Outliner는 Actor 행만 맞춘다. 외곽선은 고른 컴포넌트만, 없으면 Actor 전체다. F는 고른 컴포넌트의 범위다. Actor 명령(복제·삭제·부착)은 Actor만 본다.
- **삭제 키.** 초점이 트리면 컴포넌트를, viewport·Outliner면 Actor를 지운다.
- **gizmo(STD295).**

### 47.5 CT2 — Actor 속성에 컴포넌트 범주

UE와 같다(47.1). 선언 subobject 컴포넌트의 범주를 Actor 속성에 함께 보인다. 이름이 같은 범주는 하나로 합친다. 선언 subobject는 바꿔 낄 수 없으므로 모두 UE의 읽기 전용 필드에 해당하고, 한 줄로 접어 보이는 경우는 없다. 실행 중에 더한 컴포넌트는 필드가 아니므로 Actor 속성에 나오지 않고 트리에서 골라야 보인다. 쓰기 대상은 그 컴포넌트다. 지금 Transform 구획(`AddObjectSection`)을 필드 전체를 보이는 구획으로 넓힌다. 같은 타입 Actor 여럿을 고르면 같은 필드의 컴포넌트끼리 묶어 함께 편집한다. 29장 범위라 물리 세션(ST6d8)과 순서를 맞춘다.

### 47.6 CT3 — 편집

| 조작 | 하는 일 |
|---|---|
| 더하기 단추 | 이름 줄 오른쪽 "+ Add"다. 검색 칸과 범주별 컴포넌트 타입 목록을 연다. 고르면 고른 SceneComponent(없으면 루트) 아래에 만들고, 새 컴포넌트를 골라 이름 편집을 연다. 루트가 없으면 새 SceneComponent가 루트가 된다 |
| 이름 바꾸기 | F2, 문맥 메뉴. 빈 이름이면 기본 이름으로 돌아간다. 선언 subobject는 바꿀 수 없다 |
| 삭제 | Delete, 문맥 메뉴. 루트와 선언 subobject는 꺼진다. 자식은 지운 것의 부모에 다시 붙고 월드 변환을 지킨다 |
| 복제·복사·잘라내기·붙여넣기 | 클립보드 형식이 Actor 복사(PA6)와 같아야 하므로 PA6와 함께 한다 |
| 끌어 놓기 | 다른 컴포넌트에 부착, 부모에서 떼기(루트 아래로). 판정과 문구는 47.1이다. 새 루트로 만들기는 구조 명령이 없어 후속이다 |
| 두 번 누르기 | viewport를 그 컴포넌트에 맞춘다 |

- 모든 조작은 되돌리기 기록 하나다. Tryout 중에는 편집이 꺼진다.
- 더하기 목록은 구체 타입만 보이고, 추상·Transient·에디터 전용 도구 타입은 뺀다. 범주는 타입 메타에서 읽는다. 없으면 "Other"다.

### 47.7 시험

- EditorTests(`ComponentTreeModel`): 부착 계층, 비 Scene 컴포넌트 자리, 이름 규칙, 키 안정, 다른 Actor에 부착된 자식 제외.
- EditorTests(`InspectorPanel`): 컴포넌트를 고르면 대상과 선택 집합, Actor 행으로 돌아오기, 여럿 고르기, 되돌리기, 잠근 탭, Actor 여럿이면 트리 접힘, 레벨 닫기.
- EditorTests(LevelEditor): 컴포넌트가 든 선택에서 Outliner 행·외곽선·F·Actor 명령, gizmo로 자식 컴포넌트만 옮기기, 루트 옮기기, 비 Scene 컴포넌트면 gizmo 없음.
- EditorTests(CT3): 더하기 자리, 루트 없음, 이름, 삭제 뒤 자식, 부착 판정 문구마다 양성·음성, 각각 되돌리기 하나.
- EngineTests: Component `label` 저장·다시 읽기, 쿠킹 본문에 없음.
- 화면: 실제 에디터에서 큐브·점 광원·트리거를 놓고 컴포넌트를 골라 필드가 바뀌는지, 값을 바꾸면 viewport가 따라오는지 캡처한다.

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
