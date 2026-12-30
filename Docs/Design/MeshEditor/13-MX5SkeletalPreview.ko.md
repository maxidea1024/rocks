# 메시 편집기 — 13. MX5 세부: 스킨 메시 미리보기

[목차](README.ko.md)

상태: MX5a·MX5d 구현(2026-12-23), MX5r·MX5b·MX5c 구현(2026-12-24).

스킨 메시 창에 미리보기를 넣고, 보이는 섹션을 클릭으로 골라 천을 만들고 묶는다. 바탕(장면·viewport·카메라·툴바)은 Strata [48장](../RocksStrata/48-AssetPreview.ko.md)이 만들었고 정적 메시 창이 이미 쓴다. 이 장은 그 위에 얹는 것만 정한다.

약어: P = `Editor/Persona/Private/PersonaMeshDetails.cpp`, K = `Editor/SkeletalMeshEditor/Private/SkeletalMeshEditor.cpp`, C = `Editor/Persona/Private/SCreateClothingSettingsPanel.cpp`(모두 UE 5.8 `Engine/Source` 아래).

### 13.1 확인한 사실

UE:

1. **강조와 격리는 미리보기 컴포넌트의 네 값이다.** 고른 섹션, 고른 머티리얼, 격리한 섹션, 격리한 머티리얼이다. 서로 묶여 있다(P 6112–6250행).
   - 섹션을 강조하면 머티리얼 강조·격리를 지우고, 격리된 섹션이 다른 섹션이면 격리도 푼다.
   - 섹션을 격리하면 머티리얼 강조·격리를 지우고, 강조된 섹션이 다른 섹션이면 강조도 푼다.
   - 머티리얼 쪽도 대칭이다. 끄기는 그 값만 지운다.
2. **강조는 선택 외곽선이다.** 고른 섹션(또는 그 머티리얼을 쓰는 섹션)만 외곽선 대상이다. 격리는 다른 섹션을 그리지 않는다(`SkeletalMeshSceneProxy.cpp` 490–500·689–697행).
3. **섹션 클릭**은 왼쪽과 오른쪽이 모두 고르고, 오른쪽은 이어서 메뉴를 연다. 메뉴의 LOD는 지금 그리는 LOD다(K 1549행).
4. **만들기 패널 기본값**(C 25–72행): 이름 "{메시 이름}_Clothing", physics asset은 메시의 것, 너비 300 이상. LOD 만들기는 이름과 physics asset을 숨기고 "Target" 범주에 대상 천("Select target clothing...")과 대상 LOD("Replace LOD {n}"·"Add LOD {n}")를 둔다. 천을 바꾸면 대상 LOD를 비운다. 둘을 고르기 전에는 Create가 꺼진다.
5. **천을 만든 뒤** 강조와 격리를 모두 지운다(K 945–954행).
6. **F 키**는 고른 섹션이 있으면 그 섹션의 경계에 맞춘다(`AnimationEditorViewportClient.cpp` 2566행).

Rocks:

1. `SkinnedMeshComponent::SetForcedLodModel`이 있다(0 = 자동, n + 1 = LOD n).
2. picking 결과는 인스턴스까지만 가른다. hit proxy 픽셀이 GPU Scene 행만 담는다([Renderer 49.4절](../Renderer/49-EditorPickingOutlineDesign.ko.md)). 그리기 묶음은 이미 섹션마다 나뉜다(`DrawItemKey::section`).
3. 정적 메시는 고정 LOD를 정해도 늘 LOD 0으로 그린다. `StaticMeshComponent::SetForcedLodModel` 값을 렌더 메시 키가 읽지 않고, 캐시도 LOD 0 데이터만 올린다. LOD 메뉴가 정적 메시에서도 동작하려면 고쳐야 한다(MXR17).
4. 선택 외곽선도 인스턴스 단위다. 섹션을 빼고 그리는 길이 없다. 쿠킹 섹션의 `disabled`도 렌더러가 읽지 않는다(MXR6).

### 13.2 결정

