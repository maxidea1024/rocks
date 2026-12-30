# 메시 편집기(MeshEditor) 설계

## 1. UE 5.8 구성

이 장은 사실만 적는다. 결정은 2장·3장이다. 이름(탭 id·명령·문구)은 UE 그대로 옮겨 적는다. Rocks 이름은 2장·3장이 정한다.

### 1.1 정적 메시 편집기(`ED/StaticMeshEditor`)

1. **툴킷 이름**: `GetToolkitFName` "StaticMeshEditor", `GetBaseToolkitName` "StaticMesh Editor"(`StaticMeshEditor.cpp` 1095행).
2. **배치 `Standalone_StaticMeshEditor_Layout_v6`**(`StaticMeshEditor.cpp` `InitStaticMeshEditor`):
   - 가로 둘. 왼쪽(0.7)은 Viewport(`StaticMeshEditor_Viewport`, 탭 줄 숨김)다.
   - 오른쪽(0.25)은 세로 둘이다. 위(0.7)는 Details(`StaticMeshEditor_Properties`, 앞)·Socket Manager(`StaticMeshEditor_SocketManager`)다. 아래(0.3)는 확장 묶음으로 Socket Manager(열림)·Collision(`StaticMeshEditor_Collision`, 화면 이름 "Convex Decomposition", 닫힘)이다. 다른 모듈이 탭을 더 붙일 수 있다(`OnStaticMeshEditorDockingExtentionTabs`).
   - Preview Scene Settings(`StaticMeshEditor_PreviewScene`)와 Secondary Toolbar(`StaticMeshEditor_SecondaryToolbar`)는 탭 생성기만 있고 기본 배치에 없다(Window 메뉴로 연다).
3. **툴바**(공통 `CommonActions` 뒤):
   - `Mesh` 묶음: Reimport Mesh(+ 펼침: Reimport Mesh·Reimport Mesh With New File·Reimport Mesh + LODs·… With New File), Reimport Mesh With Dialog(+ 같은 펼침).
   - `Command` 묶음: Collision 콤보(메뉴 막대의 Collision 메뉴와 같은 내용), UV 콤보(UV 채널 보기).
4. **Collision 메뉴**(메뉴 막대에서 Asset 뒤): 충돌 만들기 명령(Add Box·Sphere·Capsule Simplified Collision, Add 10DOP-X·Y·Z·18DOP·26DOP Simplified Collision, Auto Convex Collision, Remove Collision, Convert Boxes to Convex)과 고른 충돌의 지우기·복제·복사·붙여넣기다. 순서는 [16.4절](16-MX8StaticMesh.ko.md)이다. Asset 메뉴 `AssetEditorActions`에는 Find Source, Additional Data, Bake Out Materials가 있다.
5. **보기 토글**(viewport Show 메뉴): Wireframe, Vert Colors, Grid, Bounds, Simple Collision, Complex Collision, Sockets, Normals, Tangents, Binormals, Vertices, Show Pivot, UV, Additional Data, Nanite Fallback, Visualize Distance Field, Ray Tracing Fallback, Physical Material Masks. Reset Camera.

### 1.2 스킨 메시 편집기(`ED/SkeletalMeshEditor`)

1. **툴킷 이름**: `GetToolkitFName`·`GetBaseToolkitName` 모두 "SkeletalMeshEditor"(`SkeletalMeshEditor.cpp` 368행 — 띄어쓰기 없음).
2. **배치 `Standalone_SkeletalMeshEditor_Layout_v5`**(`SkeletalMeshEditorMode.cpp`):
   - 가로 셋이다.
   - 왼쪽(0.2): Toolbox(`FPersonaTabs::ToolboxID`, 탭 줄 숨김 — 모델링 도구 모드).
   - 가운데(0.6, 세로): Viewport(`Viewport`, 0.65, 탭 줄 숨김), 아래 Find/Replace(`FindReplaceTab`, 닫힘).
   - 오른쪽(0.2, 세로 둘):
     - 위(0.5): Skeleton(`SkeletonTreeView`, 앞)·Morph Target Previewer(`MorphTargetsTab`)·Anim Curves(`AnimCurveMetadataEditorTab`).
     - 아래(0.5): Asset Details(`AnimAssetPropertiesTab`, 앞)·Details(`DetailsTab` — 고른 본·소켓 등)·Preview Scene Settings(`AdvancedPreviewTab`).
   - 배치에 없는 탭 생성기: Mesh Controller Mapping(`MeshControllerMapping`).
   - 다른 모듈이 탭 생성기를 더한다. ClothPainter는 `SkeletalMeshEditorMode`에 Clothing 탭 생성기(`ClothPainting`, 표시 이름 "Clothing", 도움말 "Tab for Painting Cloth properties")를 붙이고 기본 배치에는 넣지 않는다(1.5절 1).
