# 머티리얼 에디터 — 7. 노드 속성(ME2 상세 설계)

[목차](README.ko.md)

## 7. 노드 속성

그래프에서 고른 노드의 속성을 Details 탭에서 보고 고친다(MED6). 상수 값, 텍스처, 파라미터 이름이 모두 여기서 바뀐다.

상태: 개정 7(2026-12-30 — 7.7절 핀을 만드는 배열 원소). 개정 6은 7.6절 머티리얼의 Usage다. ME2는 개정 5(2026-12-23)에서 끝났다.

### 7.1 확인한 사실

| 사실 | 근거 |
|---|---|
| UE는 고른 식 객체를 모두 Details에 넘긴다. 선택이 없거나 결과 노드면 머티리얼이다 | `MaterialEditor.cpp` `OnSelectedNodesChanged` |
| Details 탭이 뒤에 있으면 눈길만 끈다(`DrawAttention`) — 앞으로 오고 반짝이지만 키보드 초점은 그래프에 남는다 | `MaterialEditor.cpp` 8891행 `FocusDetailsPanel` |
| 이름 줄은 숨긴다(`HideNameArea`) | `MaterialEditor.cpp` 1685행 |
| `Desc`를 고치면 그래프 노드 말풍선 글이 같이 바뀐다 | `MaterialExpressions.cpp` 1712행 |
| Rocks 노드 속성은 struct Record 바이트다(`GraphNode::properties`). struct에는 이미 `Edit`·분류·편집 조건이 있다 | `MaterialSchema/Nodes/**/*Properties.h` |
| Record와 struct 값은 `SaveStructRecord`·`LoadStructRecord`가 서로 바꾼다 | `ObjectSerialization/StructRecord.h` |
| Inspector는 `FlattenStruct`인 `InstancedStruct`의 멤버를 자기 분류에 보인다. 대상마다 담긴 형이 다르면 그 행이 없다 | `InspectorInstanced_FlattenRows` 시험, 설정 화면(Strata 31장 STD129) |

### 7.2 결정

- **MED19 대리 객체로 보인다.** 개정 2가 적은 "Inspector struct 값 대상"은 만들지 않는다. 노드마다 대리 객체 `GraphNodeObject` 하나를 두고 Inspector에는 보통 객체로 넘긴다. 설정 화면이 STD129에서 같은 까닭으로 고른 길이다: Inspector의 읽기·쓰기·끌기·묶음 편집이 한 벌로 남는다.
- **MED20 대리 객체의 필드는 둘이다.** `properties`(InstancedStruct, `FlattenStruct`)와 `description`(String — `NodeLayout::bubble`)이다. 섞인 선택의 규칙이 여기서 저절로 나온다: 형이 같으면 그 속성이 모두 보이고, 다르면 `description`만 남는다. 속성이 없는 노드(Multiply 등)도 `description`은 보인다.
- **MED21 undo는 에셋 기록 하나다.** 대리 문서의 편집 기록은 쓰지 않는다. 대리 값이 확정될 때마다 바뀐 노드를 모아 그래프 명령 하나로 보내고, 되돌리기는 에셋 문서가 한다. 여러 노드를 한 번에 고쳐도 undo 하나다.
- **MED22 끄는 동안 노드가 따라 바뀐다.** 숫자를 끌면 그래프 명령의 bracket(`BeginInteraction`…`CommitInteraction`)으로 바로 반영하고, 놓을 때 undo 하나가 남는다. Esc로 끌기를 취소하면 bracket도 취소한다. 미리보기는 놓을 때 한 번만 다시 컴파일한다(UE `NotifyPostChange`가 `Interactive` 변경을 건너뛰는 것과 같다 — 우리는 문서 revision이 놓을 때만 오르고, 끄는 동안에는 저장하지 않은 변경의 사본도 쓰지 않는다).
- **MED23 되돌리기 화살표의 기준은 새 노드의 값이다.** `WriteNewNodeProperties`(식별자 없이)가 쓴 값과 견준다. 새로 만든 노드에는 화살표가 없다. 클래스 기본값과 견주면 `properties`가 비어 있어 모든 행에 화살표가 생긴다. 노드마다 따로 정하는 필드(파라미터 이름·id, 함수 입출력 id)에는 화살표가 늘 없다. 새 노드의 값도 노드마다 달라 견줄 기준이 없고, 되돌리면 이름과 연결이 지워진다. 그 필드 목록은 도메인이 안다(`GraphSchema::NodeIdentityFields`).
- **MED24 에셋 참조는 에셋 칸 하나다.** `MaterialAssetReference`는 멤버 둘(에셋, 기대 형)인 struct라 그대로 두면 펼쳐야 고를 수 있다. 다른 에셋 칸과 같은 칸(썸네일·선택기·끌어 놓기)으로 보이고, 노드 정의가 선언한 역할(`MaterialAssetReferenceRole`)에 맞는 에셋만 고르게 한다. 머티리얼 에셋 자신의 `MaterialAssetReference` 필드도 같은 칸을 쓴다. 칸이 고른 에셋의 형 이름을 `expectedClass`에 함께 쓰므로 그 멤버는 `DisplayOnly`가 아니라 `Edit`다(멤버 행은 숨긴다). 받을 에셋 형이 아직 없는 필드(specular profile 등)는 읽기 전용 칸이다.
- **MED25 쓰지 못하면 값을 되돌리고 알린다.** 그래프 명령이 거절하면(읽기 전용, 다른 끌기 중, 바이트 상한) 대리 값을 문서의 값으로 다시 읽고 Error 로그와 셸 알림을 낸다. 화면에만 바뀐 값이 남지 않는다.
- **MED26 설명을 쓰면 말풍선이 켜진다.** 빈 설명을 채우면 `bubbleVisible`을 켜고, 비우면 끈다. 그 밖의 편집은 켜진 상태를 바꾸지 않는다. UE는 노드 위 단추로 말풍선을 켜고 끄지만 Rocks 그래프에는 아직 그 단추가 없다. 켜지 않으면 쓴 글이 어디에도 보이지 않는다.

