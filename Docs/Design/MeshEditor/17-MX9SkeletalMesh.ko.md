# 17장. 스킨 메시 편집기의 나머지(MX9) 세부

상위: [메시 편집기](README.ko.md). 결정은 [2장](02-EditorFrame.ko.md) MXD12와 이 장의 17.2절이다.

스킨 메시 창에 UE Skeletal Mesh Editor가 가진 나머지를 만든다: Skeleton 트리, 본과 소켓의 화면 표시와 편집, Morph Target Previewer, Anim Curves, Find/Replace, 에셋 가족 줄. UE가 Persona로 여러 편집기에 함께 주는 부품이므로 상태와 화면을 메시 창에서 떼어 둔다(2장 MXD12).

UE 근거의 경로 약어: `SK/` = `Engine/Source/Editor/SkeletonEditor/Private/`, `PE/` = `Engine/Source/Editor/Persona/Private/`.

## 17.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX9a | 스켈레톤 모델과 고르기 상태, Skeleton 탭(본·가상 본·소켓 트리, 찾기, 거르기, 표시 옵션) | MX5 |
| MX9b | viewport의 본·소켓 그리기와 클릭으로 고르기, 본 표시 메뉴, F로 맞추기 | MX9a, MX8e의 도구 |
| MX9c | 소켓 편집: 더하기·이름 바꾸기·지우기·복사와 붙여넣기·부모 바꾸기·메시 소켓 만들기와 스켈레톤으로 올리기, Details의 소켓 값, gizmo | MX9b, MX8f의 gizmo |
| MX9d | 본 자세 미리보기: Details의 본 변환 값, gizmo로 돌리기·옮기기, Reset Bone Transforms | MX9c, 요청 MXR19(17.6절) |
| MX9e | 가상 본 더하기·이름 바꾸기·지우기, Translation Retargeting 열 | MX9c |
| MX9f | Morph Target Previewer | MX5 |
| MX9g | Anim Curves(스켈레톤 커브 정보 편집) | MX9a |
| MX9h | Find/Replace(소켓·커브 이름) | MX9c, MX9g |
| MX9i | 에셋 가족 줄, Toolbox | 스켈레톤·애니메이션 편집기(EditorAnimation) |

만들지 않고 미루는 것과 까닭이다.

- Mesh Controller Mapping: Control Rig 대응이 없다.
- Blend Profile 열과 메뉴: 스켈레톤 데이터에 blend profile이 없다. 애니메이션 쪽이 데이터를 만들면 MX9e의 열 구조에 더한다.
- Attached Assets(Add Preview Asset): 스켈레톤·메시에 미리보기 부착 데이터가 없다.
- LOD Bone Reduction(Remove Selected…): 메시 축소기와 함께 한다(MX2c4).
- Selected Bone Weight·Selected Morph Target Vertices 겹쳐 보기: 렌더러의 보기가 먼저 있어야 한다(MX8h와 함께).
- Bake Out Materials: 머티리얼 굽기가 먼저 있어야 한다.

## 17.2 결정

- **MXD36 두 에셋.** 본 계층은 메시와 스켈레톤이 저마다 갖고, 소켓도 둘 다 가질 수 있다. 트리는 메시의 본을 바탕으로 하고, 스켈레톤에만 있는 본도 보인다(UE는 스켈레톤의 본을 모두 보이고 메시에 없는 본을 흐리게 그린다). 메시에 스켈레톤이 없으면 메시의 본과 메시 소켓만 보이고 스켈레톤을 고치는 명령은 꺼진다.
- **MXD37 두 에셋의 편집.** 소켓과 가상 본, 커브 정보는 편집 필드로 드러난 값이 아니다. 그러므로 `EditRecorded`로 고칠 에셋의 객체만 기록하고 쓴다(11.4절 1과 같은 길). 스켈레톤을 고치면 스켈레톤 패키지가 dirty가 된다. 메시 창의 Save는 메시만 저장한다. UE도 같다. 스켈레톤이 읽기 전용이면 스켈레톤 명령만 꺼진다.
- **MXD38 고르기.** 본·가상 본·소켓은 번호가 아니라 종류와 이름, 어느 에셋의 것인지로 고른다. 문서가 바뀌면 이름으로 다시 찾는다. 고르기는 실행 취소 대상이 아니다(MX8d와 같다). UE의 selection도 이름으로 되찾는다(`SK/SSkeletonTree.cpp` FScopedSavedSelection).
- **MXD39 섹션 고르기와의 관계.** viewport의 클릭은 본과 소켓이 먼저, 섹션이 다음이다. 본이나 소켓을 고르면 섹션 강조를 지우지 않는다(UE는 둘이 따로다). 빈 곳을 누르면 본·소켓 고르기와 섹션 강조를 모두 지운다.
- **MXD40 표시 설정의 자리.** 본 그리기 종류, 로컬 축, 본 이름, 트리의 거르기 옵션(펼친 채 거르기·부모 숨기기·본 번호)은 사용자 설정(`SkeletonViewSettings`)에 저장한다. UE의 `UPersonaOptions`에 있는 값이다. 본 거르기(All 등)와 소켓 거르기는 창을 열 때마다 처음 값이다(UE와 같다).

