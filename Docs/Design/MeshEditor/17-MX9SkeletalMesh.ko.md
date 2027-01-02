# 17장. 스킨 메시 편집기의 나머지(MX9) 세부

상위: [메시 편집기](README.ko.md). 결정은 [2장](02-EditorFrame.ko.md) MXD12와 이 장의 17.2절이다.

스킨 메시 창에 UE Skeletal Mesh Editor가 가진 나머지를 만든다: Skeleton 트리, 본과 소켓의 화면 표시와 편집, Morph Target Previewer, Anim Curves, Find/Replace, 에셋 가족 줄. UE가 Persona로 여러 편집기에 함께 주는 부품이므로 상태와 화면을 메시 창에서 떼어 둔다(2장 MXD12).

UE 근거의 경로 약어: `SK/` = `Engine/Source/Editor/SkeletonEditor/Private/`, `PE/` = `Engine/Source/Editor/Persona/Private/`.

## 17.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX9a | 스켈레톤 모델과 고르기 상태, Skeleton 탭(본·가상 본·소켓 트리, 찾기, 거르기, 표시 옵션) | MX5 |
| MX9b | viewport의 본·소켓 그리기와 클릭으로 고르기, 본 표시 메뉴, F로 맞추기 | MX9a, MX8e의 도구 |
| MX9c1 | 소켓 편집: 더하기·이름 바꾸기·지우기·복사와 붙여넣기·부모 바꾸기·메시 소켓 만들기와 스켈레톤으로 올리기(17.7절) | MX9b |
| MX9c2 | 고른 소켓의 Details 탭과 gizmo(17.8절) | MX9c1, MX8f의 gizmo |
| MX9d | 본 자세 미리보기: Details의 본 변환 값, gizmo로 돌리기·옮기기, Reset Bone Transforms(17.13절) | MX9c, 요청 MXR19(17.6절) |
| MX9e1 | 가상 본 더하기·이름 바꾸기·지우기(17.9절) | MX9c1 |
| MX9e2 | Translation Retargeting 열과 메뉴(17.9절) | MX9e1 |
| MX9e3 | Blend Profile 열과 메뉴(17.9절) | MX9e2, 스켈레톤의 `blendProfiles`(AnimationComposition ACM11a) |
| MX9f1 | Morph Target Previewer: 목록, 가중치 미리 보기, 이름 복사(17.10절) | MX5 |
| MX9f2 | morph target 이름 바꾸기·지우기(17.10절) | MX9f1 |
| MX9f3a | 파일에서 넣은 morph target의 기록과 원본 쓰기, 재임포트가 남기는 일(17.10절) | MX9f2 |
| MX9f3b | morph target 임포트·재임포트의 단추, 메뉴, 흐름(17.10절) | MX9f3a |
| MX9g1 | 메시의 커브 정보 데이터와 런타임(17.11절) | MX9a |
| MX9g2 | Anim Curves 탭과 고른 커브의 Details(17.11절) | MX9g1, MX9c2 |
| MX9g3 | 메시 커브 정보의 Unreal 교환(17.11절) | MX9g1 |
| MX9h1 | Find/Replace의 이름 태그와 데이터 함수(17.12절) | MX9g1, MX9f2 |
| MX9h2 | Find/Replace 탭과 찾기(17.12절) | MX9h1 |
| MX9h3 | 여러 에셋의 바꾸기와 지우기(17.12절) | MX9h2, MX9g2 |
| MX9i | 관련 에셋 줄(UE asset family shortcut bar), Toolbox([20장](20-MX9iRelatedAssets.ko.md)) | 애니메이션 편집기(EditorAnimation) |

만들지 않고 미루는 것과 까닭이다.

- Mesh Controller Mapping: Control Rig 대응이 없다.
- 블렌드 마스크(UE Add Blend Mask, 열 메뉴의 "Blend Masks" 묶음): 스켈레톤의 블렌드 프로필에 마스크 방식이 없다(`BoneBlendProfileMode`는 Time과 Weight뿐). 데이터가 생기면 MX9e3의 메뉴에 더한다.
- Attached Assets(Add Preview Asset): 스켈레톤·메시에 미리보기 부착 데이터가 없다.
- Selected Bone Weight·Selected Morph Target Vertices 겹쳐 보기: 렌더러의 보기가 먼저 있어야 한다(MX8h와 함께).
- Bake Out Materials: 머티리얼 굽기가 먼저 있어야 한다.

## 17.2 결정

- **MXD36 두 에셋.** 본 계층은 메시와 스켈레톤이 저마다 갖고, 소켓도 둘 다 가질 수 있다. 트리는 메시의 본을 바탕으로 하고, 스켈레톤에만 있는 본도 보인다(UE는 스켈레톤의 본을 모두 보이고 메시에 없는 본을 흐리게 그린다). 메시에 스켈레톤이 없으면 메시의 본과 메시 소켓만 보이고 스켈레톤을 고치는 명령은 꺼진다.
- **MXD37 두 에셋의 편집.** 소켓과 가상 본, 커브 정보는 편집 필드로 드러난 값이 아니다. 그러므로 `EditRecorded`로 고칠 에셋의 객체만 기록하고 쓴다(11.4절 1과 같은 길). 스켈레톤을 고치면 스켈레톤 패키지가 dirty가 된다. 메시 창의 Save는 메시만 저장한다. UE도 같다. 스켈레톤이 읽기 전용이면 스켈레톤 명령만 꺼진다. 메시 창의 Anim Curves는 메시의 커브 정보를 고친다(17.11절).
- **MXD38 고르기.** 본·가상 본·소켓은 번호가 아니라 종류와 이름, 어느 에셋의 것인지로 고른다. 문서가 바뀌면 이름으로 다시 찾는다. 고르기는 실행 취소 대상이 아니다(MX8d와 같다). UE의 selection도 이름으로 되찾는다(`SK/SSkeletonTree.cpp` FScopedSavedSelection).
- **MXD39 섹션 고르기와의 관계.** viewport의 클릭은 본과 소켓이 먼저, 섹션이 다음이다. 클릭은 앞에 고른 본·소켓과 섹션 강조를 모두 지우고 누른 것 하나만 고른다(UE `HandleClick`이 먼저 모두 지운다). 빈 곳을 누르면 아무것도 고르지 않은 채가 된다. Ctrl로 본·소켓을 더하거나 뺄 때는 아무것도 지우지 않는다. Ctrl을 누르고 본·소켓이 아닌 곳을 누르면 아무 일도 없다. Skeleton 탭에서 고를 때는 섹션 강조가 그대로다.
- **MXD40 표시 설정의 자리.** 본 그리기 종류, 로컬 축, 여러 색, 트리의 거르기 옵션(펼친 채 거르기·부모 숨기기·본 번호)은 사용자 설정(`SkeletonViewSettings` — `SkeletonView` 모듈, 애니메이션 창들도 같은 값을 쓴다)에 저장한다. UE의 `UPersonaOptions`에 있는 값이다. 소켓 보기와 본 이름은 창마다 있고 처음은 꺼져 있다. 본 거르기(All 등)와 소켓 거르기도 창을 열 때마다 처음 값이다(UE와 같다). 본 크기는 메시 에셋에 있다(17.5절 5).

## 17.3 MX9a — 모델과 고르기 상태

`EditorMesh/Private/Skeleton/`에 둔다. 애니메이션 창들도 쓰는 모델, 고른 것, 거르기, 트리의 공용 부분, 뼈대 그리기는 `SkeletonView` 모듈로 옮겼다(AnimationGraph 23.8절). 17.4절과 17.5절의 동작은 그대로다.

1. **`SkeletonModel`.** 트리와 viewport가 함께 읽는 사본이다. 문서의 revision이 바뀌면 다시 읽는다.
   - 본: 이름, 부모 번호, 보일 번호, 메시에 있는지, 지금 그리는 LOD에 필요한지(`SkinnedMeshLodInfo::requiredBones`), 그 LOD에서 가중치가 있는지(`boneMap`). 자손에 가중치가 있는 본도 가중치가 있는 것으로 본다(UE `ActiveBoneIndices`). 기준 변환은 viewport가 쓰는 MX9b에서 더한다. 차례는 메시의 본 차례이고, 스켈레톤에만 있는 본이 그 뒤에 부모가 먼저 오게 붙는다.
   - 가상 본: 이름, 소스 본, 타깃 본. 부모는 소스 본이다.
   - 소켓: 이름, 부모 본, 어느 에셋의 것인지, 같은 이름이 다른 에셋에도 있는지(UE `bIsCustomized`). 상대 변환은 MX9b에서 더한다. 부모 본이 없는 소켓은 뿌리에 보인다.
   - LOD 정보는 로드된 미리보기 메시에서 읽는다. 로드 전이면 메시의 모든 본을 필요하고 가중치가 있는 것으로 본다. `MeshPreview`가 그리는 메시나 LOD가 바뀔 때만 알리고, `MeshSkeletonTools`가 본 번호를 이름으로 바꿔 상태에 넣는다. 로드한 메시의 이름은 편집기와 다른 pool의 것일 수 있어 글로 찾는다. 그 이름은 상태가 간직해 에셋을 다시 읽은 뒤에도 쓴다.
2. **`SkeletonSelection`.** 고른 항목 목록과 바뀜 알림이다. 항목은 `SkeletonItemRef{kind, name}`이고 kind는 Bone·VirtualBone·SkeletonSocket·MeshSocket이다. 트리는 여럿을 고를 수 있고, viewport는 마지막에 고른 하나를 움직인다. `KeepIn(model)`이 없어진 항목을 뺀다.
3. **읽기 실패.** 메시나 스켈레톤을 읽지 못하면 앞 사본을 버리고 비우고 Warning을 한 번 남긴다. 창은 그대로 열린다. 실패가 이어지는 동안 Warning을 되풀이하지 않는다. 다음 편집이나 실행 취소에서 다시 읽는다.
4. **스켈레톤의 편집.** 스켈레톤만 고친 편집은 메시 문서의 revision을 올리지 않는다. 그러므로 `SkeletonWatch`가 편집 observer와 Transaction listener로 그 스켈레톤이 바뀐 것을 듣는다. 메시의 스켈레톤 참조가 바뀌면 새 스켈레톤을 듣는다. 값이 같으면 알리지 않는다.

## 17.4 MX9a — Skeleton 탭

UE 근거는 `SK/SSkeletonTree.cpp` 230–760행, `SK/SkeletonTreeBuilder.cpp`, `SK/SkeletonTreeBoneItem.cpp`, `SK/SkeletonTreeSocketItem.cpp`다.

1. **자리.** 오른쪽 기둥 위 묶음의 첫 탭이다(2장 배치). 스킨 메시 창의 배치 판 번호를 하나 올린다. 이름은 "Skeleton Tree", 도움말은 "Skeleton Tree"다.
2. **윗줄.** 왼쪽에 "+" 단추(MX9c에서 Add Socket, MX9e에서 Add Virtual Bone이 들어간다 — 그전에는 보이지 않는다), 가운데 찾기 칸(빈 글 "Search Skeleton Tree..."), 오른쪽에 톱니 단추(거르기 메뉴)다. 톱니의 도움말은 `Showing: {본 거르기}, {소켓 거르기}`다.
3. **차례.** 본의 형제는 이름의 앞부분(대소문자를 가린다), 끝 숫자, 길이 차례다(`SkeletonTreeBuilder`와 같다). 가상 본과 소켓은 부모의 자식 가운데 앞에 오고, 나중에 만든 것이 먼저다.
4. **거르기 메뉴.**
   - Options: Filtering Flattens Hierarchy, Hide Parents When Filtering, Show Bone Index
   - Bones(하나): Show All Bones, Show Mesh Bones, Show LOD Bones, Show Weighted Bones, Hide Bones
   - Sockets(하나): Show Active Sockets, Show Mesh Sockets, Show Skeleton Sockets, Show All Sockets, Hide Sockets
   - 처음은 All Bones와 Active Sockets다. Active는 메시 소켓과, 같은 이름의 메시 소켓이 없는 스켈레톤 소켓이다.
   - 옵션은 사용자 설정(MXD40)에 쓴다. 설정 화면 모듈이 없는 창에서는 옵션 항목이 꺼진다. Editor Preferences에서 바꾼 값은 트리가 다음에 맞춰질 때 보인다.
5. **찾기.** 이름에 글이 든 항목이 남는다(대소문자 무시). 자손이 남는 부모는 흐리게 남고, Hide Parents가 켜져 있으면 빠지고 자손이 한 단계 올라온다. 본·소켓 거르기로 빠졌지만 자손 때문에 남은 부모도 같다. Flattens가 켜져 있으면 깊이 없이 늘어놓는다. 찾는 동안에는 모두 펼치고, 글을 비우면 찾기 전의 펼침으로 돌아간다. 글이 맞은 부분은 강조한다.
6. **행.** 아이콘, 이름, 꼬리글이다.
   - 본: 가중치가 있으면 밝은 이름, 없으면 흐린 이름이다. 지금 LOD에 필요하지 않으면 기울인 글과 다른 아이콘이다. Show Bone Index가 켜져 있으면 뒤에 `<{번호}>`가 붙는다. 번호는 스켈레톤의 본 번호이고, 가상 본은 스켈레톤의 본 다음부터 센다. 스켈레톤이 없으면 메시의 번호이고, 스켈레톤에 없는 본에는 붙지 않는다. 도움말은 상태를 말한다.
   - 소켓: 스켈레톤 소켓과 메시 소켓의 아이콘이 다르다. 메시 소켓은 꼬리글이 ` [Mesh]`(같은 이름이 스켈레톤에도 있음)나 ` [Mesh Only]`다.
   - 아이콘은 SVG다(`Engine/Content/Editor/Icons/MeshEditor/`): Bone, BoneNonWeighted, BoneNotRequired, VirtualBone, SkeletonSocket, MeshSocket.