### 7.3 구조

1. **`GraphNodeObject`**(EditorBackend, 리플렉션 클래스). MED20의 필드 둘이다. 저장하지 않는다.
2. **`GraphNodeDocument`**(EditorBackend, `EditDocument` 파생). 자기 `ObjectRegistry` 위의 문서다. 형 등록부와 Name pool은 에셋 Registry의 것을 쓴다(값 안의 Name이 같은 pool이어야 Record가 맞는다). 읽기 전용은 그래프의 에셋 문서를 따른다. 노드 값 통째 바꾸기(담긴 형 바꾸기)는 `PermissionDenied`다.
3. **`GraphNodeEditing`**(EditorBackend). 문서·`EditDocuments`·`EditCommands`를 갖고 그래프 세션과 잇는다. 머티리얼을 모르므로 다른 그래프 편집기(Plume, StateTree)도 쓴다.
   - `Show(graph, nodes)`: 노드마다 대리 객체를 만든다. 같은 노드 목록이면 아무것도 하지 않는다. 대리 객체는 다음 `Show`까지 산다.
   - `Targets()`: 문서, 명령, 대리 객체(선택 순서)다.
   - 노드마다 바이트 둘을 기억한다: 문서의 바이트(`stored`)와, 대리 값을 다시 쓴 바이트(`canonical`)다. 빈 바이트(기본값)나 옛 버전 Record는 둘이 다르다. 확정 통지에서 대리 값을 Record로 쓰고 `canonical`과 다를 때만 명령에 넣는다. 그때 문서가 `stored`와 다르면 문서가 이기고 그 편집은 버린다(Warning).
   - 그래프 통지(`OnGraphEdited`)가 보이는 노드를 바꿨고 바이트가 기억한 것과 다르면 대리 값을 다시 읽는다. 자기가 쓴 변경은 바이트가 같으므로 다시 읽지 않는다.
   - 기록부 통지 중에는 대리 기록을 비울 수 없다(Busy). 미룬 일이 있으면 `SetOnPending`으로 알리고, 창이 다음 프레임에 `Flush`를 부른다.
   - 읽지 못하는 속성(새 버전 등)은 비워 보이고 문서의 바이트는 건드리지 않는다. 설명은 고칠 수 있다.
   - 거절은 `SetOnRejected`로 알린다(MED25의 셸 알림).
   - 속성 처리기가 값을 고쳐 쓰면 대리 값은 다음 `Flush`까지 옛 값이다. 그사이에 온 편집은 바뀐 필드만 문서 값에 얹는다. 처리기가 채운 값을 덮어쓰지 않는다.
   - 끄는 동안(MED22): 대리 편집이 시작되면 `SetOnPending`으로 알리고, 창이 프레임마다 `Flush`를 부른다. `Flush`는 대리 값이 문서와 다를 때 bracket을 열고(첫 변경 때) 쓴다. 한 프레임에 여러 번 움직여도 쓰기는 한 번이다.
   - 놓으면 마지막 값을 쓰고 bracket을 닫는다. 마지막 값을 쓸 수 없으면 bracket을 취소하고 알린다. 끌던 중간 값을 남기지 않는다(MED25). 취소하거나 창이 사라지면 bracket을 취소하고 대리 값을 다시 읽는다. 취소하지 못하면 다음 `Flush`가 다시 한다.
   - 끌기 명령(`BeginInteractive`)만 따라 바뀐다. Inspector의 회전과 비율 유지 끌기는 Transaction으로 묶으므로 끝날 때 한 번 쓴다. 지금 머티리얼 노드에는 그런 필드가 없다. 다른 그래프 편집기가 쓰게 되면 그때 넓힌다.
   - bracket을 열 수 없거나(다른 쪽이 끄는 중) 값이 거절되면 그 끌기는 놓을 때 한 번에 쓴다. 그때도 거절이면 알린다. 밖에서(문서 닫기) 취소된 bracket은 다시 열지 않고 문서가 이긴다.
   - 세션이 닫히면 대리 객체를 비우고 닫힌 상태가 된다. 대리 객체를 바꿀 때마다 옛 객체를 바로 회수한다(struct 형의 등록을 붙잡고 있으면 편집기 모듈을 내릴 수 없다).
   - `Differs`·`Reset`(`InspectorDefaultsProvider`): MED23의 기준과 견주고 되돌린다. 단위는 Record 필드다(중첩 struct는 안쪽 필드까지 내려간다). 되돌리기는 기준 Record의 필드를 옮긴 바이트로 그래프 명령 하나를 보내고, 돌아오기 전에 대리 값을 맞춘다. 속성 전체는 한꺼번에 되돌리지 않는다(`parameterId` 같은 식별자가 지워진다). 설명의 기준은 빈 글이다.
   - `Reset`은 대리 값을 끄는 중이거나 기록부 통지 중이면 `Busy`다. 끌기가 쓸 값과 섞이지 않는다.
   - 기준은 노드 종류마다 한 번 읽는다. 도메인 schema가 새 노드의 속성을 쓰지 못하면 화살표가 없고 Warning을 남긴다.