## 17.3 MX9a — 모델과 고르기 상태

`EditorMesh/Private/Skeleton/`에 둔다.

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

UE 근거는 `Runtime/Engine/Private/SkeletalDebugRendering.cpp`, `PE/AnimationEditorViewportClient.cpp` 2016–2400행, 색은 `UnrealEd/Private/PreferenceStubs.cpp` 152–157행이다.

1. **도구.** 스킨 메시 viewport의 도구 `SkeletalMeshViewTool`이 그리고 고른다. 천 칠하기 도구가 켜져 있는 동안에는 물러난다(칠하기가 viewport 도구를 가진다).
2. **자세.** 미리보기 컴포넌트의 지금 component 공간 자세로 그린다. 로드 전이면 그리지 않는다. 메시에 없는 본은 그리지 않는다.
3. **본.** 관절마다 본의 회전을 따른 선 구와, 자식마다 구와 구 사이를 잇는 네모뿔이다. 구의 옆 수는 10, 뿔은 4다. 가장 앞 그룹에 그려 메시에 가리지 않는다. 색은 처음 (0, 0, 0.025), 고른 본 (0.2, 1, 0.2), 고른 본의 자손 (1, 1, 1), 고른 본에서 부모로 가는 뿔 (0.85, 0.45, 0.12), 가상 본 (0.4, 0.4, 1)이다. 고른 본과 그 자손에는 로컬 축 셋을 그린다.
4. **그리는 본.** None, Selected Only, Selected and Parents, Selected and Children, Selected and Parents and Children, All Hierarchy다. 처음은 Selected Only다(UE `DefaultBoneDrawSelection` 1). Shift+B는 All과 None을 오간다. 본 크기는 메뉴의 숫자 칸이고 처음 1이다.
5. **소켓.** 부모 본에서 소켓까지 선을 긋고, 소켓 자리에 크기 2의 선 마름모와 축을 그린다. 스켈레톤 소켓은 흰색, 메시 소켓은 빨강, 고른 소켓은 (1, 0.34, 0)이다. Sockets 보기가 꺼져 있으면 그리지 않는다. 마름모와 축은 로컬 축 표시가 All이거나 고른 소켓일 때 그린다.
6. **클릭.** 본(구와 뿔 어느 쪽이든)이나 소켓 마름모를 누르면 하나를 고른다. Ctrl은 더하고 뺀다. 섹션 강조와의 관계는 MXD39다.
7. **F.** 고른 본은 그 자리를 중심으로, 고른 소켓은 반지름 30으로 카메라를 맞춘다. 고른 것이 없으면 13.5절의 섹션 맞추기다.
8. **메뉴.** viewport의 Show 메뉴에 Bones 묶음(그리는 본 여섯, 본 크기, Bone Names, Multi-Color Bones)과 Sockets, Local Axes(None·Selected Only·All — 처음 All)를 더한다.
9. **본 이름.** Bone Names가 켜져 있으면 그리는 본의 이름을 화면 글로 쓴다. 카메라 뒤의 본은 쓰지 않는다.

## 17.6 요청

- **MXR19 미리보기 자세 덮어쓰기**(MX9d, 컴포넌트 세션): 미리보기 컴포넌트가 본 이름마다 local 변환을 덮어쓴 자세를 쓰게 한다. UE `UAnimPreviewInstance::ModifyBone`에 해당한다. 편집기 전용이고 저장하지 않는다. 덮어쓴 자세로 천과 물리도 움직여야 하므로 `PoseableMeshComponent`로 바꿔 쓰지 않는다.
- viewport 화면 글: 렌더 쪽 `ViewportTextBox`(Strata)가 오면 본 이름도 그것으로 쓴다.