3. **툴바**(공통 `CommonActions` 뒤):
   - `Mesh` 묶음(`SkeletalMeshEditor.cpp` 658행): Reimport Mesh(+ 펼침), Reimport Mesh With Dialog(+ 펼침). 펼침에는 Reimport Mesh·Reimport Mesh With New File·Reimport Mesh + LODs·… With New File와 하위 메뉴 "Reimport Content"(Geometry·Skinning And Weights)가 있다. 원본 파일이 여럿이면 원본마다 하위 메뉴가 생긴다(533–600행).
   - `SkeletalMesh` 묶음: ClothPainter가 천 칠하기 토글을 더한다(`ClothPaintingModule.cpp` 146행). 글은 상태에 따라 바뀐다(163–181행).
     - 꺼짐: "Activate Cloth Paint" — 도움말 "Activate the cloth paint tool, and open the Clothing window to allow selection of the clothing assets and of their paint targets."
     - 켜짐: "Deactivate Cloth Paint" — 도움말 "Deactivate the cloth paint tool, and go back to the current selection mode."
     - 명령 등록 글(`TogglePaintMode` "Enable Cloth Paint")은 화면에 나오지 않는다.
   - `Persona` 묶음(`AddCommonToolbarExtensions`): 에셋 가족 바로가기 줄(Skeleton·Skeletal Mesh·Animation·Physics 등)이 오른쪽에 붙는다.
4. **명령**(`SkeletalMeshEditorCommands.cpp`): Reimport Mesh·Reimport Mesh With New File·Reimport Mesh + LODs·… With New File·Reimport Mesh With Dialog, Bake Out Materials(Asset 메뉴), Reset Bone Transforms(Ctrl+I)·Reset All Bones Transforms.
5. **편집 대상**: 미리보기 메시(`GetPersonaToolkit()->GetPreviewMesh()`)를 직접 고친다. 바뀐 뒤 `FScopedSkeletalMeshPostEditChange`가 렌더 데이터를 다시 짓는다. 예외로 LOD 설정에는 Apply Changes 단계가 있다(212행 `IsApplyNeeded` — LOD 수·축소 설정을 모아 한 번에 적용).

### 1.3 메시 Details(`ED/Persona/Private/PersonaMeshDetails.cpp`)

1. Asset Details 탭은 스킨 메시 UPROPERTY에 사용자 정의 배치(`FPersonaMeshDetails`)를 더한다. LOD마다 범주가 있고, 그 안 섹션 행마다 머티리얼 슬롯 콤보·그림자·재계산 법선 등과 **Clothing 콤보**가 있다.
2. **섹션 Clothing 콤보**:
   - 머리 글 "Clothing". 항목은 "None"과 천마다·천 LOD마다 "{0} - LOD{1}"(천 이름·천 LOD 번호)이다(`ClothingAssetEntry_Name`).
   - 고르면 Transaction "Persona editor: Section cloth changed" 하나로 그 섹션의 바인딩을 바꾼다(`OnClothingSelectionChanged` — None이면 끊기, 아니면 기존 바인딩을 끊고 새 천·LOD로 묶기).
   - 묶기에 실패해도 Transaction은 버리지 않는다. 기존 바인딩을 끊은 상태가 남고 콤보만 "None"으로 돌아간다(6914–6944행). 실패 알림은 `BindToSkeletalMesh`가 띄운다. 단 "이 메시 LOD에 이 천이 이미 매핑됨"은 알림 없이 실패한다(`ClothingAsset.cpp` 601–605행).
   - 열 때마다 항목을 다시 만든다(`OnClothingComboBoxOpening` → `RefreshClothingComboBoxes`).
3. **Clothing 범주**(`ClothingCategory`, 우선순위 TypeSpecific): 천 목록(`MeshClothingAssets` — 원소 머리 "Index [ {0} ]")을 보인다.

### 1.4 viewport 섹션 메뉴(`SkeletalMeshEditor.cpp` 1125–1195행)

viewport에서 섹션을 고르고 오른쪽 클릭하면 섹션 메뉴가 열린다. 묶음은 위에서 아래로 셋이다. 항목은 늘 보이고 쓸 수 없으면 흐려진다(`FCanExecuteAction`).