4. **Inspector 대상의 기준.** `InspectorTargets`에 `defaults`(`InspectorDefaultsProvider`)를 더한다. 있으면 보기의 기준 대신 쓴다. 한 보기가 머티리얼(클래스 기본값)과 노드(MED23)를 오가기 때문이다. 되돌리는 동안 오는 문서 통지로 행을 다시 만들지 않고, 끝난 뒤 한 번 다시 읽는다. `InspectorDefaultsProvider`는 EditorBackend로 옮긴다(`GraphNodeEditing`이 구현한다).
5. **세부 내용의 대상 바꾸기.** 셸 세부 공장이 주는 `AssetDetailsContent`에 `retarget`(`Delegate<Result<void>(const AssetDetailsTargets&)>`)을 더한다. `AssetDetailsTargets`는 문서·명령·객체 목록·기준이다. 비우면 처음 대상(에셋)으로 돌아간다. release 뒤에는 `WrongContext`다.
6. **머티리얼 창.** 캔버스의 선택 통지마다:
   - 선택이 없거나, 결과 노드가 들어 있거나, 읽지 못하면 머티리얼 객체를 보인다.
   - 그 밖은 고른 노드를 보인다.
   - Details 탭이 앞에 없으면 `ActivateTab` 뒤 `FlashTab`이다. 닫혀 있으면 열지 않는다. 초점은 옮기지 않는다.
   - 선택 통지는 배치 안에서도 온다. 그래서 다음 프레임에 바꾼다. 같은 프레임의 통지는 한 번으로 합친다. 대리 값을 끄는 중이면(Busy) 끝날 때까지 미룬다.
   - 거절 알림은 지금 Error 로그까지다. 셸 알림은 에셋 창 서비스(`AssetEditorWindow`)에 알림이 생기면 잇는다(Physics MX2d3가 `Notify`를 더한다).
   - 몸짓(테두리 고르기) 중에는 바꾸지 않고 끝날 때 한 번 바꾼다. 캔버스가 확정된 선택만 알리므로 따로 막지 않는다.

7. **에셋 참조 칸.** 모듈이 시작할 때 `MaterialAssetReference`의 struct 칸(`MakeAssetReferenceCell` — Strata 33.13절 11)을 등록하고 끝날 때 뗀다. 받을 형은 필드 id로 정한다(`MaterialReferenceType`): 노드 속성은 노드 정의의 역할에서 온다. 역할을 선언하지 않는 필드(머티리얼 에셋의 필드, Layer Stack의 배열, 곡선 atlas 행의 곡선)는 표에서 온다. 값이 든 `Optional` 필드도 같은 칸이다.