7. **고르기.** 클릭·Ctrl·Shift·화살표는 목록의 기본이다. 다른 곳(viewport)에서 고르면 그 행의 부모를 펼치고 행이 보이게 스크롤한다. 거르기나 접힌 부모로 보이지 않는 항목은 고른 채로 두고, Ctrl로 더하거나 뺄 때도 남긴다. 편집으로 고른 항목이 없어지면 남은 것만 고른 채이고, 접힌 가지를 펼치거나 스크롤하지 않는다.
8. **문맥 메뉴.** MX9a는 본에 "Copy Bone Names"만 있다. 고른 본과 가상 본의 이름을 줄마다 하나씩(`\r\n`) 복사한다. 본을 하나도 고르지 않았으면 메뉴가 열리지 않는다. 두 번 누르기는 MX9c에서 소켓 이름 바꾸기가 된다.
9. **LOD가 바뀌면** 필요 본과 가중치를 다시 읽고 행을 맞춘다(UE `OnLODSwitched`). 펼침과 고른 것은 그대로다.

### 시험

- 모델: 메시와 스켈레톤의 본이 같을 때와 스켈레톤이 더 많을 때, 스켈레톤이 없을 때, 가상 본과 소켓의 부모, 부모 본이 없는 소켓, 두 에셋에 같은 이름의 소켓, LOD마다 필요·가중치, 문서가 바뀐 뒤와 읽기 실패.
- 차례: 끝 숫자(`Bone_2` < `Bone_10`), 가상 본과 소켓이 앞에 옴.
- 거르기: 본 다섯, 소켓 다섯, 찾기와 부모, 펼치기와 부모 숨기기 옵션, 글을 비운 뒤의 펼침.
- 고르기: 여럿, 이름으로 되찾기, 없어진 항목, 밖에서 골랐을 때의 펼침과 스크롤.
- 화면: 행의 글과 꼬리글, 도움말, 복사한 글, LOD를 바꾼 뒤, self-test 캡처(`SkeletalMeshSkeletonTree.ppm`).

## 17.5 MX9b — 본과 소켓 그리기

UE 근거는 `Runtime/Engine/Private/SkeletalDebugRendering.cpp`, `PE/AnimationEditorViewportClient.cpp` 2016–2400행, `PE/SkeletonSelectionEditMode.cpp`, `PE/SAnimationEditorViewport.cpp`·`PE/AnimViewportShowCommands.cpp`(메뉴), 색은 `UnrealEd/Private/PreferenceStubs.cpp` 152–157행이다.

1. **도구.** 스킨 메시 viewport의 도구는 `SkeletalMeshViewTool` 하나다. 천 칠하기 도구를 그 안에 품는다. 칠하는 동안(`BlocksPicking`)에는 본을 그리지 않고 그리기와 입력을 칠하기 도구로 넘긴다. 왼쪽 누름은 받은 도구가 뗄 때까지 갖는다. 키는 늘 칠하기 도구에 먼저 준다(H의 뗌과 수정키). 섹션 고르기와 F의 섹션 맞추기는 `MeshPreview`에 남고, 도구는 그 앞뒤에 물어 보는 함수를 건다.
2. **자세.** 미리보기 컴포넌트의 지금 component 공간 자세로 그린다. 로드 전이면 그리지 않는다. 메시에 없는 본은 그리지 않는다. 그리는 메시의 이름은 문서의 pool 이름으로 바꿔 둔다. 메시와 LOD가 바뀔 때만 다시 만든다.
3. **본.** 관절마다 본의 회전을 따른 선 구와, 자식마다 구와 구 사이를 잇는 네모뿔이다. 구는 원 셋(옆 수 10), 뿔은 밑면 넷과 옆 모서리 넷이다. 구의 반지름은 본 크기 그대로이고 본의 배율을 곱하지 않는다. 가장 앞 그룹에 그려 메시에 가리지 않는다.
   - 색(선형): 처음 (0, 0, 0.025), 고른 본 (0.2, 1, 0.2), 고른 본의 자손 (1, 1, 1), 고른 본으로 가는 뿔 (0.85, 0.45, 0.12), 가상 본 (0.4, 0.4, 1)이다. Multi-Color Bones가 켜져 있으면 처음 색이 번호마다 다르다(HSV: 색상 = 번호 × 황금비 × 90, 채도 0.75, 명도 1). 가상 본은 그대로다.
   - 고른 본과 그 자손에는 로컬 축 셋을 그린다. 길이는 본 크기다. 색은 sRGB (255, 80, 80), (80, 255, 80), (80, 80, 255)다.
   - 뿌리 본은 원점까지 빨간 뿔로 잇는다. Selected Only와 Selected and Children에서는 고른 본에 부모에서 오는 뿔을 (0.85, 0.45, 0.12)로 더한다. 부모를 그리지 않는 보기이기 때문이다.
4. **그리는 본.** None, Selected Only, Selected and Parents, Selected and Children, Selected and Parents and Children, All Hierarchy다. 처음은 Selected Only다(UE `DefaultBoneDrawSelection` 1). 그 가운데 지금 LOD가 평가하는 본과 가상 본만 그린다. 뿔은 그런 자식에게만 간다.
5. **본 크기.** 메시 에셋의 에디터 데이터 `SkeletalMesh::boneDrawSize`다(처음 1, 가장 작은 값 0.001 — UE `USkeletalMesh::BoneDrawSize`). 편집 화면에 드러나지 않고 쿠킹에 남지 않는다. 메뉴의 숫자 칸을 끄는 동안에는 화면만 바뀌고, 놓을 때 `EditRecorded`로 한 번 쓴다. UE는 움직일 때마다 메시를 고친다. 고칠 수 없는 메시면 칸이 꺼진다.
6. **소켓.** 부모 본에서 소켓까지 선을 긋고(부모 본이 없으면 원점에서), 소켓 자리에 크기 2의 선 마름모와 길이 4의 축을 그린다. 스켈레톤 소켓은 흰색, 메시 소켓은 빨강, 고른 소켓은 (1, 0.34, 0)이다. 마름모와 축은 로컬 축 표시가 All이거나 고른 소켓일 때(표시가 None이어도) 그리고, 클릭은 마름모만 받는다. Skeleton 탭의 소켓 거르기가 화면에도 적용된다: 탭의 거르기를 지나는 소켓만 그린다. UE와 달리 Active에서는 같은 이름의 메시 소켓이 있는 스켈레톤 소켓을 그리지 않는다. 두 소켓이 한자리에 겹쳐 어느 쪽을 누르는지 알 수 없기 때문이다. 거르기 값은 탭이 아니라 `SkeletonState`가 갖는다. 부모 본이 메시에 없거나 지금 LOD가 평가하지 않는 본이면 그 소켓은 그리지 않는다. Sockets 보기를 끄면 소켓을 그리지 않는다. 고른 소켓의 이름은 보기를 꺼도 쓴다.
7. **클릭.** 본(구와 뿔 어느 쪽이든)이나 소켓 마름모를 누르면 하나를 고른다. 관계는 MXD39다. Ctrl은 더하고 뺀다(UE viewport에는 없다). 오른쪽 클릭은 본이나 소켓을 고르기만 하고 메뉴를 열지 않는다. 답이 오는 사이 메시·LOD·스켈레톤이 바뀌었으면 없던 일이다.
8. **사각형 고르기.** 원근의 Ctrl+Alt 끌기와 직교의 끌기다. 관절이 상자 안에 있거나, 관절에서 자식까지의 선이 상자를 지나는 본을 모두 고른다(UE `FrustumSelect`). 앞에 고른 본·소켓과 섹션 강조는 지운다. 그리는 본이 None이면 아무 일도 없다. 상자에는 그리지 않은 본도 든다(UE와 같다). 닿은 본이 없으면 고른 것과 강조를 그대로 둔다(UE와 같다). UE와 다른 점: 지금 LOD가 평가하지 않는 본은 자세가 오래된 것이라 빠진다. 관절은 반지름 0.1 × 본 크기의 구가 아니라 점으로 본다. 한쪽 끝이 카메라 뒤인 선은 보지 않는다.
9. **F.** 강조한 섹션이 먼저다(13.5절). 다음은 고른 본과 소켓이다. 그 자리마다 반지름 30의 상자를 합쳐 맞춘다. UE는 처음 고른 하나만 맞춘다. 없으면 메시 전체다.
10. **메뉴.** viewport의 Show 메뉴에 "Skeletal Mesh" 묶음을 두고 그 안에 "Bones" 펼침 메뉴(도움말 "Bone Drawing Options")를 넣는다.
    - Show: Sockets, Bone Names, Multi-Color Bones(체크)
    - Bone Drawing: "Bone Draw Size:" 숫자 칸(슬라이더 0–10), All Hierarchy, Selected Only, Selected and Parents, Selected and Children, Selected and Parents and Children, None(하나)
    - Hierarchy Local Axes: All, Selected Only, None(하나 — 처음 All)
    - 명령 "Bones"(Shift+B)는 메뉴에 없다. All과 None을 오간다: None이 아니면 None, None이면 All이다.
    - 천 칠하기 중에도 메뉴 값은 바뀌고 끈 뒤에 보인다.
    - Editor Preferences나 다른 창에서 바꾼 값은 다음에 그릴 때 보인다. Realtime이 꺼져 있으면 viewport가 다시 그려질 때다.
11. **글.** 왼쪽 위 첫 줄은 칠하는 동안의 천 값이다(14.8절 8). Bone Names가 켜져 있으면 그리는 본의 이름을 `{번호}: {이름}`으로 쓴다. 번호는 그리는 메시의 번호다. 가상 본도 쓴다(UE는 뺀다 — 그린 본에 이름이 없으면 까닭을 알 수 없다). 고른 본과 소켓의 이름은 Bone Names가 꺼져 있어도 번호 없이 쓴다. 카메라 뒤의 것은 쓰지 않는다. 흰 글에 검은 그림자다. 한 화면에 2,000개까지 쓰고, 넘으면 Bone Names의 글을 모두 빼고 그 까닭을 왼쪽 위에 쓴다. 고른 본과 소켓의 이름도 이 수에 들고, 넘으면 고른 이름을 모두 뺀다. 한 프레임의 선은 40만 개까지이고, 넘게 될 소켓이나 본은 통째로 빼고 같은 자리에 알린다(16.6절과 같다). 이름 글은 정적 메시의 소켓 이름과 같은 `ViewportNameLabels`가 놓는다.
12. **미룸.** UE는 격리한 섹션이 쓰지 않는 본의 이름을 감춘다. 로드 사본에 섹션마다의 본 목록이 없어 하지 않는다.

### 시험

- 순수 함수: 그리는 본 여섯 보기, 자손, 여럿을 고른 때, 구·뿔·축·마름모의 선 수와 자리, 길이가 0인 뿔, 여러 색, 상자와 선분.
- 도구: 색과 고르기 id, LOD 밖의 본, 소켓 거르기, 클릭(본·소켓·빈 곳·섹션·Ctrl·오른쪽), 늦은 답, 사각형, F의 차례, 글, 본 크기의 끌기와 실행 취소, 칠하기 중과 칠하기를 끈 뒤.
- 명령과 메뉴: 등록 수, 하나만 고르는 항목, Shift+B, 설정 저장, 읽기 전용 메시.
- self-test 캡처: `SkeletalMeshViewportBones.ppm`, `SkeletalMeshViewportBonesMenu.ppm`.

## 17.6 요청

- **MXR19 미리보기 자세 덮어쓰기**(MX9d, 컴포넌트 세션): 미리보기 컴포넌트가 본 이름마다 local 변환을 덮어쓴 자세를 쓰게 한다. UE `UAnimPreviewInstance::ModifyBone`에 해당한다. 편집기 전용이고 저장하지 않는다. 덮어쓴 자세로 천과 물리도 움직여야 하므로 `PoseableMeshComponent`로 바꿔 쓰지 않는다. 받았다(EngineRuntime 38.16절).
- viewport 화면 글: 렌더 쪽 `ViewportTextBox`(Strata)가 오면 본 이름도 그것으로 쓴다.

## 17.7 MX9c1 — 소켓 편집

UE 근거는 `SK/EditableSkeleton.cpp` 43–133·278–900행, `SK/SSkeletonTree.cpp` 490–555·817–1060·1339–1480·2307–2353행, `SK/SkeletonTreeSocketItem.cpp`, `SK/SkeletonTreeBoneItem.cpp` 455–520행(놓기)이다. 편집은 `SkeletonEditing` 하나가 맡고 트리와 viewport가 함께 부른다.

