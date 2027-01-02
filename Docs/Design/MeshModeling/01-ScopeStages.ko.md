# 1. 범위·모듈·단계·결정

## 1.1 범위

- 만드는 것: 도구 틀, 스킨 메시 편집기의 Toolbox, UE `SkeletalMeshModelingTools`가 등록하는 도구 모두(1.4절), Morph Target 관리.
- 나중에 이 틀 위에 얹는 것: 레벨의 모델링 모드(UE `ModelingToolsEditorMode`), 정적 메시 편집기의 도구. 틀은 이들을 막지 않게 만들지만 이 문서는 정하지 않는다.
- 바꾸지 않는 것: 레벨의 `EditorMode`, 지형과 식생의 도구, 천 칠하기. 이들은 누름 하나가 곧 편집 하나라 시작과 수락이 없다. Strata가 이 경계를 확인했다(2027-01-02).

## 1.2 모듈

새 에디터 플러그인 `Engine/Plugins/Editor/MeshModeling`이다. UE도 플러그인이고, 끄면 메시 편집기는 지금과 같다.

| 모듈 | 내용 | 기대는 것 |
|---|---|---|
| `MeshOperations` | 화면을 모르는 계산(고르게 하기, 밀어내기, 가중치 묶기 등). `DynamicMesh`를 받아 고친다. 어느 스레드에서나 부른다 | `DynamicMesh`, `AnimationRuntime`(자세의 행렬), 뒤에 `Animation`(본 계층) |
| `MeshModelingTools` | 도구 틀, 편집 중인 메시, 도구들 | `MeshOperations`, `EditorViewport`, `EditorBackend`, `DynamicMeshFramework` |
| `MeshModelingEditor` | Toolbox 패널, 메시 편집기에 붙이기 | `MeshModelingTools`, `EditorMesh`, `Inspector` |

엔진 모듈에 더하는 것은 넷이다: 기록부의 단계 떼기(2.4절), 스킨 가중치를 아는 메시 원본 변환과 `MeshChange::ByteSize`(3.1절), `DynamicMeshComponent`의 저장하지 않는 방식(3.2절), 메시 편집기의 확장 자리(4.1절).

## 1.3 이름 대응

| UE | Rocks |
|---|---|
| `UInteractiveTool` | `MeshTool` |
| `UInteractiveToolManager`, `UInteractiveToolBuilder` | `MeshToolSession`, `MeshToolRegistry`, `MeshToolDesc` |
| `EToolShutdownType` (Completed, Accept, Cancel) | `MeshToolEnd` (Complete, Accept, Cancel) |
| `UInputBehavior`, `UInputRouter` | 두지 않는다. `EditorViewportInteraction`을 쓴다(MMD2) |
| `UInteractiveGizmo` | 두지 않는다. `EditorViewportGizmoTarget`을 쓴다 |
| `UInteractiveToolPropertySet` | 도구마다의 리플렉션 class 하나(`MeshToolDesc::settings`). Inspector가 보인다 |
| `FToolCommandChange`, `HasExpired` | `MeshToolChange`, `MeshToolStep`, 단계 떼기(2.4절) |
| `USkeletalMeshEditingCache`, `USkeletalMeshBackedDynamicMeshComponent` | `SkinnedEditMesh` |
| "Editing Tools" 단추, Toolbox | 같은 글 |

## 1.4 단계

UE가 등록하는 도구는 `SKM/SkeletalMeshModelingToolsEditorMode.cpp` 354–421행, 묶음과 차례는 `SKM/SkeletalMeshModelingToolsEditorModeToolkit.cpp` 297–373행이다.

| 단계 | 내용 | 먼저 있어야 하는 것 |
|---|---|---|
| MM1 | 도구 틀과 기록부의 단계 떼기(2장). 구현, 빌드 전. 등록부를 모듈이 갖고 내놓는 것은 MM4와 함께 한다 | — |
| MM2 | 스킨 가중치와 morph를 아는 편집 메시와 변환(3.1절). 구현, 빌드 전 | — |
| MM3 | 편집 중인 메시: 자세를 따르는 미리보기, 적용, 버리기(3장) | MM1, MM2 |
| MM4 | Toolbox와 첫 도구 둘: Smooth, Offset(4장). 구현, 빌드 전 | MM3 |
| MM5a | Bind Skin, 도구가 보는 본과 정점 색([5장](05-BindSkin.ko.md)). 구현, 빌드 전 | MM4 |
| MM5b | Edit Skin Weights: 붓과 가중치의 색([6장](06-EditSkinWeights.ko.md)). 구현, 빌드 전 | MM5a |
| MM5c | Edit Skin Weights: 요소 고르기, 고른 정점의 편집, 거울([7장](07-EditSelectedWeights.ko.md)) | MM5b |
| MM5d | Edit Skin Weights: 본 잠그기, 따로 보기, 프로필, 다른 메시에서 옮기기 | MM5c |
| MM6 | Edit Skeleton | MM4 |
| MM7 | 속성: Attribute Editor, Paint Maps, Vertex Paint, 삼각형 묶음 만들기와 칠하기 | MM4 |
| MM8 | 변형: 조각 붓, 다시 나누는 조각 붓, Warp, Lattice, Displace | MM4 |
| MM9 | 모델링: PolyEdit, TriEdit, PolyDeform, 구멍 메우기, PolyCut과 요소 선택 | MM7의 삼각형 묶음 |
| MM10 | 메시 처리: Simplify, Remesh, Weld, Jacket, Project | MM4 |
| MM11 | 정점에 굽기 | MM7 |
| MM12 | Morph Target 관리(새로 만들기, 거울, 뒤집기, 합치기) | MM3 |
| MM13 | 스크립트로 메시 처리하기 | MM4 |