### 7.4 분류 순서

노드 속성 분류가 앞, `description`이 든 분류가 뒤다. UE에서는 `Desc`가 "Material Expression" 분류에 있다. Rocks는 공용 객체라 분류 이름이 "Node"다. 표시 이름은 "Description"이다.

### 7.5 하위 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ME2a | `GraphNodeObject`·`GraphNodeDocument`·`GraphNodeEditing`(보이기, 확정 쓰기, 다시 읽기, 거절 때 되돌리기) | 화면 없는 시험: 값 하나 → 명령 하나·undo 하나, 여러 노드 → undo 하나, undo 뒤 대리 값, 거절 뒤 대리 값 |
| ME2b | `InspectorTargets::defaults`, `retarget`, 머티리얼 창 고르기 규칙, 기준값·되돌리기 | 시험은 `GraphNodeEditing`·Inspector까지다. 머티리얼 창은 단위 시험에서 열 수 없어 self-test(`SelfCheckNodeDetails`)가 확인한다: Constant3을 고르고 Details에서 색을 바꾸면 문서와 노드가 바뀌고 undo 하나로 돌아간다. Constant3과 Multiply를 함께 고르면 대상이 둘이고 함께 갖는 필드는 설명뿐이다 |
| ME2c | 에셋 참조 칸(MED24) | Texture Sample의 텍스처를 고르기·끌어 놓기, 다른 형 거절 |
| ME2d | 끄는 동안 반영(MED22) | `GraphNodeEditing_Drag*` 시험 다섯(따라 바뀜·undo 하나, 취소, 다른 쪽 끌기, 밖에서 취소, 편집기가 먼저 사라짐)과 self-check(끄는 동안 노드의 값이 바뀌고 취소하면 돌아옴) |

주석 상자 속성도 같은 길로 보인다(NodeGraph 11.4.12절 GD-V100). 파라미터 묶음(`group`) 후보 목록은 ME7이다.

### 7.6 머티리얼의 Usage

고른 노드가 없을 때 Details는 머티리얼을 보인다. 그 가운데 Usage 분류의 `usage.vertexInputs`는 정점 입력 이름의 배열이라, 이름을 외워 직접 적어야 했고 틀린 이름도 그대로 들어갔다.

- **MED121 Usage는 사용 대상마다 체크 상자 한 줄이다.** UE의 `bUsedWith*` 속성과 같다. 저장 형식은 그대로다(배열에 이름이 있으면 켜짐).
  - **줄.** 사람이 고르는 사용 대상 열 가지다: Skeletal Mesh, Morph Targets, Clothing, Spline Mesh, Terrain, Plume Sprites, Plume Ribbons, Plume Mesh Particles, Render Target, Static Mesh. 이름은 "Used with Skeletal Mesh"처럼 적는다. 인스턴스 창의 사용 대상 묶음(15.5절)과 같은 표를 쓴다. `Polyte`는 쿠커가 정하므로 없다.
  - **Static Mesh는 고급 줄이다.** UE의 `bUsedWithStaticMesh`가 `AdvancedDisplay`다.
  - **UserInterface 머티리얼은 Static Mesh만 보인다.** UE `FMaterialDetailCustomization`과 같다. 영역을 바꾸면 바로 따라 바뀐다. 숨긴 줄의 값은 지우지 않는다.
  - **표에 없는 이름**이 배열에 있으면 그 이름 그대로 한 줄을 보인다. 끄면 배열에서 빠진다. 조용히 숨기면 무엇 때문에 셰이더가 늘었는지 알 수 없다. 이름은 `Name`처럼 ASCII 대소문자를 가리지 않으므로 `staticmesh`는 Static Mesh 줄이다.
  - **편집.** 한 번 누르면 undo 하나다. 켜면 배열 끝에 더하고, 끄면 같은 이름을 모두 뺀다. 이미 그 상태면 기록을 남기지 않는다.
  - **되돌리기 화살표의 기준**은 새 머티리얼이다(Static Mesh만 켜짐 — UE 기본값과 같다). 클래스 기본값은 빈 배열이라 쓰지 않는다.
  - **복사·붙여넣기**는 보통 bool 칸과 같은 글(`true`·`false`)이다.
  - **읽기 전용 문서**에서는 줄이 꺼진다.