1. **명령.** 명령 하나가 실행 취소 하나다. 실패하면 두 에셋과 고른 것은 그대로이고 "The sockets could not be changed."를 알린다.

   | 명령 | 실행 취소 글 | 하는 일 |
   |---|---|---|
   | Add Socket | Add Socket to Skeleton | 고른 본이나 가상 본 하나에 스켈레톤 소켓을 더하고, 고른 뒤 이름 바꾸기로 들어간다. 이름은 `{본}Socket`이다 |
   | Rename Socket(F2, 두 번 누르기) | Rename Socket | 소켓 하나를 골랐을 때다 |
   | Delete(Delete) | Delete Sockets | 고른 소켓을 모두 지운다. 본은 고른 채로 남는다 |
   | Copy Selected Sockets(Ctrl+C) | — | 고른 소켓을 클립보드에 쓴다 |
   | Paste Sockets(Ctrl+V) | Paste Sockets | 복사한 본에 붙인다. 그 본이 없으면 뿌리 본이다 |
   | Paste Sockets To Selected Bone(Ctrl+Shift+V) | Paste Sockets | 고른 본 하나에 붙인다 |
   | 끌어 놓기 | Re-parent Socket | 소켓 행을 본이나 가상 본 행에 놓아 부모를 바꾼다 |
   | Alt 끌어 놓기 | Copy Socket | 놓은 본에 복제하고 복제한 것을 고른다. 지금 부모에도 놓을 수 있다 |
   | Create Mesh Socket | Create Mesh Socket | 스켈레톤 소켓을 메시에 같은 이름으로 복사하고 고른다 |
   | Remove Mesh Socket | Delete Sockets | 스켈레톤 소켓을 덮은 메시 소켓을 지우고 스켈레톤 소켓을 고른다 |
   | Promote Socket To Skeleton | Promote Socket | 메시에만 있는 소켓을 스켈레톤에 복사한다. 메시 소켓은 남는다(UE와 같다) |

2. **이름.** 앞뒤 빈칸은 뗀다. 빈 이름은 "Sockets must have a name!"으로, "None"과 `_5`처럼 번호뿐인 이름은 "{Name} cannot be used as a name."(이름은 따옴표로 감싼다)으로, 같은 에셋의 다른 소켓이 쓰는 이름은 "Socket name in use!"로 막는다(대소문자 무시). 두 에셋에 같은 이름이 하나씩 있는 것은 된다.
   - 새로 짓는 이름(더하기·복제·붙여넣기)은 두 에셋 어디에도 없는 이름이다. 겹치면 `_0`, `_1` 순에서 비어 있는 첫 이름이다. 번호가 있는 이름은 번호를 떼고 센다. 이때 밑이름 자체는 비어 있어도 쓰지 않는다. UE는 더할 때 스켈레톤만 본다. 그러면 새 소켓이 같은 이름의 메시 소켓에 가려 탭과 화면에 보이지 않는다.
   - UE의 이름 바꾸기와 부모 바꾸기는 이름으로 메시 소켓을 먼저 찾는다. 그래서 같은 이름이 둘이면 고른 것과 다른 소켓이 바뀐다. Rocks는 고른 소켓을 바꾼다.
3. **어느 에셋인가.** 복제와 붙여넣기는 원래 소켓과 같은 쪽에 더한다. 메시에 스켈레톤이 없으면 스켈레톤 소켓은 메시에 붙인다. 소켓의 모든 값을 옮긴다(UE는 Create Mesh Socket·Promote·복제에서 `forceAlwaysAnimated`를 빠뜨린다).
   - 부모는 그 에셋의 본이나 스켈레톤의 가상 본이다. 메시에 없는 본에 메시 소켓을 붙이지 않는다(놓기는 거절하고, 붙여넣기는 그 에셋의 0번 본에 붙인다).
4. **부모 바꾸기.** 상대 변환은 그대로다. Shift와 함께 놓으면 기준 자세에서 화면의 자리가 그대로가 되게 상대 변환을 바꾼다. 가상 본의 기준 자세는 타깃 본의 자리다. 기준 자세는 소켓이 있는 에셋의 것이다. 앞 부모나 새 부모가 그 기준 자세에 없으면(타깃 본이 스켈레톤에만 있는 가상 본의 메시 소켓) 상대 변환을 그대로 두고 로그에 Warning을 남긴다. 부모가 같으면 아무 일도 없다. 끄는 동안 놓을 수 있는 행이면 강조하고 아니면 금지 표시를 보인다. 소켓 하나씩 끈다(UE와 같다).
   - 소켓 행의 도움말 끝에 "Hold Alt to duplicate the socket."과 "Hold Shift to keep the same absolute location on the new parent bone."을 붙인다.
5. **클립보드.** `rocksBoneSockets` 판 번호로 시작하는 JSON이다. 소켓마다 어느 에셋의 것인지, 이름, 부모 본, 변환, `forceAlwaysAnimated`를 담는다. 수는 그대로 되돌아온다. 규칙에 맞지 않는 값을 하나라도 보면 아무것도 바꾸지 않는다. 붙인 소켓을 고른다. Paste Sockets는 본을 고르지 않아도 된다(UE는 본 하나를 골라야 켜지지만 그 본을 쓰지 않는다).
6. **켜짐.** 고칠 에셋이 읽기 전용이면 그 명령이 꺼진다. 붙여넣기만은 클립보드의 글이 소켓 글로 시작하고 고칠 수 있는 에셋이 하나라도 있으면 켜진다. 메뉴를 그릴 때마다 글을 모두 풀지 않기 위해서다. 실행할 때 못 고치는 쪽의 소켓이 있으면 아무것도 바꾸지 않고 알린다. 두 에셋의 소켓을 함께 골랐으면 둘 다 고칠 수 있어야 한다. 스켈레톤이 없으면 Add Socket·Promote가 꺼진다. Add Socket은 소켓 거르기가 Mesh나 None이면 꺼진다(UE와 같다 — 만들어도 보이지 않는다).
7. **메뉴.** 문맥 메뉴의 묶음 차례는 UE와 같다: "Selected Item Actions"(Delete), "Selected Bone Actions"(Copy Bone Names, Add Socket, Paste Sockets, Paste Sockets To Selected Bone), "Selected Socket Actions"(Copy Selected Sockets, Rename Socket, Remove Mesh Socket이나 Create Mesh Socket이나 Promote Socket To Skeleton). 해당하는 것을 고르지 않은 묶음은 없다. 아무것도 고르지 않았으면 Paste Sockets만 있다. 윗줄의 "+" 단추는 Add Socket을 가진 메뉴를 연다(묶음 "Create").
   - "Selected Bone Actions"의 Copy Bone Names는 본을 하나라도 골랐을 때, 나머지 셋은 본이나 가상 본 하나만 골랐을 때 켜진다. Rename과 그 아래 명령은 소켓 하나만 골랐을 때 있다(UE와 같다).
   - 키는 트리와 viewport에 초점이 있을 때 듣는다. 칠하는 동안의 viewport와 이름을 고치는 동안의 트리에서는 듣지 않는다. 명령은 공용 편집 명령(Delete·Copy·Paste·Rename)과 스킨 메시 편집기 명령 셋의 새 명령이다.
   - 소켓을 더하거나 viewport에서 F2를 눌렀을 때 Skeleton Tree 탭이 닫혀 있거나 뒤에 있으면 열어서 앞에 놓고 이름 칸을 연다. 열지 못하면 "The Skeleton Tree tab could not be opened."를 알린다.
8. **행.** 소켓의 이름은 칸 안에서 고친다(16.5절 2·10과 같은 부품). 고치는 동안 두 에셋의 본이나 소켓이 바뀌면(실행 취소, 다른 창의 편집) 고치던 글을 버린다. 행이 다른 소켓의 것이 될 수 있어서다. 새로 만들거나 이름을 바꾼 소켓이 찾는 글에 걸러지면 찾는 글을 비운다. 소켓 거르기에 걸러진 것이면 그대로 둔다. 두 번 누르기의 이름 칸은 단추를 놓은 뒤에 열린다.
9. **재임포트.** 스킨 메시 재임포트는 부모가 메시의 본이 아닌 메시 소켓을 버린다. 스켈레톤의 가상 본에 붙은 소켓은 남긴다(`MeshTools`). 가상 본의 소켓을 메시에 복사할 수 있게 되므로 함께 고친다. LOD 파일 더하기는 메시 소켓의 부모 본이 파일에 없으면 막지만(10.14절), 메시의 본이 아닌 부모는 묻지 않는다.

### 시험

- 편집: 명령마다 두 에셋의 값, 고른 것, 실행 취소 하나와 되돌리기. 두 에셋에 같은 이름이 있을 때. 읽기 전용 스켈레톤이나 메시. 스켈레톤이 없는 메시. 쓰기 실패.
- 이름: 겹침과 번호, 빈칸, "None", 대소문자.
- 부모 바꾸기: 상대 변환 유지, Shift의 기준 자세, 가상 본, 배율이 있는 본, 메시에 없는 본.
- 클립보드: 글을 거친 같은 값, 깨진 글과 다른 판, 없는 본, 다른 메시에 붙이기.
- 트리: 이름 바꾸기 들어가기와 거르기 비우기, 끌기의 허용과 거절, 메뉴의 묶음과 켜짐, 키.
- 재임포트와 LOD 파일 더하기: 가상 본의 메시 소켓.

## 17.8 MX9c2 — 소켓의 Details와 gizmo

UE 근거는 `PE/SkeletalMeshSocketDetails.cpp`, `PE/SkeletonSelectionEditMode.cpp` 89–400·537–690행이다.

1. **탭.** 오른쪽 아래 묶음의 "Details"다(2장 MXD4). 고른 것이 없으면 "Select an object to view details."를 보인다. 에셋 세부(Asset Details)의 뒤쪽 탭으로 열려 있다. 본과 소켓을 함께 고르면 소켓만 보인다. 본만 고르면 본의 행이다(17.13절 3). 스킨 메시의 배치 판을 하나 올린다.
2. **칸.** 묶음 "Socket Parameters": Socket Name(글), Bone Name(찾을 수 있는 콤보 — 그 에셋에서 부모가 될 수 있는 본과 가상 본), Relative Location, Relative Rotation, Relative Scale, Force Always Animated다. 이름과 본은 소켓 하나를 골랐을 때만 고친다. 여럿이면 변환과 체크가 16.5절 6의 여럿 규칙을 따른다. 변환과 Force Always Animated는 기본값과 다르면 되돌리기 화살표가 있다. 고른 소켓 가운데 고칠 수 없는 에셋의 것이 있으면 칸이 꺼진다. 부모가 그 에셋에 없으면 콤보의 첫 항목에 그 이름을 보인다.
   - 글을 치다가 다른 소켓을 고르면 확정은 치던 칸이 보이던 소켓의 것이다. 고른 것은 새로 고른 대로 둔다. 이름을 바꾼 소켓이 새로 고른 것 가운데 있으면 고른 채로 남는다.
   - 값 칸에 들어갔다가 손대지 않고 나오면 값은 그대로다. 보이는 글은 자릿수를 줄인 수라 다시 읽지 않는다(`SpinBox`도 `NumericEntryBox`와 같은 규칙이다).
   - 끄는 동안 두 에셋은 그대로이고 화면과 칸만 바뀐다. 놓을 때 한 번 쓴다(17.5절 5와 같은 까닭). UE는 움직일 때마다 에셋을 고친다.
3. **미리 보기 값.** 끌기와 gizmo는 `SkeletonState`에 소켓의 임시 자리를 둔다. viewport와 Details가 그 자리를 보인다. 끄는 중에 두 에셋 가운데 하나라도 다시 읽으면(`OnAssetsRead`) 임시 자리를 버리고 끌기를 끝낸다. 잡고 아직 움직이지 않았을 때도 같다. 화면의 LOD나 소켓 거르기만 바뀌면 끌기는 이어진다. Force Always Animated처럼 모델에 없는 값만 바뀌어도 이 알림으로 칸을 맞춘다.
4. **gizmo.** 고른 것이 소켓이면 마지막에 고른 소켓 하나의 자리에 놓는다(UE도 하나다). 축은 소켓의 회전이고 좌표계는 늘 Local이다(16.7절 1과 같다). 모드는 옮기기·돌리기·크기 셋을 다 쓰고 처음은 돌리기다(UE Persona viewport와 같다). 메시에 없는 본의 소켓이면 없다. 소켓 보기를 꺼도 있다. 소켓 거르기에 걸러진 소켓이면 없다. gizmo가 없으면 모드 명령도 꺼진다.
   - 끄는 동안의 기준은 잡은 때의 부모 본 자리다. 메시 창에는 아직 재생하는 애니메이션이 없다. 재생이 생기면(MX9d 뒤) 끄는 동안 자세를 멈출지 다시 정한다.
   - 옮기기와 돌리기는 본의 공간으로 바꾸어 상대 변환에 적용한다. 본의 배율이 0인 축으로는 움직이지 않는다. 크기는 축마다 비를 곱하고 부호를 지킨다. UE는 끈 양을 더한다. 곱하면 소켓에 붙는 물체가 커지는 비율이 잡은 손잡이와 같다.
   - 실행 취소 글은 "Translate Socket"·"Rotate Socket"·"Scale Socket"이다. 움직이지 않고 놓으면 기록이 없다. Alt로 옮기기 부위를 잡으면 복제를 옮긴다. 끄는 동안 에셋에는 복제가 없고, 옮기는 자리와 원래 소켓을 함께 그린다. 놓을 때 복제를 더하고 고른다. 실행 취소 하나다(16.7절 4).
   - 고칠 수 없는 에셋이면 보이되 잡히지 않는다. 끄는 중의 키, 초점이나 마우스를 잃을 때는 16.7절 3과 같다.
   - 툴바의 Transform 묶음과 Q·W·E·R·Space는 16.7절 6의 길이다. 칠하는 동안에는 gizmo가 없고 명령이 꺼진다. gizmo가 받은 누름은 뗄 때까지 gizmo의 것이다.
   - 마지막에 고른 것이 본이면 같은 gizmo가 본의 자세를 바꾼다(17.13절 5).

### 시험