- **MXD31 미리보기 공용 부분.** 정적·스킨 미리보기는 장면 만들기, 로드 기다리기, 실패 글, 처음 맞추기가 같다. `StaticMeshPreview`를 `MeshPreview`로 넓혀 대상 컴포넌트를 다루는 부분만 둘로 나눈다. 같은 코드를 두 벌 두지 않는다. LOD가 없는 빈 메시는 크기가 없으므로, 나중에 크기가 생기면 한 번 다시 맞춘다.
- **MXD32 창 상태.** `MeshPreviewState`가 미리보기 LOD(자동 또는 번호)와 13.1절 1의 네 값을 갖는다. 바꾸는 규칙은 이 형식 안에만 둔다. Details 체크, viewport 클릭, 메뉴가 같은 함수를 부르고, 바뀌면 미리보기와 Details가 알림을 받는다. 저장하지 않으며 실행 취소 대상이 아니다.
- **MXD33 섹션 번호는 렌더러가 답한다.** picking 결과에 섹션 번호를 더한다(13.3절). CPU에서 삼각형을 다시 맞춰 보지 않는다. skinning·morph·마스크 머티리얼까지 반영하려면 GPU와 같은 계산을 한 벌 더 가져야 하기 때문이다.
- **MXD34 섹션 표시는 인스턴스 값이다.** 강조·격리·숨기기를 인스턴스마다 섹션 비트로 준다. 칠하기(MX6)의 "묶인 섹션 숨기기"도 같은 값을 쓴다(MXR2의 섹션 숨기기를 대신한다).
- **MXD35 저장 전 값.** 메시를 고치면 48.5절의 길로 새 모습이 온다. 새 판이 오면 섹션 수가 달라질 수 있으므로, 범위를 벗어난 네 값과 LOD를 비운다.

### 13.3 렌더러에 필요한 것

| 번호 | 내용 |
|---|---|
| MXR15 | picking 결과에 섹션 번호를 더한다. hit proxy pass에 대상을 하나 더 두고, 그리기 상수의 남는 비트로 섹션 번호 + 1을 넘긴다. 점 결과는 칸마다 섹션을 함께 준다. 사각형 결과는 그대로다. 편집 요소 칸은 0이다. 렌즈 왜곡을 켜면 섹션도 id와 함께 옮긴다. 결과 형식 번호를 올린다 |
| MXR16 | 인스턴스마다 섹션 상태 둘: 그리지 않음, 외곽선에서 뺌(비우면 지금처럼 인스턴스 전체). 그리지 않을 섹션은 모든 pass에서 빠진다(그림자·hit proxy 포함). 바꾸면 그 인스턴스의 그리기 항목만 다시 만들고 그림자 캐시를 무효화한다. 값이 있는 인스턴스만 표에 둔다 |
| MXR6 | 쿠킹 섹션 `disabled`도 같은 자리에서 뺀다 |

정적 메시의 고정 LOD(MXR17)는 셰이더와 렌더러 모듈을 바꾸지 않으므로 MX5a에서 따로 한다.

- 메시 로드 사본(`StaticMeshLoadInfo`)이 렌더 LOD 수를 갖는다. `StaticMeshComponent::RenderLod()`는 고정 값이 있으면 그 번호를 LOD 수 안으로 자르고, 자동이면 화면 크기로 고른 LOD다([EngineRuntime 30.9절](../EngineRuntime/30-MeshComponents.ko.md)).
- 렌더 장면은 이 번호로 메시를 요청한다. 번호가 바뀌면 새 LOD의 메시와 섹션 머티리얼이 모두 준비될 때까지 앞 LOD를 그리고, 준비된 프레임에 한 번에 바꾼다. 새 LOD가 실패하면 앞 LOD로 가리지 않는다. 메시를 기다리던 중에 바뀌면 새 번호로 다시 요청한다. skinned도 같은 길이다(38.5d절은 바뀌는 순간 옛 인스턴스를 뺐다). skinned는 자세를 새 LOD로만 계산하므로, 새 LOD를 기다리는 동안 앞 LOD의 자세는 멈춘다. 두 LOD의 자세를 함께 계산하는 것은 후속이다.
- 그래서 `SetForcedLodModel`은 렌더 상태를 다시 만들지 않고 렌더 장면에 알리기만 한다(`RenderSceneSubsystem::MarkLodDirty`). 렌더 장면은 알린 정적 메시만 다음 준비 때 `RenderLod()`로 다시 본다. 정적 메시는 수가 많고 LOD가 드물게 바뀌기 때문이다. 스킨 메시는 Tick이 LOD를 고르므로 프레임마다 본다.
- 캐시는 그 번호의 LOD를 올린다. 번호가 범위를 벗어나면 `CorruptData`다. 다른 LOD로 조용히 바꾸지 않는다.
- "LOD Auto"는 렌더 장면이 화면 크기로 고른 LOD를 그린다. 고르는 식과 최소 LOD, 스킨 메시의 미리 올리기는 [EngineRuntime 30.9절](../EngineRuntime/30-MeshComponents.ko.md)이 정한다.