- **구조.** UE처럼 창마다 거는 배치다(`AssetDetailsArgs::instanceLayouts`). `MaterialUsageLayout`이 `usage` 필드의 행을 숨기고 자기 줄을 넣는다. 사용자 정의 행만 남은 분류는 맨 뒤로 가므로 `SortCategories`로 7.4절 앞의 순서(Material, Layered Surface, Usage)를 지킨다. 창이 문서를 놓기 전에 배치도 문서를 놓는다.
- **자동으로 켜지 않는다.** UE의 `bAutomaticallySetUsageInEditor`에 대응하는 설정은 없다. 쿠커가 참조에서 사용 대상을 더하기 때문이다(MaterialSystem 8.4절). 그래서 툴팁은 직접 켜야 하는 경우를 적는다: 코드가 실행 중에 붙이는 머티리얼, 유도하지 않는 Render Target.
- **시험.** `MaterialUsageLayout_*`: 줄의 이름과 순서, 켜기·끄기·undo 하나, 같은 값, 되돌리기, 표에 없는 이름, 대소문자만 다른 이름, 영역에 따른 보임, 복사·붙여넣기, 읽기 전용, 문서를 놓은 뒤. 화면은 창의 self-check가 `MaterialUsages.ppm`으로 남긴다.

### 7.7 핀을 만드는 배열 원소

`Terrain.LayerBlend`의 `layers`, `Terrain.GrassOutput`의 `grassTypes`, `Terrain.PhysicalMaterialOutput`과 `RenderTrace.PhysicalMaterialOutput`의 `inputs`는 원소마다 핀을 만든다. 핀 키는 원소의 `id`로 만든다. Inspector의 더하기는 `id`가 0인 원소를, 복제는 `id`가 겹친 원소를 만들고, 둘 다 핀 계산이 `InvalidArgument`로 실패한다. 4장의 ME2 요구 사항인데 구현이 빠져 있었다.

- **MED122 원소의 id와 이름은 편집할 때 맞춘다.** 속성 처리기(`KeepPinElementsDistinct`)가 문서에 쓰기 전에 고친다. 그래서 undo는 하나이고, 되돌리기와 붙여넣기도 지난다.
  - **선언.** 노드 정의가 `PinElements`(`MaterialPinElementField`)로 배열, 원소 schema, 이름 필드를 알린다. 편집기는 노드 종류를 모른다. 잘못된 선언은 등록할 때 `InvalidArgument`다.
  - **id.** 0이거나 겹친 원소는 새 id를 받는다. 같은 id가 여럿이면 문서에서 그 id를 갖던 자리의 원소가 지키고, 없으면 첫 원소가 지킨다. 원소 수가 그대로인데 0이거나 겹치거나 이 노드에 없던 id면 값을 덮은 것(되돌리기, 다른 노드에서 붙여넣기)이므로 그 자리의 옛 id를 돌려준다. 연결이 남는다.
  - **이름.** `Terrain.GrassOutput`만 이름이 겹치지 않는다(UE `ValidateInputName`). 비면 "Input"이고 겹치면 "Grass_1"처럼 번호를 붙인다. 고친 원소의 이름만 바꾼다. UE는 겹친 원소 가운데 앞의 것을 바꾸므로 고치지 않은 핀의 이름이 달라진다. 결함으로 보고 따르지 않는다. LayerBlend의 layer 이름은 겹쳐도 된다(UE와 같다).
  - 고칠 것이 없는 편집의 바이트는 그대로다. 옛 문서의 겹친 이름은 그 원소를 고칠 때만 바뀐다.
- **MED123 물리 재질 핀은 에셋의 이름을 보인다.** UE `GetInputName`과 같다. 핀 계산은 에셋을 읽지 않으므로 서술 이름은 "Input 1"부터 세는 번호이고, 화면만 바꾼다(`MaterialAssetTitles::ReadPinName`, 노드 제목의 에셋 이름과 같은 길). 재질을 고르지 않았거나 모르는 에셋이면 번호 이름이 남는다. UE는 "None"을 보인다. 에셋의 이름을 바꾸면 다음 프레임에 따라온다.
- **시험.** `MaterialPinElements_*`(더하기와 복제, 값 덮기, 고친 원소만 바뀜, LayerBlend의 값 보존과 id 발급 실패, 에셋 이름 핀), `MaterialNodeLibrary_PinElements`(선언 검사). 창의 self-check(`SelfCheckPinElements`)는 Details의 배열 명령으로 지형 grass 출력의 원소를 더해 처리기가 이어졌는지 본다. 화면은 `MaterialPinElements.ppm`이다.