- Details: 없음·하나·여럿·섞인 값, 이름과 본을 고칠 때의 거절, 끌기와 확정, 밖에서 바뀐 값, 읽기 전용.
- gizmo: 세 모드의 값과 실행 취소 하나, 배율과 회전이 있는 본, Alt 복제, 끄는 중의 문서 바뀜, 칠하기 중.
- self-test 캡처: `SkeletalMeshSocketGizmo.ppm`.

## 17.9 MX9e — 가상 본과 Translation Retargeting

UE 근거는 `SK/EditableSkeleton.cpp` 249–275·603–620·831–848·927–960행, `SK/SSkeletonTree.cpp` 660–700·860–960·1176–1190행, `SK/SkeletonTreeVirtualBoneItem.cpp`, `SK/SkeletonTreeBoneItem.cpp` 120–275행, `PE/Shared/BoneSelectionWidget.cpp`, `USkeleton::RemoveVirtualBones`·`RenameVirtualBone`이다.

소켓 편집의 세 클래스가 가상 본과 retargeting 방식도 맡으므로 이름을 바꾼다: `SkeletonSocketEditing` → `SkeletonEditing`, `SkeletonSocketSheet` → `SkeletonSheet`, `SkeletonSocketCommands` → `SkeletonCommands`. 작업 사본은 두 에셋의 소켓과 함께 스켈레톤의 가상 본과 retargeting 방식을 담는다. 명령 하나가 실행 취소 하나인 규칙은 17.7절 1과 같다.

### MX9e1 — 가상 본

1. **더하기.** 고른 본과 가상 본마다, 타깃 본 하나를 향하는 가상 본을 스켈레톤에 더한다. 실행 취소 글은 "Add Virtual Bone to Skeleton"이고, 여럿을 더해도 하나다(UE는 하나마다 기록한다). 더한 것을 고르고 보이게 스크롤한다.
   - 이름은 `VB {소스}_{타깃}`이다. 본이나 가상 본이 쓰는 이름이면 `_0`부터 번호를 붙인다(UE는 겹친 이름을 그대로 만든다. Rocks의 스켈레톤 검증은 겹친 이름을 거절한다).
   - 소스와 타깃이 같은 가상 본이 이미 있으면 그것은 건너뛴다. 건너뛴 것이 있으면 "A virtual bone between these bones already exists."를 알린다(UE는 로그에만 남긴다). 더할 것이 없으면 기록하지 않는다.
   - 고른 것 가운데 스켈레톤에 없는 본이 하나라도 있거나 스켈레톤을 고칠 수 없으면 꺼진다.
2. **타깃 고르기.** "Add Virtual Bone"은 하위 메뉴다. 문맥 메뉴의 "Selected Bone Actions" 끝과 "+" 메뉴의 "Create" 끝에 있다. 도움말은 "Adds a virtual bone to the skeleton."이다. 하위 메뉴에는 제목 "Pick Target Bone...", 찾기 칸("Search..."), 본 트리가 있다(300×512). 스켈레톤의 본만 보이고 가상 본은 없다(UE와 같다). 모두 펼쳐 있고, 찾는 글이 있으면 맞는 본만 평평하게 보인다. 열면 초점이 찾기 칸에 간다.
   - 행을 누르거나, 목록에서 고른 채 Enter(숫자판 포함)를 누르면 그 본을 타깃으로 더하고 메뉴를 모두 닫는다. 초점은 메뉴를 열기 전의 자리로 돌아온다. 하위 메뉴의 층이 바깥 메뉴 층의 형제라, `MenuAnchor::Close`는 초점이 이 메뉴에서 연 하위 메뉴 안인지도 본다.
   - 하위 메뉴에 항목이 없으므로 `MenuPanel::FocusFirstItem`은 항목이 없으면 위젯 줄의 첫 초점 요소에 초점을 둔다.
   - 열려 있는 동안 스켈레톤이 바뀌면 목록을 맞춘다.
3. **이름 바꾸기.** 소켓과 같은 길이다(F2, 두 번 누르기, 메뉴). 가상 본 하나만 골랐을 때 켜진다. 메뉴는 "Selected Virtual Bone Actions" 묶음의 "Rename Virtual Bone"이다. 실행 취소 글은 "Rename Virtual Bone in Skeleton"이다.
   - 행은 접두사 `VB`를 글자로 보이고 그 뒤의 이름만 고치게 한다(UE와 같다). 찾는 글의 강조는 접두사를 넘어 이어진다.
   - 빈 이름은 "Virtual bones must have a name!", 다른 본이나 가상 본이 쓰는 이름은 "Name in use!"로 막는다(대소문자 무시). UE는 가상 본의 이름만 본다.
   - 그 이름을 소스나 타깃으로 쓰는 가상 본과, 그 가상 본에 붙은 스켈레톤의 소켓과 이 메시의 소켓이 새 이름을 따른다. UE는 소스만 고치고 소켓은 부모를 잃는다. 이 스켈레톤을 쓰는 다른 메시의 소켓은 고치지 않는다.
4. **지우기.** Delete 명령은 고른 소켓과 가상 본을 함께 지운다. 메뉴의 "Selected Item Actions" 묶음은 소켓이나 가상 본을 골랐을 때 있다. 실행 취소 글은 가상 본만이면 "Remove Virtual Bone from Skeleton", 소켓만이면 "Delete Sockets", 섞이면 "Delete Sockets and Virtual Bones"다.
   - 지운 가상 본을 소스로 쓰던 가상 본의 소스는 지운 것의 소스가 된다(UE와 같다). 타깃으로 쓰던 것의 타깃은 지운 것의 타깃이 된다. 붙어 있던 소켓은 지운 것의 타깃 본에 붙는다. 가상 본의 기준 자리가 타깃 본의 자리라 소켓의 자리는 그대로다.
   - 이어 준 결과로 소스와 타깃이 같은 가상 본이 둘이 되면 아무것도 바꾸지 않고 "Another virtual bone would connect the same bones."를 알린다.
5. **실패.** 가상 본의 명령이 실패하면 "The virtual bones could not be changed."를 알린다. 고르개를 연 뒤 스켈레톤이나 고른 것이 바뀌어 더할 수 없게 된 것도 알린다. 이 메시를 고칠 수 없는데 메시의 소켓도 고쳐야 하는 이름 바꾸기와 지우기도 실패다(두 에셋은 그대로다).

### MX9e2 — Translation Retargeting

1. **열.** 트리에 머리글 줄이 생긴다. "Name" 열은 숨길 수 없다. "Translation Retargeting" 열은 창을 열 때 숨어 있고(폭 비율 0.5와 0.25), 거르기 메뉴의 "Options" 첫 항목 "Show Retargeting Options"(도움말 "Show retargeting options for each bone.")와 머리글 줄의 오른쪽 버튼 메뉴로 켠다. 저장하지 않는다(UE와 같다).
2. **칸.** 스켈레톤에 있는 본의 행에만 단추가 있다. 단추는 지금 방식의 이름을 보이고, 도움말은 "Set bone translation retargeting mode"다. 누르면 제목 "Bone Translation Retargeting Mode" 아래에 다섯 방식이 있다. 지금 방식에 고른 표시가 있다. 고르면 그 본만 바꾼다. 행을 고른 것은 그대로다. 실행 취소 글은 "Set Bone Translation Retargeting Mode"다. 스켈레톤을 고칠 수 없으면 단추가 꺼진다. 본의 수와 방식의 수가 다른 에셋이면 단추가 없다.

   | 방식 | 도움말 |
   |---|---|
   | Animation | Use translation from animation. |
   | Skeleton | Use translation from Skeleton. |
   | Animation Scaled | Use translation from animation, scale length by Skeleton's proportions. |
   | Animation Relative | Use relative translation from animation similar to an additive animation. |
   | Orient and Scale | Orient And Scale Translation. |

3. **자손까지.** 열이 보이고 본을 골랐으면 문맥 메뉴에 "Bone Translation Retargeting" 묶음이 있다. "Recursively Set Translation Retargeting {Skeleton, Animation, AnimationScaled, AnimationRelative, OrientAndScale}" 다섯(이 차례)은 고른 본과 스켈레톤 계층의 모든 자손을 바꾼다. 실행 취소 글은 "Set Bone Translation Retargeting Mode Recursive"다. 가상 본은 대상이 아니다. 고른 본 가운데 스켈레톤에 없는 본이 있거나, 방식의 수가 본의 수와 다른 에셋이거나, 스켈레톤을 고칠 수 없으면 항목이 꺼진다.
4. 바뀌는 것이 없으면 기록하지 않는다. 실패하면 "The retargeting modes could not be changed."를 알린다.
5. 문맥 메뉴의 묶음 차례는 UE와 같다: Selected Item Actions, Selected Bone Actions, Blend Profile(MX9e3), Bone Translation Retargeting, Selected Virtual Bone Actions, Selected Socket Actions.

### MX9e3 — Blend Profile

UE 근거는 `SK/SSkeletonTree.cpp` 693–725·875–905·1733–1903·2080–2140·2422–2460행, `SK/SBlendProfilePicker.cpp` 456–560행, `SK/SkeletonTreeBoneItem.cpp` 150–211·400–455행, `SK/SkeletonTreeVirtualBoneItem.cpp` 118–235행, `UBlendProfile`이다. 데이터는 `Skeleton::blendProfiles`(AnimationComposition 7.3절)다.

1. **고른 프로필.** 트리가 프로필 하나의 이름을 간직한다. 창을 열 때는 없다. 저장하지 않고 실행 취소에도 넣지 않는다. 실행 취소로 그 이름의 프로필이 없어지면 고르지 않은 것으로 보이고, 다시 생기면 다시 고른 것이 된다(UE와 같다).
2. **열.** 셋째 열이고 폭 비율은 0.25, 창을 열 때 숨어 있다. 머리글 줄 메뉴의 이름은 "Blend Profile"이다. 프로필을 고르거나 만들면 열이 보인다. 고르기를 풀어도 열은 그대로다.
3. **머리글.** 고른 프로필의 이름이고, 없으면 "NoBlend"다. 고른 프로필이 있으면 그 자리에서 이름을 고친다. 열보다 긴 이름은 끝을 "…"로 줄인다. 마우스를 올리면 오른쪽 끝에 메뉴 단추가 나온다(UiToolkit 26.5절의 열 메뉴 단추).
4. **메뉴.** 머리글의 단추와 거르기 메뉴의 "Blend Profiles" 하위 메뉴(맨 위 묶음 "Blend Profiles", 도움말 "Edit Blend Profiles in this Skeleton")가 같은 내용을 연다.
   - "Blend Profiles - Time"과 "Blend Profiles - Weight" 묶음: 그 방식의 프로필들이다. 고른 것에 표시가 있다. 도움말은 "Select this blend profile for editing."이다. 프로필이 없는 묶음은 보이지 않는다.
   - "Edit" 묶음(고른 프로필이 있을 때): "Clear Selected"(도움말 "Clear the selected blend profile/mask."), "Rename {이름}"(도움말 "Rename the active blend profile for this skeleton"), "Delete {이름}"(도움말 "Delete the active blend profile for this skeleton").
   - "New" 묶음: "Add Time Blend Profile"(도움말 "Add a new time blend profile for this skeleton"), "Add Weight Blend Profile"(도움말 "Add a new weight blend profile for this skeleton"). "+" 메뉴의 "Blend" 묶음에도 있다.
   - 고치는 항목은 스켈레톤을 고칠 수 없으면 꺼진다.
5. **만들기.** 고르기를 풀고 열을 보인 뒤 머리글의 이름 칸을 비워 연다(힌트 "Profile Name"). Enter나 초점 이동으로 확정하면 만들고 고른다. Esc나 빈 채로 나가면 만들지 않는다. 있는 이름이면 만들지 않고 그것을 고른다(UE와 같다). 실행 취소 글은 "Create new blend profile."이다. UE의 칸은 "NoBlend"라는 글로 열리고, 그대로 나가면 그 이름의 프로필이 생긴다.
6. **이름과 지우기.** 빈 이름은 "Blend profiles must have a name!", 다른 프로필이 쓰는 이름은 "Name in use!"로 막는다(UE는 아무 말 없이 바꾸지 않는다). 저장할 수 없는 글도 막는다. 실행 취소 글은 "Rename Blend Profile"과 "Remove Blend Profile"이다. 지우면 고르기가 풀린다. 컴포지션은 프로필을 이름으로 가리키므로, 이름을 바꾸거나 지우면 그 이름을 쓰는 컴포지션의 블렌드는 쿠킹 때 진단이 난다(UE는 객체를 가리켜 이름을 따라간다). 다른 에셋은 고치지 않는다(MX9e1 3과 같다).
7. **칸.** 프로필을 골랐으면 스켈레톤에 있는 본과 가상 본의 행에 값 칸이 있다. 스켈레톤에 없는 본과 소켓에는 없다. 적지 않은 본의 값은 1이다. 최소는 0, 한 단계는 0.01이고, 끄는 범위는 Weight가 1에서 10, Time이 0에서 1이다. 그 본만 바꾸고 자손은 그대로다. 1로 바꾸면 적은 것을 뺀다(UE와 같다).
   - 끄는 동안에는 칸만 바뀌고 놓을 때 에셋에 한 번 쓴다. 실행 취소 글은 "Modify Blend Profile Value"이고, 글로 치거나 화살표 키로 바꾸면 "Set Blend Profile Value"다. 그만둔 끌기와 값이 그대로인 확정은 기록하지 않는다. UE는 끄는 동안 에셋에 쓰지만, 메시 창에는 그 값으로 보이는 것이 칸뿐이다.
   - 친 값은 끄는 범위를 넘을 수 있다. 화살표 키는 끄기와 같이 끄는 범위 안에서 움직이므로, 범위 밖의 값에서 누르면 범위의 끝이 된다(UE `SSpinBox`와 같다).
   - 블렌드 프로필만 바뀌면(값 쓰기와 그 실행 취소) 트리는 행을 다시 만들지 않고 머리글과 값 칸만 맞춘다. 그래서 화살표 키를 이어서 누를 수 있고, 값을 치다가 다른 칸을 눌러도 그 누름이 산다. 이때 치던 값은 남는다.
   - 치거나 끌던 값은 고른 프로필이 없어지거나 행을 다시 만들 때, 창을 닫을 때 버린다. 다른 프로필을 고르면 앞의 프로필에 쓴다. 거절된 값은 한 번만 알린다. 값을 치는 동안의 키는 트리의 명령이 아니다.