`RenderSceneSubsystem`에는 `SetEditorSections(component, view)`를 더한다. `view`는 13.1절 1의 네 값과 더 숨길 섹션 목록이다. 서브시스템이 지금 LOD의 섹션과 슬롯으로 상태를 만들므로, LOD가 바뀌어도 슬롯 강조·격리가 이어진다. 나머지는 `SetEditorSelection`과 같은 규칙이다(프리미티브를 다시 만들어도 이어지고, 받아들여지지 않은 packet이면 다시 싣는다).

세부는 렌더러 문서 49장 개정(SP-RN2d)으로 적는다. 렌더 세션이 초안을 확인했다. 구현은 이 문서의 MX5r에서 한다. 머티리얼 셰이더의 hit proxy 출력이 바뀌므로 모든 머티리얼 셰이더를 다시 컴파일한다.

### 13.4 MX5a — 미리보기와 LOD 메뉴

1. **장면.** 스킨 메시는 `SkeletalMeshActor` 하나를 놓는다. 자세는 기준 자세다. World는 `BeginPlay`하지 않으므로 LOD·skinning 갱신은 미리보기가 프레임마다 컴포넌트를 직접 진행한다(48장 STD304). `MeshPreview`가 `PreviewWorldFrameClient`로 등록해, 그리기 전에 다음을 한다.
   - 창 상태의 LOD를 컴포넌트에 준다. 자동은 0, LOD n은 n + 1이다. 값이 같으면 아무 일도 없다. 자동이면 렌더 장면이 화면 크기로 LOD를 고른다. 창은 그 LOD를 `MeshPreviewState::SetAutoLod`로 적는다. 카메라를 옮겨 자동 LOD가 바뀌어도 섹션 강조·격리는 지우지 않는다. 다른 LOD를 그리는 동안에는 보이지 않고, 돌아오면 다시 보인다. UE는 LOD와 상관없이 같은 번호의 섹션을 강조하는데, LOD마다 섹션이 다르면 엉뚱한 섹션이 된다. 그리고 있지 않은 LOD의 섹션을 강조하면 그 LOD로 고정한다(지금 규칙 그대로).
   - 스킨 메시는 `UpdateLodStatus`를 부르고, skinning 결과가 없거나 그 LOD가 지금 LOD와 다르면 `RefreshSkinning`을 부른다.
2. **안내 글.** 지금의 자리 글을 없앤다. 스켈레톤이나 메시를 읽지 못하면 정적 메시와 같은 실패 글이다.
3. **LOD 메뉴.** 두 메시 창의 미리보기 툴바(`AssetEditor.PreviewToolbar`)에 묶음 "LOD"를 더한다.
   - 자리는 UE처럼 Show 다음, Performance 앞이다. 그래서 `EditorViewport`가 툴바에 넣는 구역을 둘("View", "Settings")로 나누고, `EditorMesh`가 그 사이에 구역 "LOD"를 넣는다. 다른 편집기의 미리보기에서는 이 구역이 비어 있다.
   - 항목은 "LOD Auto"와 "LOD {n}"이고 하나만 고르는 표시다. 제목은 "Preview LODs"다. 단추 글은 지금 고른 것이다. 메뉴를 열 때 LOD 수를 읽는다.
   - 툴바 메뉴는 모든 에셋 편집기가 함께 쓴다. 채울 때 문맥의 viewport로 메시 창을 찾는다(`MeshEditorRegistration::FindWindow`).
   - Details의 LOD Picker 콤보와 같은 값(`MeshPreviewState`)을 쓴다. 한쪽을 바꾸면 다른 쪽도 바뀐다.
   - Details의 Custom이 켜져 있으면 LOD Picker 콤보는 꺼지지만 이 메뉴는 쓸 수 있다. 미리보기 LOD만 바뀌고 보이는 범주는 체크가 정한다.
   - 골라 둔 LOD가 사라지면 자동으로 돌아간다.