1. **Asset 묶음**: 정보 줄 "LOD{0} - Section {1}".
2. **Clothing 묶음**(이 순서):
   1. **Apply Clothing Data...**(도움말 "Select clothing data to apply to the selected section." — `FillApplyClothingAssetMenu`): 하위 메뉴 묶음 "Available Assets", 천마다·천 LOD마다 "{0} - LOD{1}". 켜짐 조건 `CanApplyClothing`: 섹션에 바인딩이 없고 천이 하나 이상 있다. 적용 Transaction은 "Assign Section Cloth"(`SkeletalMeshClothingSystemUtilities.cpp` 45행)다.
   2. **Remove Clothing Data**(도움말 "Remove the currently assigned clothing data."): 켜짐 조건 `CanRemoveClothing` — 섹션에 바인딩이 있다. Transaction "Remove Cloth from Section"(같은 파일 105행).
   3. **Create Clothing Data from Section**(도움말 "Create a new clothing data using the selected section as a simulation mesh" — `FillCreateClothingMenu`): 켜짐 조건 `CanCreateClothing` — 섹션에 바인딩이 없다. 설정 판(`SCreateClothingSettingsPanel`)이 펼쳐진다. 칸은 `FSkeletalMeshClothBuildParams`(`SkeletalMesh.h` 199행)다.
      - `AssetName`(천 이름 — 객체 이름으로 정리, 겹치면 고유 이름), `LodIndex`·`SourceSection`(고른 섹션), `bRemoveFromMesh`(섹션을 렌더에서 빼기 — 낮은 해상도 메시로 높은 해상도 메시를 움직일 때), `PhysicsAsset`(충돌 — 구·캡슐만).
      - 만들기 경로(`OnCreateClothingAssetMenuItemClicked`)에는 Transaction이 없다(`Modify`만).
   4. **Create Clothing LOD from Section**(도움말 "Create a clothing simulation mesh from the selected section and add it as a LOD to existing clothing data." — `FillCreateClothingLodMenu`): 켜짐 조건 `CanCreateClothingLod` — 섹션에 바인딩이 없고 천이 하나 이상 있다. 칸은 `TargetAsset`·`TargetLod`·`bRemapParameters`다.
      - `ImportLodToClothing`이 섹션으로 천 LOD를 만들어 `TargetLod`에 더하거나 바꾼다.
      - `bRemapParameters`이고 `TargetLod > 0`이면 바꾸기라도 앞 LOD(`TargetLod − 1`)의 마스크를 새 시뮬레이션 메시로 옮긴다(`ClothingAssetFactory.cpp` 290–293행, `ClothingMeshUtils::FVertexParameterMapper`).
      - remap 없이 바꾸면 옛 마스크(정점 수가 다름)가 남고 MaxDistance map이 하나 더 붙는다.
      - 메뉴 경로는 `bRemapParameters`일 때만, 메시 LOD = `TargetLod`에서 그 천에 이미 묶인 섹션과 옛 천 LOD를 기억해 두고 바인딩을 끊었다가 가져온 뒤 같은 섹션·같은 천 LOD로 다시 묶는다(`SkeletalMeshEditor.cpp` 899–932행 — 렌더 매핑 다시 계산용). 원본 섹션은 묶지 않고, remap이 아니면 바인딩을 건드리지 않는다. Transaction은 없다.
      - 하위 설정 판은 AssetName·PhysicsAsset만 숨기고 Remove From Mesh는 보인다(`Persona/Private/SCreateClothingSettingsPanel.cpp` 309–322행). 메뉴 경로는 가져오기 전에 섹션을 끈다(884–891행 — 가져오기가 실패해도 꺼진 채 남는다).
3. **LOD 묶음**: "Generate section {1} up to LOD {0}"(섹션을 낮은 LOD까지 만들기).

### 1.5 Clothing 탭과 칠하기(`ED/ClothPainter`)