8. **자손까지.** 프로필을 골랐고 고른 것 가운데 본(가상 본이 아닌)이 하나면 문맥 메뉴에 "Blend Profile" 묶음의 "Recursively Set Blend Scales To {값}"(도움말 "Sets all child bones to use the same blend profile scale as the selected bone")이 있다. 스켈레톤 계층의 모든 자손과 그 본들에서 나온 가상 본에 고른 본의 값을 쓴다. 실행 취소 글은 "Recursively Set Blend Profile Scales"다. 본이 스켈레톤에 없거나 스켈레톤을 고칠 수 없으면 꺼진다.
9. 바뀌는 것이 없으면 기록하지 않는다. 실패하면 "The blend profiles could not be changed."를 알린다.

### 시험

- 가상 본의 배열 규칙(순수): 더하기의 이름과 번호, 있는 쌍, 이름 바꾸기와 지우기가 소스·타깃에 미치는 것, 이어진 것을 함께 지우기, 겹치는 쌍의 거절. 끝난 배열은 `ValidateSkeleton`을 지난다.
- 편집: 여럿 더하기와 실행 취소 하나, 소켓이 따르는 이름 바꾸기와 지우기, 소켓과 함께 지우기, 읽기 전용 스켈레톤과 메시.
- 고르개: 찾기, 누르기와 Enter, 메뉴 닫힘, 스켈레톤에 없는 본과 가상 본이 없음.
- 트리: 접두사와 이름 칸, 메뉴의 묶음과 켜짐, F2와 두 번 누르기, 열 켜기와 칸의 있음, 방식 바꾸기와 자손까지.
- 블렌드 프로필의 규칙(순수): 만들기·이름 바꾸기·지우기, 1이면 적은 것을 빼기, 자손과 가상 본, 없는 본과 없는 프로필의 거절. 끝난 배열은 `ValidateSkeleton`을 지난다.
- 블렌드 프로필의 트리: 고르기와 풀기, 머리글에서 만들기·이름 바꾸기와 취소, 칸의 있음과 범위, 놓을 때 기록 하나, 이어서 누르는 화살표 키와 치다가 다른 칸 누르기, 버리는 값과 남는 값, 실행 취소로 없어진 프로필, 읽기 전용.
- self-test 캡처: `SkeletalMeshRetargeting.ppm`(열과 가상 본), `SkeletalMeshVirtualBonePicker.ppm`, `SkeletalMeshBlendProfile.ppm`(값 칸과 열린 메뉴), `SkeletalMeshBlendProfileName.ppm`(이름을 고치는 머리글).

## 17.10 MX9f — Morph Target Previewer

UE 근거는 `PE/SMorphTargetViewer.cpp`, `InterchangeMeshUtilities.cpp`의 `ImportMorphTarget`, `USkeletalMeshComponent::SetMorphTarget`이다.

### MX9f1 — 목록과 가중치

1. **탭.** 오른쪽 위 묶음에서 Skeleton Tree 뒤의 "Morph Target Previewer"다. 위에서부터 메시 이름, 찾기 칸, 목록이다. 스킨 메시의 배치 판을 하나 올린다.
2. **목록의 항목.** 문서의 원본에서 읽는다. LOD마다 쿠킹이 읽는 원본(생성 LOD는 baked)의 `Morph-<이름>`과 `MorphNormal-<이름>` 속성을 이름으로 묶는다. 차례는 LOD 0의 차례이고, LOD 0에 없는 것은 그 뒤에 LOD 차례로 온다. 이름은 대소문자를 가리지 않고 하나다. 문서가 바뀌면 다시 읽는다. bulk는 읽지 않는다.
3. **열.** "Morph Target Name", "Weight", "Auto", "Vert Count"다.
   - 이름 뒤에 LOD 0의 상태가 붙는다: 원본이 있으면 "{Name} (Imported with LOD geometry)", 없으면 "{Name} (Empty or invalid Morph Data)"다. 도움말은 LOD마다 한 줄이다. 찾는 글을 강조한다. 찾기는 이름만 본다.
   - Vert Count는 화면의 메시(저장된 메시)의 LOD 0에서 그 morph가 옮기는 렌더 정점 수다. 화면의 메시에 없으면 비운다.
4. **가중치.** 끄는 범위는 −1에서 1이고, 치는 값은 `render.morph_target.max_blend_weight`(기본 5)의 부호 양쪽까지다. 끄는 동안에는 그 행만 바뀌고, 놓거나 확정하면 고른 행 모두에 같은 값을 쓴다. 고르지 않은 행을 고치면 그 행만이다. 글을 치는 중의 휠도 그 행만 바꾸고 초점이 나가면 모두에 쓴다. Esc로 그만둔 끌기와 되돌린 휠은 앞의 값이나 Auto로 돌아가고, 고른 다른 행은 그대로다. 값을 바꾸지 않고 초점만 나간 칸은 아무것도 쓰지 않는다(UE는 보이던 값을 쓴다).
   - Auto는 값을 덮어쓰지 않는 상태이고 처음은 켜져 있다. 가중치를 고치면 꺼진다. 끄면 지금 보이는 값으로 덮어쓰고(0이어도 남는다), 켜면 덮어쓰기를 뺀다. 고른 행의 체크를 누르면 고른 행이 모두 따른다(UE는 누른 행만 바꾼다). Auto인 행은 0을 보인다. 메시 창에는 재생하는 애니메이션이 없다. 재생이 생기면 커브의 값을 보인다.
   - 화면의 메시에 없는 morph(저장하지 않은 임포트나 이름 바꾸기)는 칸이 꺼지고, 도움말이 "Save the mesh to preview this morph target."이다.
   - 가중치는 창의 값이다. 에셋에 쓰지 않고 실행 취소에도 넣지 않는다. UE는 미리보기 컴포넌트를 고치는 기록을 남긴다. 탭을 닫으면 모두 지운다(UE와 같다). 문서에서 없어진 morph의 가중치도 지운다. 실행 취소로 돌아오면 Auto다.
5. **미리보기.** 창은 프레임마다 덮어쓴 값을 미리보기 컴포넌트에 맞춘다. 화면의 메시가 바뀌면(로드, 저장 뒤 다시 읽기) 다시 쓴다. 컴포넌트의 이름은 메시를 읽은 pool의 것이므로 글로 바꿔 찾는다. World가 멈춰 있어도 그려진다.
6. **런타임.** `SkeletalMeshComponent`는 자세가 그대로인 메시의 가중치만 바뀌면 새 pose를 렌더러에 보내지 않았다. 렌더 장면이 skinning 프레임이 새것일 때만 보내기 때문이다. 가중치가 달라지면 skinning을 다시 쓰게 한다(엔진 런타임 38.9절).
7. **고르기와 메뉴.** 여럿 고르기다. 고른 것은 이름으로 남아, 목록을 다시 읽어도 그대로다. 문맥 메뉴의 묶음 "Selected Item Actions"에 "Copy Names"(도움말 "Copy the names of selected morph targets to clipboard")가 있다. 이름마다 `\r\n`을 붙인다. 고른 것이 없으면 메뉴가 열리지 않는다.
8. 고른 morph가 옮기는 정점을 viewport에 표시하는 것(UE Morph Target Verts)은 MX8h의 렌더러 보기와 함께 한다.

### MX9f2 — 이름 바꾸기와 지우기

1. "Rename"(도움말 "Rename the selected morph targets")은 고른 것마다 차례로 "Rename Morph target" 대화상자를 연다. "Current Name:"과 "New Name:" 칸, Rename·Cancel 단추다. 빈 이름은 "Morph targets must have a name!", 다른 morph가 쓰는 이름은 "Name in use!"로 막는다. 앞뒤 빈칸은 뗀다. Name 필드로 저장할 수 없는 글(NFC가 아님, `MorphNormal-`을 붙이면 상한을 넘음)은 "The name is too long or has characters that cannot be saved."로 막는다. 받으면 메시를 저장하지 못한다. UE는 겹친 이름을 막지 않는다. 대소문자만 바꾸는 것은 된다. Cancel이나 창 닫기는 다음 것으로 넘어간다. 바꾼 morph가 고른 것이었으면 새 이름의 행을 고른다. 찾는 글에 걸리지 않으면 고르지 않는다.
2. 이름을 바꾸면 모든 LOD의 원본과 baked의 속성 이름을 바꾸고 속성 차례(요소, 이름)를 다시 맞춘다. bulk는 그대로다. 스켈레톤 커브와 애니메이션은 고치지 않는다(UE와 같다). 실행 취소 글은 "Rename Morph Target"이고 하나마다 기록 하나다.
3. "Delete"(도움말 "Deletes the selected morph targets.")는 속성을 모든 LOD에서 뺀다. 실행 취소 글은 "Delete Morph Targets"이고 하나다.
4. 덮어쓴 가중치는 새 이름을 따른다. 화면의 메시는 저장할 때까지 옛것이므로 칸은 꺼진다(MX9f1 4항).
5. F2와 Delete는 셸 Generic 셋의 명령이고 메뉴가 그 키를 보인다. UE는 메뉴만 있다. 가중치를 치거나 끄는 동안의 키는 칸의 것이다. 고른 것이 없거나 메시를 고칠 수 없으면 메뉴 항목과 키가 꺼진다. 고치지 못하면 알림 "The morph targets could not be changed."과 Warning이다.

### MX9f3 — 임포트

MX9f3a는 데이터(기록, 원본 쓰기, 재임포트가 morph를 남기는 일)이고 MX9f3b는 편집기의 흐름과 화면이다.

1. **기록.** 원본 LOD마다 `morphFiles`(morph의 이름과 파일의 자리)를 둔다(UE `ImportedMorphTargetSourceFilename`). 파일로 넣은 morph에만 있다. 이름 바꾸기와 지우기는 모든 LOD의 기록을 함께 고친다. 쿠킹 키에는 넣지 않는다.
2. **원본.** 쿠킹이 그 LOD에서 읽는 원본(생성 LOD는 baked)에 쓴다. 원본이 없는 LOD에는 넣을 수 없다. 파일은 LOD 임포트와 같은 길로, 형상만 읽는다(13장). 정점 수와 면의 꼭짓점 차례가 그 원본과 같아야 한다. UE는 정점 수만 본다. 차이가 있는 정점의 위치 차를 `Morph-<이름>`으로 쓴다. 그 LOD가 노멀을 다시 계산하지 않고 파일에 노멀이 있으면 코너 노멀의 차도 `MorphNormal-<이름>`으로 쓴다. UE는 위치만 쓴다. 파일의 일부나 전부에 노멀이 없어 리더가 평면 노멀을 만들었으면(`generatedNormals`), 파일에서 평면 노멀인 삼각형이 원본에서도 모두 평면 노멀일 때만 노멀의 차를 쓴다. 하나라도 아니면 쓰지 않고 쿠킹이 노멀을 다시 계산한다. 그래야 부드러운 메시가 morph를 켤 때 각지지 않고, 각진 메시의 움직인 부분만 부드러워지지도 않는다. 넓이가 없는 삼각형은 판정에서 뺀다.
3. **이름.** 새 morph는 파일 이름(확장자와 앞뒤 빈칸 없이, NFC로 맞춘 것)이다. UE는 임포트한 메시 에셋의 이름을 쓰고, 그 처음 값이 파일 이름이다. 이름이 될 수 없으면 실패한다. 같은 이름의 morph가 있으면 바꾸고 있던 표기를 지킨다(바꾸는 것은 UE와 같다). 재임포트는 고른 morph의 이름이다.
4. **재임포트가 남기는 것.** 기본 메시의 재임포트, LOD 임포트, Reimport Geometry는 기록이 있는 morph를 새 원본으로 옮긴다. 옛 원본과 새 원본의 토폴로지가 같을 때만이다. 위치와 노멀의 차를 그대로 옮기므로, 기본 형상이 바뀌면 morph도 따라간다. 새 파일에 같은 이름의 morph가 있어도 파일로 넣은 것이 이긴다. 옮기지 못한 morph는 기록과 함께 빠지고 Warning을 남긴다(기본 메시는 진단 `ImportedMorphDropped`). 옛 morph는 넣을 때 쓴 원본에서 읽는다(생성 LOD는 baked). 옛 원본을 읽지 못해도 빠진 것으로 본다. 새 파일의 LOD 수가 줄어 없어지는 LOD의 morph도 같은 진단으로 알린다. 설정까지 바꾸는 재임포트(`replaceSettingsOnReimport`)는 남기지 않는다.
5. **단추.** 찾기 칸 위의 "Import Morph Target"(도움말 "Import a new morph target from a file.")은 "Choose a file to import a morph target for LOD{0}"으로 파일을 묻고 LOD 0에 넣는다. 넣은 morph의 행을 고른다. 찾는 글에 걸리지 않는 이름이면 고르지 않는다. LOD 0에 원본이 없으면 단추가 꺼진다.
6. **메뉴.** 고른 것이 모두 LOD 0에 파일로 넣은 morph이면, 메뉴의 맨 앞에 원본이 있는 LOD마다 "LOD {n}" 하위 메뉴가 있고 구분선이 온다.
   - "Import": 하나를 골랐고 그 LOD에 아직 넣지 않았을 때다. 파일을 묻는다.
   - "Reimport": 고른 것을 모두 그 LOD에 넣었을 때다. 기록된 파일을 하나씩 다시 읽는다. 파일이 없으면 묻는다.
   - "Reimport With New File": 하나를 골랐고 그 LOD에 넣었을 때다. 파일을 묻고 기록을 바꾼다.
   - 도움말은 UE 글이다. 임포트할 수 없는 창(읽기 전용, 세션이나 읽을 형식이 없음, 다른 임포트가 도는 중)에서는 항목과 단추가 꺼진다.