### 13.5 MX5b — 섹션 고르기와 강조

1. **클릭.** 스킨 메시 창만 받는다. UE도 정적 메시 편집기의 클릭은 섹션을 고르지 않는다. 누른 자리에서 뗀 클릭만 고르기다(카메라 끌기와 가른다 — 레벨 viewport와 같은 문턱). 왼쪽과 오른쪽이 모두 고른다.
   - 누른 칸이 미리보기 메시면 그 섹션을 강조한다. 아니면 둘레 11 × 11칸에서 행 순서로 처음 만나는 메시의 섹션이다. 메시가 없으면 강조를 지운다. 격리는 그대로다.
   - 클릭은 섹션 강조를 바꾸고 슬롯 강조만 지운다. 슬롯 격리와 그 섹션의 격리는 남는다(`PickSection`). 누를 수 있는 섹션은 격리로 보이던 섹션이기 때문이다.
   - 요청은 `EditorPreviewViewport`가 맡는다(`SetOnPick`). 마지막 클릭 하나만 기다린다. 새 클릭이나 장면 바꿈이 앞 답을 버리고, 렌더러가 거부했거나 답을 잃은 클릭은 없던 일이다. 실은 프레임이 받아들여지지 않으면 다시 싣고, 답이 올 때까지 다시 그린다.
   - 천을 칠하는 동안에는 고르지 않는다. UE도 칠하기 모드가 선택 모드를 끈다. 도구가 `BlocksPicking`으로 알리고, 클릭할 때와 답이 올 때 모두 본다.
   - 새 LOD를 기다리며 앞 LOD를 그리는 동안의 답은 다른 LOD의 번호이므로 아무것도 바꾸지 않는다(`RenderSceneSubsystem::FindPickedInstanceLod`). 답이 오는 사이 LOD가 바뀌었거나 없어진 인스턴스도 같다. 빈 곳을 누른 것으로 보지 않는다.
2. **Details.** 섹션 행과 Material Slots 행에 Highlight·Isolate 체크를 더한다. 글과 도움말은 UE 그대로다. 섹션 체크는 그 LOD가 지금 그리는 LOD일 때 뜻이 있다. 다른 LOD의 섹션을 체크하면 미리보기 LOD를 그 LOD로 바꾼다. UE는 LOD가 자동이면 섹션 행이 지금 LOD만 보이므로 이 경우가 없다.
   - 섹션 값은 LOD 번호와 함께 갖는다. 그리는 LOD가 바뀌면 섹션 값 둘을 지운다(슬롯 값은 남는다). 자동은 그릴 수 있는 가장 낮은 LOD다.
   - 스킨 메시의 그릴 수 있는 가장 낮은 LOD는 메시의 Minimum LOD다. UE처럼 그 아래 LOD는 골라도 그리지 않고 Minimum LOD를 그린다(`ComputeMinLod`). 미리보기가 이 값을 창 상태에 주고(`SetMinimumLod`), Details는 그 아래 LOD의 섹션 체크를 끈다.
   - 강조·격리만 바뀌면 행을 다시 짓지 않고 살아 있는 체크만 맞춘다. 꺼진 섹션의 행에는 체크가 없다(UE와 같다).
3. **F 키.** 스킨 메시 창에서 강조한 섹션이 있으면 카메라를 그 섹션 경계에 맞춘다. 바닥은 옮기지 않는다. 경계를 모르면 카메라를 그대로 둔다(UE와 같다). 강조가 없거나 슬롯을 강조했으면 메시 전체다.
   - 경계는 원본 LOD에서 그 다각형 묶음의 정점으로 구한다(`MeshSectionBounds`). 쿠킹 섹션에는 경계가 없고 에디터 패키지에는 렌더 정점이 없기 때문이다. 기준 자세의 메시 공간 값이다. 마지막에 읽은 LOD의 값을 문서가 바뀔 때까지 기억한다.