1. **모드 전환.** 툴바 토글(1.2절 3)을 켜면 칠하기 편집 모드(`ClothPaintMode` — `FClothingPaintEditMode`)가 켜지고 Clothing 탭을 연다(`GetActiveClothTab`이 `TryInvokeTab`). 탭은 배치에 자리가 없으므로 처음 열면 새 떠 있는 창에 열린다(`TabManager.cpp` 1707–1722행 규칙). 끄면 모드만 끈다.
2. **탭 구성**(`SClothPaintTab`, 위에서 아래로):
   1. **천 선택기**(`SClothAssetSelector` — 펼침 "Clothing Data"): 천 목록.
      - 이름은 칸 안 편집으로 바꾼다. 순서: 앞뒤 공백 자르기 → 객체 이름으로 정리 → 고유화. Transaction "Rename Clothing Data.".
      - 행 문맥 메뉴 Actions: 지우기(Transaction "Delete Clothing Data."), 마지막 LOD 지우기("Delete LOD{0}" — 도움말 "Delete the last Clothing Data LOD.", 천 LOD가 둘 이상일 때만 보인다 — LOD0은 지울 수 없다), "Rebuild Asset Parameter Masks"(`ClothingAssetListCommands.cpp` 21행).
      - "Add Clothing": 다른 에셋에서 천 복사(`CreateFromSourceAsset` — Transaction "Creating clothing asset from another asset.", `SClothAssetSelector.cpp` 1309행). 다른 천 에셋 종류로 내보내기("Export To {0}")도 있다.
      - LOD 고르기 버튼 "LOD{0}"(천이 없으면 "Select an asset...").
      - **Masks**: 열 Name·Target, 켜기 체크(도움말 "Sets whether this mask is enabled and can affect final parameters for its target parameter."), 버튼 "Add a Mask"(이 글은 도움말이다). 마스크가 없으면 "No masks available".
        - 새 마스크: 이름 "New Mask", 대상 None, 값 0(1515행).
        - 마스크 이름은 칸 안 편집이다.
        - 켜기를 켜면 같은 대상의 다른 마스크를 끈다(823–840행). 대상을 None으로 바꾸면 그 마스크도 꺼진다(666–669행).
        - 행 문맥 메뉴: "Set Target" 하위 메뉴(묶음 머리 "Targets" — 대상 고르기, 도움말 "Set clothing parameter mask target."), Delete(도움말 "Delete clothing parameter mask."), Copy From Mask(도움말 "Replace this mask with values from another mask on this cloth"), Copy From Vertex Color(도움말 "Replace this mask with values from vertex color channel on sim mesh").
        - Copy From Vertex Color 인자는 채널(R·G·B·A, 기본 R)과 `ScalingFactor`(기본 1)다. 값 = 채널 / 255 × 배율.
      - LOD 설정 "Mesh Proxy Deformer": Use Multiple Influences, Search Radius, Smooth Transition.
   2. **천 객체 Details**: 고른 천 객체 전체(천 설정 `ClothConfigs`·`PhysicsAsset` 등). 아무 천도 고르지 않았으면 흐린 기본값이다.
   3. **칠하기 설정**(`SClothPaintWidget` — `UClothPainterSettings`와 고른 도구 설정의 Details): 칠하기 모드일 때만 아래에 붙는다.
   - UE Transaction이 없는 동작: 마스크 더하기, 켜기 체크, Copy From Vertex Color, 마스크 이름 바꾸기.
3. **보기 설정**(`UClothPainterSettings`, 범주 View):
   - `ViewMin`(기본 0)·`ViewMax`(기본 100), 범위 0–100000, `bAutoViewRange`면 못 고침. `ViewMin`은 `SMALL_NUMBER` 이상으로 자른다(`ClothPaintSettings.h` 51행). `bAutoViewRange`는 마스크 값의 최소·최대로 자동이다.
   - 고급: `bFlipNormal`, `bCullBackface`, `Opacity`(0–1, 기본 1).
4. **브러시 공통**(`UPaintBrushSettings` — MeshPaint): 표시 이름 Radius(`BrushRadius` 128)·Strength(`BrushStrength` 0.5)·Falloff(`BrushFalloffAmount` 0.5)·"Enable Brush Flow"(`bEnableFlow` 참)·"Ignore Back-Facing"(`bOnlyFrontFacingTriangles`). 마지막은 MeshPaint 기본이 참이지만 `FClothPainter::Init`이 거짓으로 덮어쓴다(`ClothPainter.cpp` 83행). 천 칠하기 기본은 **거짓**이다.
5. **도구**(`ClothPaintTools.cpp`):

   | 도구 | 설정(기본) | 동작 |
   |---|---|---|
   | Brush | `PaintValue`(100 — 범위 0–100000, UI 0–100) | 브러시 세기·감쇠만큼 값 쪽으로 옮긴다 |
   | Gradient | `GradientStartValue` 0·`GradientEndValue` 100, `bUseRegularBrush` | 1.5절 5의 Gradient |
   | Smooth | `Strength` 0.2(0–1) | 브러시 안 정점을 이웃 평균 쪽으로 옮긴다. 전체에 한 번 적용하는 버튼 "Smooth Mesh"가 있다 |
   | Fill | `Threshold` 0·`FillValue` 100 | 누른 정점에서 이어진 정점 중 값 차이가 문턱 안인 것을 채운다 |

   - **Gradient**: Ctrl을 누르지 않은 동안은 시작 집합, **Ctrl을 누르고 있는 동안**은 끝 집합을 고른다. `bUseRegularBrush`가 거짓이면 가장 가까운 정점 하나, 참이면 브러시 안 정점 전부를 고른다. Erase(지우기 동작)로 집합에서 뺀다. Enter(명령 "Apply gradient", Transaction "Apply gradient" — 388행)로 적용한다. 값 = `LerpStable(start, end, d시작² / (d시작² + d끝²))`이다(d = 그 집합까지의 가장 가까운 거리 — 거리 제곱 비).
   - 칠하기 한 획의 Transaction은 "Painting Cloth Property Values"(`ClothPainter.cpp` 119행)다.