7. **행.** 이름 뒤의 상태가 LOD 0에 파일로 넣은 것이면 "{Name} (Imported by File)"이다. 도움말은 "This morph target was imported from source filename: {File}"과 LOD마다의 "LOD {n} was imported from source filename: {File}"이다. 파일은 기록된 자리다.
8. **끝맺음.** morph마다 실행 취소 하나다("Import Morph Target"). 성공은 알림 "Morph target imported successfully!"를 끝에 한 번, 실패는 까닭을 모아 창 하나로 알린다. 까닭의 글은 "Failed to import the morph target '{Name}' for LOD{n}: {까닭}."이고, 토폴로지가 다르면 까닭이 "the file must have the same topology as LOD {n}"이다. 여럿을 하나씩 할 때 물음을 취소하거나 실패한 것은 건너뛰고 다음 것을 한다. 어느 정점도 옮기지 않는 파일이면 넣고 Warning을 남긴다. 화면에는 저장한 뒤에 나온다(MX9f1 4항).

### 시험

- 원본 읽기(순수): 두 접두사를 묶기, LOD를 합친 차례, 생성 LOD의 baked, 대소문자만 다른 이름.
- 가중치: 넣기·Auto·상한, 고른 행 모두, 문서에서 없어질 때, 탭을 닫을 때.
- 컴포넌트: 자세가 그대로일 때 가중치만 바꾸면 pose가 나가고, 멈추면 더 나가지 않음. 멈춘 World.
- 목록: 찾기와 강조, 다시 읽어도 남는 고르기, 화면에 없는 morph의 꺼진 칸, 메뉴와 복사.
- 이름 바꾸기와 지우기: 모든 LOD, 속성 차례, 겹친 이름, 실행 취소. 임포트: 토폴로지 거절, 이름, 기록, 재임포트 셋이 남기는 것과 빠지는 것, 메뉴의 조건, 없는 파일을 묻기.
- self-test 캡처: `SkeletalMeshMorphTargets.ppm`(가중치를 쓴 행과 화면에 없어 꺼진 행).

## 17.11 MX9g — Anim Curves

UE 근거는 `PE/SAnimCurveMetadataEditor.cpp`, `AnimCurveMetadata.h`, `EditorAnimCurveBoneLinks.h`, `BoneContainer.cpp` `CacheRequiredAnimCurves`다.

### MX9g1 — 데이터와 런타임

1. **어느 에셋인가.** UE의 커브 정보(`UAnimCurveMetaData`)는 스켈레톤과 스킨 메시에 저마다 있다. 스킨 메시 편집기의 탭은 메시의 것을, 스켈레톤 편집기의 탭은 스켈레톤의 것을 고친다(`SkeletalMeshEditorMode.cpp` 48행이 편집하는 메시를 넘긴다). Rocks에는 스켈레톤의 것(`Skeleton::curves`)만 있었다. `SkeletalMesh::curves`(`Array<SkeletonCurveInfo>`)를 더한다. 쿠킹 뒤에도 남는다.
2. **런타임.** morph 커브 이름은 스켈레톤의 morph 표시와 메시의 morph 표시를 합친 것이다(엔진 런타임 38.5절). 메시의 연결 본과 Max LOD는 UE처럼 저장만 하고 런타임이 쓰지 않는다.
3. **검사.** 로드 때 막지 않는다. 메시 소켓과 같다. 이름이 겹치면 앞의 것이 이기고, 뒤의 것은 다음에 고칠 때 빠진다. 스켈레톤에 없는 연결 본은 그대로 남기고 화면에 이름을 보인다.
4. **재임포트.** 메시의 커브 정보는 그대로 남는다.

### MX9g2 — 탭과 Details

1. **탭.** 오른쪽 위 묶음에서 Morph Target Previewer 뒤의 "Anim Curves"다. 위에서부터 단추 줄("Add Curve", 도움말 "Add a new curve metadata entry"), 거르기 단추와 찾기 칸, 목록이다. 스킨 메시의 배치 판을 6으로 올린다. 처음에는 Skeleton Tree가 앞에 있다. "Find/Replace Curves..."와 메뉴의 "Find Curve Uses"(F3)는 MX9h3이 더한다.
2. **목록.** 이름 차례(대소문자 무시)다. 여럿을 고를 수 있고, 고른 것은 이름으로 남는다. 열은 다음과 같다.
   - "Curve Name": 이름을 칸 안에서 고친다. 찾는 글을 강조한다.
   - "Type": 켜고 끄는 아이콘 둘("MorphTarget", "Material")이다. 켜진 것은 줄의 글자색(고른 줄에서는 흰색)이고 꺼진 것은 흐리다. 열의 도움말은 "The type of the curve (e.g. morph target, material)."이다. 누른 행만 바꾼다(UE와 같다).
   - "Bones": 연결 본의 수다("The number of bones linked to this curve.").
   - "Max LOD": 숫자다("The max LOD this curve is used with.").
3. **거르기.** 거르기 단추의 메뉴 묶음 "Curve Filters"에 "Morph Target"("Show morph target curves")과 "Material"("Show material curves")이 있다. 켠 것이 있으면 그 표시가 하나라도 있는 커브만 보인다. 찾는 글과 함께 건다. UE는 표시로 거르면 찾는 글을 무시한다(결함으로 보고 따르지 않는다). 켠 거르기가 있으면 단추에 표시가 난다. 숨은 커브는 고른 채로 남지만 메뉴와 키는 보이는 것만 다룬다. 이름 바꾸기도 고른 것 가운데 보이는 것이 하나면 된다. Ctrl로 고를 때도 숨은 것은 남고, 그냥 누르거나 Shift로 고르면 버린다(소켓 트리와 같다). 더하거나 붙이거나 이름을 바꾼 커브가 가려지면 거르기와 찾는 글을 비운다.
4. **더하기.** 단추와 메뉴 "Add Curve"("Add a curve to the Skeleton"은 스켈레톤 편집기의 글이라 "Add a new curve metadata entry"로 쓴다)는 "New Name" 칸을 연다. 단추면 단추 아래, 문맥 메뉴면 메뉴가 열렸던 자리다. Enter로 더하고 새 행을 고른다. 빈 글이면 아무 일도 없이 닫는다. 쓸 수 없는 이름이면 칸에 까닭을 보이고 열어 둔다. UE는 말없이 닫는다. 실행 취소 글은 "Add Curve Metadata"다. 표시는 "Set Curve Material Flag"와 "Set Curve Morph Target Flag", 지우기는 "Remove Curve Metadata"다.
5. **이름.** 앞뒤 빈칸을 떼고, 다른 커브가 쓰거나 이름이 될 수 없으면 "The name \"{InvalidName}\" is invalid or already used."로 막는다. 대소문자만 바꾸는 것은 된다. 저장할 수 없는 글은 morph 이름과 같은 글로 막는다. 실행 취소 글은 "Rename Curve Metadata"다. 이름을 바꿔도 morph target과 애니메이션은 고치지 않는다(UE와 같다).
6. **메뉴와 키.** 묶음 "Curve Actions"에 "Rename Curve"(F2, 하나일 때), "Delete Curve"(Delete), Copy, Paste, "Add Curve"다. 고른 것이 없어도 메뉴가 열린다. 붙여넣기는 있는 이름이면 연결 본·Max LOD·표시를 덮고, 없으면 더한다. 실행 취소 글은 "Paste Curves" 하나다. 붙인 것을 고른다. 지울 것이 없거나 붙일 값이 이미 같으면 실행 취소 기록을 남기지 않는다. 클립보드의 글은 판 번호가 있는 JSON이다(17.7절 5와 같은 꼴). 앞뒤에 빈칸이 있는 이름도 그대로 받는다: 가져온 에셋의 본이나 커브에 그런 이름이 있을 수 있다. 저장할 수 없는 이름은 거절한다.
7. **Details.** Details 탭은 마지막에 고른 것을 보인다: 소켓이면 소켓 행, 커브면 커브 행이다. 이미 고른 행을 다시 눌러도 그쪽으로 바뀐다. 고른 것을 비우는 것으로는 바뀌지 않는다. 고른 커브가 없으면 "Select an object to view details."다. 커브의 범주는 "Curve"이고 행은 "Curve Name"(읽기 전용), "Connected Bones"(배열), "Max LOD"(0–255)다. 배열의 원소는 스켈레톤의 본을 고르는 칸이고(제목 "Select...", 도움말 "Bone: {Bone}"과 "Click to choose a different bone"), 더하기·비우기·끼우기·지우기·복제는 격자의 배열 단추다. 더한 원소는 빈 본(None)이다. Max LOD의 도움말은 UE의 설명을 쓴다. 여럿을 고르면 같은 값은 그 값, 다르면 "Multiple Values"이고, Max LOD는 고른 것 모두에 쓴다. 연결 본의 수가 다르면 배열을 고칠 수 없다. 값을 치다가 다른 커브를 고르면 앞의 커브에 쓴다. 실행 취소 글은 "Set Curve Bone Links"다.
8. **고칠 수 없는 창.** 메시가 읽기 전용이면 더하기·이름·표시·붙여넣기·Details의 칸이 꺼진다. 복사는 된다. 고치지 못하면 알림 "The curves could not be changed."와 Warning이다.
9. **구조.** `Private/Curves/`에 둔다. 상태(`CurveInfoState`)와 편집(`CurveInfoEdits`)은 커브를 가진 객체 하나만 알고, 메시인지 스켈레톤인지는 읽고 쓰는 함수 한 곳이 가른다. 스켈레톤 편집기가 같은 탭을 쓴다(MXD12). 상태는 객체가 든 패키지의 문서를 받아야 하고, 다른 패키지의 문서면 시작을 거절한다: 문서는 자기 패키지의 편집만 알린다. 창은 `MeshCurveTools`를 갖고, 이것이 상태·편집·탭(`CurveInfoTab` → `CurveInfoPanel` → `CurveInfoList`·`CurveInfoRow`)을 만든다. Details는 `CurveDetailsPanel`과 그 행 `CurveInfoRows`다. 클립보드의 글은 `CurveInfoClip`이 읽고 쓴다.

### MX9g3 — 교환

RocksExport가 메시의 `UAnimCurveMetaData`를 스켈레톤의 `curves`와 같은 꼴로 내보내고, 임포트 명세 `SkeletalMeshImportSpec::curves`가 받는다. 설정을 보존하는 재임포트에서는 스켈레톤과 같은 규칙으로 합친다: 같은 이름은 표시만 더하고 연결 본과 Max LOD는 둔다(메시·애니메이션 에셋 6.7.3절 5). 교환 경로는 Unreal이 정본이라 명세 값으로 바꾼다. 형식은 UnrealExchange 6.3절 3번과 6.4절 2번이 정한다.

UE 5.8.4에서 RocksExport를 빌드하고 자기 시험(`-run=RocksExport -SelfTest`)을 돌려 메시 커브 정보까지 통과함을 확인했다(2026-12-25). `-nullrhi`로 돌렸으므로 그리기가 필요한 `MaterialBaking`과 Substrate를 켜야 하는 `SubstrateExtraction`은 이 확인에 들지 않는다.

### 시험

- 데이터와 런타임: 저장하고 다시 읽기, 쿠킹 뒤에 남음, 두 에셋의 morph 표시를 합침, 재임포트에 남음.
- 상태와 편집: 차례, 없어진 커브를 고른 것에서 뺌, 더하기·이름·지우기·표시·붙여넣기마다 실행 취소 하나, 겹친 이름과 쓸 수 없는 이름, 읽기 전용.
- 클립보드: 되돌아옴, 틀린 글과 다른 판.
- 목록: 찾기와 거르기를 함께, 표시 아이콘, 이름 칸의 확정과 까닭, 메뉴와 키, 더하기 칸(확정·까닭·빈 글), 읽기 전용.
- Details: 소켓과 커브를 번갈아 고르기(이미 고른 것 다시 누르기까지), 본 고르기, 늦은 확정, 배열의 다섯 동작, 여럿의 다른 값.
- 교환: 메시의 `data.curves` 읽기와 형식 거부, 옮긴 것과 옮기지 못한 `AssetUserData`의 경고, 임포트·합치기·교체, 겹친 이름과 빈 이름, Unreal 쪽 자기 시험.
- self-test 캡처: `SkeletalMeshAnimCurves.ppm`(표시와 고른 커브의 Details).

## 17.12 MX9h — Find/Replace