4. **그리기.** `MeshPreview`가 프레임마다 창 상태의 네 값과 칠하기가 숨길 섹션을 `EditorSectionView` 하나로 모은다. 렌더 장면이 가진 값과 다를 때만 준다. 두 메시 창이 같다. 섹션 번호는 `lod`와 함께 준다. 그래서 새 LOD를 기다리는 동안 앞 LOD의 엉뚱한 섹션이 사라지거나 강조되지 않는다.

### 13.6 MX5c — 섹션 메뉴

1. 스킨 메시 창만 있다. 묶음·글·켜짐 조건은 1.4절과 3장 MXC5 그대로다.
   - 섹션을 오른쪽 클릭하면 강조한 뒤 누른 자리에 연다. 빈 곳은 열지 않는다. 답을 기다리는 사이 단추를 다시 누르고 있으면 열지 않는다(`EditorPreviewViewport::OpenContextMenu`가 `Busy`).
   - LOD 묶음의 "Generate section {k} up to LOD {n}"은 Details의 Generate Up To와 같은 편집(`SetGenerateUpTo`)이다. 읽기 전용이 아니면 늘 켜져 있다(UE와 같다).
   - 하위 메뉴를 채우지 못하면 Warning을 남긴다. 메시 이름을 읽지 못하면 새 천 이름은 "Clothing"이다.
2. 메뉴는 연 순간의 LOD·섹션·문서 revision을 갖는다. 실행할 때 revision이 다르면 Warning 뒤 아무 일도 하지 않는다(12.4절 1과 같은 규칙).
3. **Apply·Remove**는 Details 콤보와 같은 편집(`SetSectionCloth`)을 부르고 실패 알림도 같다.
4. **만들기 두 패널**은 하위 메뉴 안의 `ClothCreatePanel` 하나다. 칸은 13.1절 4다. Create는 메뉴를 닫고 MeshTools의 만들기 함수를 `EditFields` 하나로 부른다(실행 취소 하나). 성공하면 네 값을 비우고, 실패하면 알림과 로그를 남기고 메시는 그대로다.
   - 만들기는 Clothing 탭과 같은 편집 창구 `ClothEditing`(`CreateCloth`·`CreateClothLod`)에 있다. 원본을 읽을 패키지는 그 쓰기 안에서만 빌린다.
   - 칸은 UE처럼 범주로 묶는다: Target(대상 천·대상 LOD), Basic(Asset Name·Remove from Mesh), Collision(Physics Asset).
   - Remap Parameters 칸은 마스크 옮기기와 함께 MX7a에서 더했다(15.2절 6).
   - 정점 예산 경고(UE `[ClothSettings] LODVertexBudget`, 기본 꺼짐)는 설정과 함께 MX7c에서 더했다(15.4절 3).

### 13.7 MX5d — Preview Scene Settings 탭

UE 근거는 `ED/AdvancedPreviewScene/Private/SAdvancedPreviewDetailsTab.cpp`다.

1. **자리.** 두 메시 창에 탭 "Preview Scene Settings"를 둔다. 탭 클래스 `PreviewSceneTab`은 EditorViewport에 있고 머티리얼 편집기도 쓴다. 툴바의 프로필 메뉴에서도 연다([RocksStrata 48.10절](../RocksStrata/48-AssetPreview.ko.md)).
   - 스킨 메시는 기본 배치에서 Asset Details와 같은 묶음의 뒤쪽 탭이다(1.2절). 배치 번호를 올린다.
   - 정적 메시는 기본 배치에 없고 Window 메뉴로 연다. 자리는 Details와 같은 묶음이다(1.1절, MXD3).
2. **위쪽 줄.** 프로필 콤보와 아이콘 단추 셋(더하기·복사·지우기)이다. 접근성 이름("Add Profile"·"Clone Profile"·"Remove Profile")과 도움말은 UE 그대로다. UE는 글 단추라 좁은 탭에서 콤보가 사라지고 끝 단추가 잘린다.
   - 새 프로필과 복제한 프로필의 이름은 "Profile_{번호}"다. 번호는 지금 프로필 수에서 시작하고 겹치면 하나씩 올린다. 만든 프로필을 고른다.
   - Remove는 프로필이 둘 이상일 때만 켜진다. 예·아니요를 묻고, 지운 뒤 앞 프로필을 고른다. 묻는 사이 프로필 목록이 바뀌었으면 지우지 않고 Warning이다.
   - 이름이 빈 프로필은 콤보에 "Profile {번호}"로 보인다.