쓰임새가 큰 가중치 편집이 첫 실제 도구다. Smooth와 Offset은 그보다 작아 틀을 먼저 시험하기에 맞다.

## 1.5 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| MMD1 | 도구는 한 번에 하나다 | UE의 오른쪽 자리(`EToolSide::Right`)는 VR 입력용이고 에디터는 왼쪽만 쓴다 |
| MMD2 | 입력 동작 객체를 두지 않는다 | `EditorViewportInteraction`이 이미 누름, 끌기, 놓침, hover를 준다. 카메라와의 차례도 거기서 정한다 |
| MMD3 | 도구 안의 되돌리기를 문서 기록부에 넣고, 도구가 끝날 때 떼어 낸다 | 사용자에게는 되돌리기 줄이 하나다. 도구만의 줄을 따로 두면 세부 창의 편집과 차례가 섞일 때 어느 것을 되돌릴지 정해야 한다. UE는 끝난 도구의 항목을 `HasExpired`로 건너뛰고, 보이는 결과는 같다 |
| MMD4 | 단계 떼기는 선택 집합의 것을 넓힌다 | 기록부는 이미 `DetachSelection`으로 떼고 효과 없는 항목을 뺀다. 새 만료 판정을 더하면 되돌리기, 제목, 개수, 저장 상태가 모두 그것을 알아야 한다 |
| MMD5 | 고친 메시는 에셋이 아니라 편집 중인 메시에 쌓고, 적용할 때 에셋을 한 번 고친다 | 에셋을 고칠 때마다 다시 쿠킹하면 도구를 잇달아 쓸 수 없다. UE와 같다 |
| MMD6 | 수락의 기본은 에셋에 적용하기다. "도구만 끝내기"를 고르면 창이 닫힐 때까지 기억한다 | UE와 같다(`EToolAcceptAction`, 창마다의 값) |
| MMD7 | 창의 저장은 적용하지 않은 변경을 먼저 적용한다. 모두 저장과 자동 저장은 적용하지 않는다 | UE와 같다(`HandlePreSaveAsset`은 창의 저장에서만 불린다). 모두 저장은 남은 변경이 있는 메시의 이름을 Warning으로 알린다 |
| MMD8 | 수락과 에셋 적용을 되돌리기 하나로 묶는다 | UE는 둘이고, 도구마다 Transaction을 따로 만들어 묶을 자리가 없어서라고 주석에 적었다(`EM` 1746–1750행). 우리는 세션이 둘 다 연다 |
| MMD9 | 버리기는 되돌릴 수 있는 단계다. 그래서 묻지 않는다 | UE와 같다. 창 닫기 물음의 계약(되살릴 수 있는 방법으로만 버린다)도 지킨다 |
| MMD10 | 밖에서 에셋을 고치는 명령은 시작하기 전에 확장에 알린다 | 편집 관찰자가 알릴 때는 이미 그 편집의 Transaction이 열려 있어 적용을 따로 기록할 수 없다 |
| MMD11 | 편집 메시의 morph는 위치 차이만 갖는다 | UE와 같다. 법선 차이는 스킨 메시 빌드가 다시 센다. 편집한 모양과 어긋난 옛 법선이 남지 않는다 |
| MMD12 | Bind Skin의 Geodesic Voxel은 어느 본도 닿지 못한 정점을 곧은 거리로 정한다 | UE대로면 떨어진 조각이 번호가 작은 본들을 똑같이 따른다. 뜻이 없는 값이고 알리지도 않는다 |
| MMD13 | 정점을 집을 때 광선과 눈에서 먼 정도로 고르고, 가려졌으면 다음 후보를 본다 | UE는 눈에 가장 가까운 하나만 본다. 촘촘한 메시에서 포인터 밑의 정점이 잡히지 않는다 |
| MMD14 | 더하거나 뺄 때는 단추가 아니라 고른 것의 종류를 잡는다 | UE에서는 Affected나 경계 고르기 뒤에 Shift와 Ctrl이 아무것도 잡지 못한다 |
| MMD15 | 거울은 고른 소스를 짝으로 갖는 대상을 모두 고친다 | UE는 처음 하나만 고쳐, 정점 밀도가 다른 두 쪽에서 옛 가중치가 드문드문 남는다 |