UE Persona의 "Find/Replace" 탭이다(`Persona/Private/SAnimAssetFindReplace.cpp`, `AnimAssetFindReplace*.cpp`). 여러 에셋에서 커브·이벤트·동기 마커의 이름을 찾아 한 번에 바꾸거나 지운다. 소켓은 찾지 않는다(UE도 없다). 단계는 셋이다.

| 단계 | 내용 | 선행 |
|---|---|---|
| MX9h1 | 이름 태그와 이름을 모으고 바꾸고 지우는 함수 | MX9g1, MX9f2 |
| MX9h2 | 탭과 찾기 | MX9h1 |
| MX9h3 | 여러 에셋의 바꾸기와 지우기, Anim Curves 탭의 진입점 | MX9h2, MX9g2 |

### MX9h1 — 태그와 데이터 함수

1. **종류와 에셋.** 찾는 종류는 셋이고 에셋은 다음과 같다.

   | 종류 | 스켈레톤 | 스킨 메시 | 클립 | 컴포지션 |
   |---|---|---|---|---|
   | Curves | 커브 정보 | 커브 정보. 켜면 morph target, 머티리얼 파라미터 | 원본 커브 | 커브, `timeStretchCurve` |
   | Notifies | — | — | 이벤트 이름 | 이벤트 이름 |
   | Sync Markers | — | — | 동기 마커 | — |

   UE의 스켈레톤은 알림과 마커의 이름 목록도 갖지만 Rocks의 `Skeleton`에는 그 목록이 없다. 뼈대마다 쓰는 이름은 태그에서 모은다. PoseAsset은 생기면 더한다. 클립의 transform 커브는 본의 이름이라 다루지 않는다(UE는 Float 커브만 다룬다).
2. **태그.** 저장할 때 이름마다 태그 하나를 쓴다. 키는 `Animation.Curve`, `Animation.Notify`, `Animation.SyncMarker`, `Mesh.MorphTarget`이다. 이름이 하나도 없으면 태그도 없다. 클립에는 이름이 아닌 태그 `Animation.Additive`도 있다(애니메이션 블렌드 10.6.2절). 이름을 모을 때는 위 네 키만 본다. morph는 쿠킹이 읽지 않는 원본의 것도 넣는다: 이름을 바꿀 때 함께 바뀐다. 스켈레톤으로 거르는 것은 색인의 의존을 쓴다.
3. **머티리얼 파라미터.** UE는 스킨 메시의 태그에 머티리얼의 스칼라 파라미터 이름을 넣는다. 머티리얼을 고치고 메시를 다시 저장하지 않으면 낡는다. Rocks는 머티리얼이 자기 그래프의 스칼라 파라미터 이름을 `Material.ScalarParameter`로 쓰고, 찾을 때 색인의 의존을 따라 메시 → 머티리얼(인스턴스면 부모의 끝)로 잇는다. 스칼라 파라미터는 ScalarParameter와 CurveAtlasRowParameter 노드다. 머티리얼 함수 안의 파라미터는 다루지 않는다: 함수는 여러 머티리얼이 함께 쓴다(UE는 찾기만 하고 바꾸지 못한다). 대소문자만 다른 파라미터는 번역이 하나로 보므로 처음 나온 글 하나로 모으고, 바꾸고 지울 때도 함께 고친다.
4. **이름 바꾸기 계획.** 에셋 하나의 이름들과 찾는 글·바꿀 글·조건을 받아 (앞 이름, 새 이름)의 목록과 거절한 것의 목록을 만드는 순수 함수다. 에셋마다 다음 규칙을 쓴다.
   - 전체 일치면 이름을 바꿀 글로 바꾼다. 부분 일치면 이름 안의 찾는 글을 모두 바꾼다. 대소문자를 가리지 않으면 ASCII 대소문자를 무시한다(`Name`과 같다).
   - 새 이름은 앞 이름들에서 한 번에 정한다. UE는 하나씩 차례로 바꾸므로 "Smile"과 "SmileX"에서 "Smile"을 "SmileX"로 바꾸면 결과가 차례에 달려 있다.
   - 이름이 될 수 없거나 저장할 수 없으면 거절한다. 에셋마다의 조건(morph 이름의 길이)은 부르는 쪽이 더한다.
   - 이벤트와 마커는 대소문자만 다른 이름을 따로 가질 수 있어 글 그대로 찾는다. morph는 LOD마다 대소문자가 달라도 하나이고, 처음 나온 글로 계획한다.
   - 같은 에셋의 다른 이름과 겹치면 거절한다. 그 다른 이름도 함께 바뀌어 자리가 비면 거절하지 않는다. 커브 정보만은 겹치면 합친다: 있던 것의 연결 본과 Max LOD를 두고 표시만 더한다(메시·애니메이션 에셋 6.7.3절 5와 같은 규칙). UE는 새 이름이 이미 있으면 그 이름을 바꾸지 않고 둔다(`UAnimCurveMetaData::RenameCurveMetaData`). 그러면 커브는 새 이름인데 정보는 앞 이름에 남는다. 합치는 것은 에셋마다 정하므로, 새 이름이 있어 클립의 커브는 거절되고 스켈레톤과 메시의 정보는 합쳐질 수 있다. 이때 클립에 남은 앞 이름에는 정보가 없다. 거절은 알림과 로그로 보이고, 실행 취소 하나로 모두 돌아온다. 이벤트와 동기 마커는 같은 이름이 여럿일 수 있어 겹침을 보지 않는다.
5. **고치는 함수.** 클립과 컴포지션은 `AnimationTools`의 `AnimationNameEditing`이, morph target은 `MeshTools`의 `MorphTargetEditing`이 맡는다. 커브 정보도 `AnimationNameEditing`이 고치고, 합치기는 임포트와 같은 `MergeCurveInfo`를 쓴다. 파라미터의 이름은 `Material`의 `MaterialScalarParameterNames`가 모은다. 파라미터를 바꾸고 지우는 것은 열린 머티리얼 편집기와 실행 취소를 함께 써야 하므로 MX9h3가 그래프 명령으로 한다: 바꾸기는 노드의 `parameterName`을 고치고, 지우기는 노드를 지우며 연결도 끊는다. 이름이 그대로인 값(키, 이벤트의 시각, 본)은 바꾸지 않는다. 컴포지션은 애니메이션 쪽의 데이터를 병합한 뒤 더한다. 컴포지션의 `timeStretchCurve`는 가리키는 커브를 따라 바뀌고, 그 커브를 지우면 빈다. UE는 두고 가므로 시간 늘이기가 조용히 꺼진다.

### MX9h2 — 탭과 찾기

1. **자리.** 뷰포트 아래 묶음의 "Find/Replace"다. UE의 탭 도움말("This tab lets you search and replace curve and notify names across multiple assets")은 독의 탭이 아직 도움말을 받지 않아 붙이지 않는다. 처음에는 닫혀 있고 Window 메뉴로 연다. 열면 찾는 칸에 초점을 둔다. 스킨 메시의 배치 판을 7로 올린다.
2. **도구 줄.** 왼쪽부터 "Find:"와 종류 콤보(Curves·Notifies·Sync Markers), "Refresh"("Refresh search results."), "Match Case"("Whether to match case when searching."), "Match Whole Word"("Whether to match the whole word or just part of the word when searching."), "Skeleton"과 에셋 칸("Choose a Skeleton asset to filter results by.")이다. Curves일 때만 "Morph Targets"("Whether to search morph targets in skeletal meshes while searching for curves.")와 "Materials"("Whether to search material parameters in skeletal meshes while searching for curves.")가 이어진다. 종류를 바꿔도 종류마다의 설정은 남는다.
3. **글 칸.** "Find"와 "Replace With"다. 둘 다 그 종류의 이름을 모두 모은 목록에서 고를 수 있다(이름 차례, 한 번에 100개 — 더 있으면 글을 쳐서 좁힌다). 고르면 바로 그 글로 찾고, 화살표로 옮기는 동안에도 칸에 보이는 글로 찾는다. 바꿀 글이 이름이 될 수 없으면 칸에 까닭을 보인다.
4. **결과.** 찾는 글이 비면 없다. 있으면 이름이 맞는 에셋의 목록이고, 열은 "Name", "Results"("The matching results that are in each asset"), 형식, 경로다. Results는 맞은 이름을 쉼표로 잇고, morph는 "Morph targets: ", 파라미터는 "Material parameters: "를 앞에 붙인다. 여럿을 고를 수 있고 두 번 누르면 그 에셋의 편집기를 연다.
   - 목록은 이 모듈의 것이다(`NameFindList`). UE는 에셋 선택기에 열을 더해 쓴다. Rocks의 선택기는 에셋 브라우저의 색인 모형으로 항목을 고르므로, 저장하지 않은 편집까지 읽은 결과를 넣으려면 모형을 둘 두어야 한다. 열을 누르면 정렬하고("Results"는 맞은 이름의 수), 처음은 이름 차례다. 아래에 항목 수와 고른 수를 보인다. 다시 찾아도 남은 에셋은 고른 채다. `/Engine` 에셋은 고칠 수 없으면 뺀다.
   - 열린 패키지는 지금 객체의 이름을 읽고, 닫힌 패키지는 태그를 읽는다. 저장하지 않은 편집도 결과에 나온다. 머티리얼 파라미터도 같다.
   - 태그가 없던 때 저장한 에셋은 다시 저장해야 나온다. UE의 "could not be indexed" 링크는 만들지 않는다(옛 에셋을 고려하지 않는다).
   - 이름의 글은 찾는 쪽의 테이블(`NameTextTable`)이 갖는다. 태그는 프로젝트의 모든 이름이라, 지울 수 없는 세션의 이름 풀에 넣지 않는다. 맞는지는 글마다 한 번만 본다.
   - 읽지 못한 에셋은 빼고 에셋마다 한 번 Warning을 남긴다.
5. **갱신.** 글과 조건을 바꾸거나 Refresh를 누르거나 색인이나 열린 에셋이 바뀌면 다음 프레임에 한 번 다시 찾는다. 찾는 글이 비면 에셋을 읽지 않는다.

### MX9h3 — 바꾸기와 지우기

1. **단추.** 아래 오른쪽에 "Remove"("Remove selected items"), "Remove All"("Remove all matching items"), "Replace"("Replace selected items"), "Replace All"("Replace all matching items")이다. 앞의 것은 고른 에셋, All은 찾은 에셋 모두다. Replace는 바꿀 글이 비어 있거나 이름이 될 수 없으면 꺼진다. 대상이 없으면 모두 꺼진다.
2. **흐름.** 대상 패키지를 열고(메시면 파라미터를 켰을 때 머티리얼까지), 에셋마다 계획을 만들고, 바뀌는 객체를 모두 실행 취소 기록 하나로 고친다("Replace {종류}", "Remove {종류}"). 여는 동안 진행 창 "Replacing {종류} in {수} Assets..."("Removing …")이 뜨고 취소할 수 있다. UE는 취소하면 앞의 에셋만 바뀐 채로 끝난다. Rocks는 고치기 전에 모두 열므로 취소하면 아무것도 바뀌지 않는다. 마지막 에셋을 여는 동안 누른 취소도 받는다. 취소하면 못 고친 것도 알리지 않는다.
   - 차례는 대상 모으기 → 열기(진행 창) → 계획 → 머티리얼의 그래프 세션 열기 → 닫을 것 닫기 → 기록이다. 세션을 먼저 여는 것은, 열지 못한 머티리얼도 닫을 것에 들게 하려는 것이다. 머티리얼은 맞는 파라미터가 있는 것만 연다.
   - 에셋의 객체는 `EditRecorded`가 통째로 기록하고, 머티리얼의 그래프 명령은 그 안에서 같은 실행 취소 기록에 든다. 바뀌는 것이 머티리얼뿐이면 기록을 직접 연다.
   - 진행 창은 `EditorFramework`의 `ItemProgress`다(여러 항목을 한 번에 처리하는 동작의 창 — 끝난 항목 수를 센다. 임포트의 `ImportProgress`는 임포터가 알리는 진행까지 받아 따로 있다). 열 에셋이 둘 이상일 때 취소할 수 있다.
   - 도는 동안에는 탭이 다시 찾지 않는다. 끝나면 한 번 다시 찾는다.
3. **열린 패키지.** 바뀐 패키지는 열린 채 dirty로 남아 Save All이 저장한다(UE와 같다). 바뀌지 않은 패키지는 이 동작이 연 것만 고치기 전에 닫는다. 바뀔 패키지가 강하게 참조하는 패키지는 끊기지 않게 열어 둔다. 닫기는 `CloseTemporary`다: `CloseOpened`는 실행 취소 기록을 비운다. 기록이 실패해 되돌린 패키지는 열린 채 둔다(깨끗하다).
4. **못 고친 것.** 열지 못한 에셋, 읽기 전용 에셋, 거절한 이름이 있으면 나머지를 고치고 알림 하나로 센다: "{수} names in {수} assets could not be replaced." 지우기면 "… could not be removed."다. 까닭은 에셋마다 로그의 Warning에 남긴다. 열지 못한 에셋의 이름은 색인의 태그에서 센다. 기록이 실패하면 모두 되돌리고 "The names could not be changed."를 알린다. 다른 편집이 열려 있을 때도 같다.
5. **머티리얼.** 그래프 결합과 노드 등록부는 머티리얼 편집기의 것이라 `EditorMaterial`이 공개 모듈 API로 고치기를 맡는다(`EditorMaterialModuleApi::ParameterEditor()` → `MaterialParameterEditor`). 함수는 둘이다: `Open(package)`은 문서와 그래프 세션을 열고(실행 취소 기록이 쉬는 동안), `Change(package, changes, title)`는 열린 기록 안에서 이름을 바꾸거나(노드의 `parameterName`) 노드를 지운다(새 이름이 None). 머티리얼 편집기 창이 열려 있으면 같은 세션을 쓰므로 그래프가 바로 따라 바뀐다. 모듈이 없으면 머티리얼은 고치지 못한 것으로 센다. 같은 머티리얼의 다른 파라미터와 이름이 겹치면 거절한다. 벡터·텍스처·정적 스위치 같은 다른 종류도 본다: 종류가 다른 파라미터가 한 이름을 쓰면 번역이 실패한다.
   여러 메시가 한 머티리얼을 쓰면 한 번만 고친다. 머티리얼을 고치면 그 머티리얼을 쓰는 다른 메시에도 미친다. 인스턴스가 덮어쓴 값은 이름이 아니라 노드의 `parameterId`로 찾으므로 이름을 바꿔도 남는다. UE는 부분 일치로 지울 때 파라미터 이름 대신 morph 이름을 쓴다. 결함으로 보고 따르지 않는다.