6. **그리기**(`DebugSkelMeshComponent.cpp` 1403–1405행, `ClothPainter.cpp`):
   - 칠하기 모드에서 viewport는 고른 천 LOD의 시뮬레이션 메시를 값 색으로 그린다. 값 = 0이면 magenta, 아니면 흰색 × 정규화 값(`[ViewMin, ViewMax]`)이다.
   - 면과 와이어프레임 두 패스이고, 깊이 그룹은 `SDPG_Foreground`, 머티리얼은 ClothMaterial(Opacity 1이면 불투명 변형)이다.
   - 고른 천이 묶인 렌더 섹션을 숨기고 천 시뮬레이션을 끈다(596–601행).
   - 키: **H를 누르고 있는 동안 시뮬레이션**하고, J는 가려진 정점을 보인다(507–508행).
   - 마우스 아래 값 글 "Cloth Value: {0}"(소수 셋째 자리, 정점이 없으면 "N/A")과 브러시 원을 그린다.

### 1.6 섹션에서 천 만들기 알고리즘(`ED/ClothingSystemEditor/Private/ClothingAssetFactory.cpp`)

`CreateFromSkeletalMesh` → `ImportToLodInternal`:

1. 메시·LOD 모델·섹션이 있어야 하고, 섹션이 이미 천에 묶였으면 실패다.
2. 천 객체를 만들고(이름 정리 — `MakeUniqueObjectName`은 세션 카운터 `UpdateSuffixForNextNewObject`라 결정적이지 않다) LOD 하나를 더한다.
3. 섹션 정점(`SoftVertices`)을 위치로 용접한다. 거리² ≤ `SMALL_NUMBER²`(1e-16)면 같은 정점이다(앞에서부터 첫 일치 — O(n²)). 첫 정점이 대표다.
4. 대표 정점마다 위치·법선(`TangentZ`)·정점 색(`FColor`)을 옮긴다. 영향 칸 `MAX_TOTAL_INFLUENCES`(12)개를 **모두** 돈다(432–447행). 칸마다 섹션 `BoneMap[InfluenceBones[i]]`로 메시 본을 찾고(가중치 0인 칸도 — 빈 칸의 `InfluenceBones`는 0이라 `BoneMap[0]`), 대상 LOD의 활성 본이 아니면 부모로 올라간다. 본 이름을 `UsedBoneNames`에 중복 없이 더한 번호와 가중치(양자화 전 16비트 `InfluenceWeights` / `MaxRawBoneWeightFloat` 65535)를 쓴다.
5. 시뮬레이션 메시에 MaxDistance map(0으로 초기화)을 더하고, LOD 칠한 map(`PointWeightMaps`)에도 MaxDistance 하나(값 0 — 모두 고정)를 더한다. `MaxBoneWeights`는 섹션의 최대 영향 수다.
6. index는 섹션 index에서 섹션 첫 정점을 빼고 용접 번호로 바꾼다. 넓이 0 삼각형(외적 길이² ≤ `SMALL_NUMBER`)이 하나라도 있으면 경고 알림을 띄우고 실패한다.
7. 성공하면 `bRemoveFromMesh`면 섹션을 렌더에서 빼고(`RemoveMeshSection` — 섹션 사용자 자료 `bDisabled`), 새 GUID·PhysicsAsset·본 번호 다시 찾기(`RefreshBoneMapping` — `UsedBoneIndices`만, 없는 본은 0)·캐시 무효를 한다. `ReferenceBoneIndex`는 묶을 때(`BindToSkeletalMesh` → `CalculateReferenceBoneIndex`) 계산하므로 만든 직후에는 0이다.
8. 메뉴 쪽(`OnCreateClothingAssetMenuItemClicked`)이 `AddClothingAsset`으로 메시에 넣고 공유 설정을 퍼뜨린다. **섹션에 묶지는 않는다** — 묶기는 Apply(1.4절 2.1)나 Details 콤보(1.3절 2)다.
9. 프로젝트 설정 `ClothSettings.LODVertexBudget`을 넘으면 경고만 한다.