3. **아래쪽.** 고른 프로필의 Inspector다. 이름 영역은 없다. 행은 프로필 필드마다 하나이고 범주는 필드의 범주다. 순서는 선언 순서다.
4. **기본 프로필.** `AssetPreviewSettings::profiles`의 코드 기본값은 프로필 "Default" 하나다. 그래서 처음 여는 사람도 고칠 프로필이 있다. 사용자가 Editor Preferences에서 목록을 비우면 미리보기는 `AssetPreviewProfile` 기본값을 쓰고, 탭은 Add만 켠다.
5. **편집과 저장.** 설정 화면의 세션을 함께 쓴다(RocksStrata 31장 세부 17 `EditSection`).
   - 고친 값은 사용자 층에 저장된다. 열린 Editor Preferences도 같은 값을 보인다.
   - 실행 취소는 설정 화면의 기록이다. 초점이 탭 안에 있으면 Ctrl+Z·Ctrl+Y가 이 기록으로 간다(설정 화면과 같음). 더하기·복제·지우기·고르기는 저마다 실행 취소 하나다.
   - viewport의 조명 끌기(K·L)와 Toggle Floor·Environment도 같은 길로 고른 프로필에 저장한다(`PreviewProfileEdits::SetRig`, Strata 48.4절 4).
   - 쓸 수 있는 사용자 층이 없으면 콤보·단추와 행이 꺼진다.
6. **적용.** 고른 프로필은 열린 모든 미리보기에 적용된다. `EditorPreviewScene::FollowSettings`가 설정 문맥의 `OnSynced`를 듣고, 값이 확정될 때마다 고른 프로필을 다시 적용한다. 값을 끄는 동안에는 그 탭의 창만 따라가고, 놓으면 나머지도 바뀐다. 다른 창의 탭이나 Editor Preferences에서 끄는 값은 놓을 때 따라간다.
7. **모듈.** 탭 요소는 `EditorViewport`의 `PreviewSceneSettings`다. 창은 `EditorViewportModuleApi::MakePreviewSceneSettings`로 만든다. 머티리얼 창 등 다른 미리보기도 같은 함수를 쓴다. 설정 화면 모듈이 없으면 탭은 안내 글을 보인다.
8. **프로필 행.** 대리 객체의 `value.profiles[n].{필드}` 경로 행이다. `value`가 `InstancedStruct`라 경로 행이 그 안을 지날 수 있게 넓힌다(MXR18 — RocksStrata 29장 ST6d9).

### 13.8 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX5a | 13.4절. 미리보기와 LOD 메뉴, 정적 메시 고정 LOD(MXR17) | 없음 |
| MX5d | 13.7절. Preview Scene Settings 탭 | 없음 |
| MX5r | 13.3절. 렌더러(49장 SP-RN2d) | 렌더 묶음 575 push |
| MX5b | 13.5절. 섹션 고르기·강조·격리 | MX5a, MX5r |
| MX5c | 13.6절. 섹션 메뉴와 만들기 패널 | MX5b |

### 13.9 시험