6. **진입점.** Anim Curves 탭의 단추 줄에 "Find/Replace Curves..."("Find and replace curves across multiple assets")를, 문맥 메뉴에 "Find Curve Uses"("Open the find/replace tab to find all uses of this curve", F3, 하나일 때)를 더한다. 둘 다 고른 첫 커브를 찾는 글로 넣고 전체 일치를 켜며, "Morph Targets"와 "Materials"를 그 커브의 표시대로 켜거나 끈다(UE `FindReplaceCurves`). 고른 것이 없으면 단추는 탭을 Curves로 열기만 한다. 고른 스켈레톤은 그대로 둔다(UE와 같다).

### 시험

- 태그: 종류마다의 이름, 겹친 이름은 하나, 이름이 없으면 태그 없음, 저장하고 색인에서 읽기.
- 계획: 전체·부분·대소문자, 이름 여럿이 이어 바뀌기, 겹침의 거절과 합치기, 거절이 다른 거절을 부르는 때, 대소문자만 바꾸기, 이름이 될 수 없는 글.
- 데이터: 종류마다 바꾸기와 지우기, 나머지 값이 그대로, `timeStretchCurve`.
- 찾기: 열린 에셋과 닫힌 에셋, 스켈레톤 거르기, morph와 파라미터의 켜고 끄기, 인스턴스를 거친 머티리얼, 빈 글.
- 바꾸기: 여러 에셋의 실행 취소 하나, 읽기 전용이 섞인 것, 첫 에셋과 마지막 에셋에서의 취소, 다른 종류의 파라미터가 쓰는 이름, 같은 머티리얼을 쓰는 두 메시, 바뀌지 않은 패키지를 닫음, 바뀔 패키지가 참조하는 패키지는 남음, 기록 실패의 되돌리기.
- 머티리얼 파라미터(`EditorMaterial`): 두 종류의 노드, 하위 그래프, 이름과 지우기, 대소문자만 다른 이름, 나머지 속성이 그대로, 실행 취소, 다른 에셋과 한 기록으로 고치기와 되돌리기, 세션 없이 고치기의 거절.
- 탭: 단추의 켜짐, 고른 것과 모두, 진입점 둘, 종류마다 남는 설정.
- self-test 캡처: `SkeletalMeshFindReplace.ppm`.

## 17.13 MX9d — 본 자세 미리보기

UE 근거는 `ED/SkeletonEditor/Public/BoneProxy.h`, `SK/BoneProxy.cpp`, `SK/BoneProxyDetailsCustomization.cpp`, `PE/SkeletonSelectionEditMode.cpp` 89–690행, `SK/SkeletonTreeCommands.cpp`, `AnimationWidgets/Public/SAdvancedTransformInputBox.h` 960–1335행이다.

1. **값의 자리.** `SkeletonBonePose`가 본 이름마다 더할 변환(offset)을 갖는다. 새 local = offset × 재생 중인 local이다. 창마다 하나이고 에셋이 아니다: 저장하지 않고, 패키지를 dirty로 만들지 않고, 창을 닫으면 사라진다. 메시를 다시 임포트하거나 LOD를 바꿔도 이름으로 남는다. 항등이 된 본은 목록에서 뺀다.
   - 실행 취소에는 남는다(UE도 `PreviewInstance`를 기록한다). 기록은 문서 내용을 바꾸지 않는 단계(`StructuralStep::ChangesContent` 거짓)다. 앞뒤 목록을 통째로 쥐고 상태를 약하게 가리킨다. 창이 먼저 닫히면 그 기록은 아무 일도 하지 않는다.
   - 끄는 동안에는 목록만 바뀌고, 놓을 때 처음 목록과 지금 목록으로 기록 하나를 남긴다. 같으면 기록이 없다. 끄는 중에 다른 편집이 두 에셋을 다시 읽거나, 실행 취소나 Reset이 자세를 바꾸면 끌기를 버린다(17.8절 3과 같다). 단추를 누르고 아직 움직이지 않은 때도 같다: 누를 때 읽은 값으로 새 자세를 덮어쓰지 않는다.
   - float으로 담을 수 없는 값은 받지 않는다. 컴포넌트가 목록 전체를 거절하기 때문이다.
2. **미리보기.** 미리보기는 프레임마다 목록이나 그리는 메시가 바뀌었는지 보고, 바뀌었으면 컴포넌트에 목록을 통째로 준다(`SetPreviewBoneOffsets`). 이름은 그리는 메시의 pool 이름으로 바꾼다. 메시에 없는 본의 값은 상태에만 남는다. 스킨 자세는 그 프레임에 다시 구하므로 Realtime이 꺼져 있어도 보인다. 천은 다음 Tick에 따라온다.
   - 천을 칠하는 동안에는 빈 목록을 준다. 칠하기는 기준 자세의 천을 보이므로 몸도 기준 자세여야 맞는다. 칠하기를 끄면 자세가 돌아온다.
   - `SkeletonPose`는 관절마다 지금 자리에 더해 offset이 없을 때의 자리(기준 — `FindPreviewBoneBase`)와 메시의 기준 local을 갖는다. offset이 없는 본의 기준은 지금 자리다.
3. **Details.** 고른 것 가운데 소켓이 없고 본이나 가상 본이 있으면 본의 행이다. 소켓이 하나라도 있으면 소켓만 보인다(17.8절 1).
   - 묶음 "Bone": Bone Name(읽기 전용). 여럿이면 "Multiple Values"다.
   - 묶음 "Transforms": 첫 행은 보일 것을 고르는 여러 고름 단추 Bone("The transform of the bone")·Reference("The reference transform of a bone (original)")다. 처음은 둘 다 켜져 있고, 창이 열려 있는 동안 남는다. 하나는 늘 켜져 있다. 그 아래 켜진 것마다 같은 이름의 펼침 행과 Location·Rotation·Scale 행이 있다.
   - Bone 행의 이름 옆에는 local과 world를 오가는 아이콘 단추가 있다. 처음은 셋 다 local이다. Shift·Ctrl·Alt와 함께 누르면 셋 모두 바뀐다. world는 메시 공간이다(미리보기 컴포넌트는 원점에 있다). Scale 행에는 비율 잠금 단추가 있다. Reference는 늘 부모 기준이고 읽기 전용이다.
   - 여럿이면 같은 값(차이 1e-4 이하)은 그 값, 다르면 빈 칸이다. 가상 본은 값만 보인다. 고른 것이 모두 가상 본이면 Bone 행이 꺼진다. 지금 그리는 메시에 없거나 지금 LOD가 평가하지 않는 본이 있으면 Bone 행은 빈 값이고 꺼진다. 메시에 없는 본이 있으면 Reference도 빈 값이다. 로드 전도 같다.
   - 되돌리기 화살표는 그 성분의 offset이 항등이 아닐 때 있다. UE는 지금 값과 기준 자세의 값을 견주므로 애니메이션이 재생 중이면 눌러도 사라지지 않는 화살표가 남는다. 펼침 행의 화살표는 세 성분을 모두 되돌린다. 실행 취소 글은 "Reset to Default"다.
   - 행과 펼침 행을 복사하고 붙일 수 있다. 글은 `TransformRowText`의 것이고, 펼침 행은 `Location=`·`Rotation=`·`Scale=`로 시작하는 세 줄이다. 여럿을 골랐으면 첫 본의 값을 복사하고 고칠 수 있는 모든 본에 붙인다. 실행 취소 글은 "Paste Transform"이다. 글이 맞지 않으면 아무것도 바꾸지 않고 Warning을 남긴다.
   - 행의 셈(`TransformRowNumbers`, `SharedRowNumbers`), 글(`BoneTransformText`), 공간 단추(`TransformSpaceButton`)는 SkeletonView에 있다. IK Rig의 세부 창(IkRig 6.11절)도 쓴다.
4. **값 고치기.** 한 성분을 정하면 고른 본마다 지금 보이는 변환(local이나 world)에서 그 성분만 바꾼 변환을 만들고, 그 변환이 되는 offset을 셈한다. 바꾼 행(Location·Rotation·Scale)의 offset만 바뀐다. 부모와 자식을 함께 골랐으면 부모부터 고치고, 자식의 world 값은 고친 부모 위에서 셈한다. 그래서 함께 고른 본이 모두 친 값이 된다. UE는 앞 프레임의 자세로 저마다 셈해 자식이 부모만큼 더 움직인다.
   - 비율 잠금은 본마다 새 값 / 옛 값을 나머지 축에 곱한다. 옛 값이 1e-4 이하이면 나머지 축은 그대로다. 끄는 동안의 비율은 끌기 시작 때의 값이 기준이다.
   - 부모나 재생 중인 배율이 0인 축으로는 옮기거나 키우지 못한다.
   - 여럿이 이미 함께 보이는 값을 칸에서 다시 확정하면(고치지 않고 떠난 칸) 아무것도 바꾸지 않는다. 함께 보이는 값은 본마다 1e-4까지 다를 수 있다.
   - 음수이면서 축마다 크기가 다른 부모 아래에서는 전단이 생긴다. 이때 world 회전은 친 값에 가까운 값이 된다. 자리는 정확하다(UE도 전단을 버린다).
   - 실행 취소 글은 "Set Location"·"Set Rotation"·"Set Scale"이다. 여럿을 골랐으면 끌기가 꺼진다(17.8절과 같다).
5. **gizmo.** 마지막에 고른 것이 본이면 그 자리에 본의 회전으로 선다. 소켓의 gizmo와 같은 것이다: 모드 셋, 끌기, 키, 칠하는 동안, 안내 글이 모두 17.8절 4와 같다. 소켓의 부모 본 자리에 해당하는 것이 본의 기준 자리다. 끄는 동안의 기준은 잡은 때의 것이다.
   - 가상 본에는 없다. 지금 LOD가 평가하지 않는 본에도 없다. 고칠 수 없는 메시에도 있다(에셋을 고치지 않는다). Alt의 복제는 뜻이 없다.
   - 실행 취소 글은 "Translate Bone"·"Rotate Bone"·"Scale Bone"이다(UE는 크기도 "Translate Bone"이다).
   - 여럿을 골랐어도 마지막 하나만 움직인다.
6. **명령.** 스킨 메시 편집기 명령 셋에 둘을 더한다. 트리와 viewport의 키가 함께 듣는다.

   | 명령 | 키 | 도움말 | 하는 일 |
   |---|---|---|---|
   | Reset Bone Transforms | Ctrl+I | Reset the transforms of the selected bones | 고른 본의 offset을 뺀다. 트리 메뉴의 "Selected Bone Actions"에서 Copy Bone Names 다음에 있다(본을 하나라도 골랐을 때) |
   | Reset All Bones Transforms | Ctrl+Shift+I | Reset the transforms of all the bones | 모든 offset을 뺀다. 메뉴에는 없다(UE와 같다) |

   뺄 것이 없으면 꺼진다. 실행 취소 글은 "Reset Bone Transforms"와 "Reset All Bone Transforms"다.
7. **하지 않는 것.**
   - UE의 "Mesh Relative" 묶음은 미리보기 컴포넌트의 상대 변환이고 root motion이 옮긴 양을 보이려고 있다. 메시 창의 컴포넌트는 늘 원점에 있어 보일 것이 없다. 애니메이션 편집기(EditorAnimation)에서 만든다.
   - 메시 창에는 재생이 없어 끄는 동안 재생을 멈추는 일도 없다.
   - 섹션 맞추기(13.5절)와 칠하기, UV·노멀 보기처럼 에셋의 형상에서 셈하는 것은 기준 자세를 쓴다.

### 시험

- 셈: local과 world의 세 성분, 배율·회전·거울이 있는 부모, 배율 0, 부모와 자식을 함께, 비율 잠금, 섞인 값, 글 복사와 붙이기.
- 상태: 끌기의 기록 하나, 바뀌지 않은 끌기, 버리기, 되돌리기와 다시 하기, revision과 dirty가 그대로, 창이 먼저 닫힌 기록, 항등 빼기.
- 미리보기: 이름 pool이 다른 메시, 메시에 없는 본, 메시 교체 뒤, Realtime 끔, 칠하는 동안.
- Details: 본·가상 본·여럿·소켓과 함께·커브와 오가기, 단추 셋, 끌기와 확정, 되돌리기, 늦은 확정, LOD 밖의 본.
- gizmo와 명령: 세 모드의 값, 고칠 수 없는 메시, 가상 본, 끊긴 끌기, 메뉴와 키의 켜짐.
- self-test 캡처: `SkeletalMeshBonePose.ppm`.