- **MX5a:** 정적 메시 고정 LOD(LOD 수로 자르기, 키의 번호, 기다리던 중 바꾸기, 범위를 벗어난 번호의 실패), 창 상태 규칙(자동·번호·사라진 LOD), 다른 편집기 미리보기에는 LOD 단추가 없음, LOD 콤보 둘이 함께 바뀜, 재료가 없을 때 안내 글, 창을 닫으면 World가 남지 않음. 엔진 콘텐츠에는 스킨 메시가 없다. 그래서 self-test는 버려도 되는 프로젝트에 작은 glTF(뼈 둘, 섹션 둘인 기둥)를 써서 임포트하고, 그 창(`SkeletalMeshPreview.ppm`·`SkeletalMeshPreviewTop.ppm`)과 펼친 LOD 메뉴(`…PreviewLodMenu.ppm`)를 캡처해 그림을 직접 본다.
- **MX5r:** 섹션 여럿인 정적·skinned 메시에서 칸마다 섹션 번호, 마스크 섹션의 구멍 너머 섹션, 편집 요소 칸, 숨긴 섹션이 어느 pass에도 없음, 외곽선이 고른 섹션만, 프리미티브를 다시 만들어도 이어짐, 옛 형식 거부.
- **MX5b:** 13.1절 1의 묶임을 갈래마다, 그리는 LOD가 바뀌면 섹션 값이 풀림, 체크와 창 상태가 서로 맞춰짐, 문서를 고치지 않음, 다른 LOD 섹션 체크, 섹션 수가 준 뒤 비우기. 클릭은 다시 싣기, 새 클릭이 앞 답을 버림, 거부, 잃음, 장면 바꿈, 막는 도구, 둘레 칸, 빈 곳, 앞 LOD의 답, 정적 메시 창을 본다. F는 섹션마다 경계와 경계를 모를 때를 본다. self-test는 스킨 메시 창의 viewport 가운데를 실제로 클릭해 강조(`SkeletalMeshSectionHighlight.ppm`), F(`…SectionFocus.ppm`), 격리(`…SectionIsolate.ppm`)를 캡처한다.
- **MX5c:** 켜짐 조건마다, 메뉴가 열린 동안 문서가 바뀔 때, 만들기·LOD 만들기의 값과 실행 취소 하나, 실패하면 메시 그대로, 대상 천을 바꾸면 대상 LOD를 비움, LOD 항목의 값과 실행 취소 하나, 왼쪽 클릭과 빈 곳은 열지 않음, 창을 놓으면 메뉴도 닫힘. self-test는 viewport 가운데를 오른쪽 클릭하고 만들기 하위 메뉴를 펼쳐 캡처한다(`SkeletalMeshSectionMenu.ppm`).
- **MX5d:** 고친 값이 열린 미리보기 둘에 적용됨, 끄는 동안에는 자기 창만(탭 둘을 열어도), 행이 선언 순서, 사용자 층에 저장되고 새 세션이 다시 읽음, 더하기·복제·지우기·고르기의 값·이름·실행 취소 하나씩, 묻는 사이 목록이 바뀌면 지우지 않음, 프로필 하나면 Remove가 꺼짐, 목록이 비었을 때 Add만 켜짐, 쓸 층이 없으면 꺼짐, 바깥에서 설정을 바꾸면 콤보와 행이 따라감. self-test는 스킨 메시 창에서 탭을 열어 캡처한다(`PreviewSceneSettings.ppm`).

### 13.10 UE와 다른 점

1. 만들기 두 경로가 실행 취소된다. UE는 `Modify`만 하고 Transaction이 없다(1.4절 2).
2. 실패한 만들기는 섹션을 끈 채 남기지 않는다(3.2절 9).
3. 클릭 결과가 몇 프레임 뒤에 온다(Renderer 49장). UE는 누르는 순간 강조를 지우고 다시 고르지만, 여기서는 답이 온 뒤 한 번에 바뀐다.
4. 다른 LOD의 섹션을 강조하면 미리보기 LOD가 따라간다(13.5절 2).
5. 고른 프로필은 열린 모든 미리보기가 함께 쓴다(13.7절 6). UE는 장면마다 번호를 따로 두고, 다른 창은 다시 열거나 프로필 이름이 바뀔 때 따라온다.
6. 엔진 기본 프로필 표시(" (Engine Default)")와 "Reset Profile", 팀과 나누는 프로필(" (Shared)")은 없다. 기본값으로 되돌리기는 Editor Preferences의 Asset Preview 절에 있다.
7. viewport에서 섹션을 누르면 슬롯 강조가 풀린다(13.5절 1). UE는 섹션 강조와 슬롯 강조가 함께 남는다.
8. Minimum LOD 아래 LOD의 섹션 체크는 꺼진다(13.5절 2). UE는 켜 두지만 그리는 LOD의 같은 번호 섹션을 강조한다.
9. 원본이 없는 LOD(가져오기에 실패한 LOD)는 쿠킹이 빼고 뒤의 LOD를 당긴다. 그런 메시는 미리보기의 LOD 번호가 Details와 어긋난다. 원본을 채우거나 LOD를 지우면 맞는다.
