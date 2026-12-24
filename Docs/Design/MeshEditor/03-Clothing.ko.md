# 메시 편집기(MeshEditor) 설계

## 3. 천 패널(천 시뮬레이션 CX9d)

천 시뮬레이션 15장 CX9d(요청 CXR4)의 세부다. 데이터 표현(`ClothingData`·`ClothingLod`·`ClothSimMesh`·`ClothWeightMap`·`SkeletalMeshClothBinding`)과 검증은 [천 시뮬레이션](../ClothSimulation/README.ko.md) 2장·7.7절이 정한다. 이 장은 편집 연산과 화면을 정한다. 결정은 모두 권장안이다.

### 3.1 결정

- **MXC1 천 편집 함수 층.** 편집 연산은 UI 없는 함수로 `MeshTools`(Developer — 에디터 전용)에 둔다: `MeshTools/Clothing/ClothingEditing.h`·`ClothPaintOps.h`.
  - UI(MXC4–MXC12)는 이 함수를 편집 명령 안에서 부른다.
  - 함수는 메시 객체를 받아 고치고, 실패하면 메시를 그대로 둔다(성공 아니면 변화 없음).
  - 오류는 `Result`와 `MeshDiagnostic`(천 검증과 같은 issue 체계)이다.
- **MXC2 섹션에서 천 만들기 `CreateClothFromSection`**(UE `CreateFromSkeletalMesh`·`ImportToLodInternal` — 1.6절):
  1. 인자: 메시, 메시 LOD, 섹션, 설정 `ClothFromSectionSettings{name, removeFromMesh, physicsAsset}`(UE `FSkeletalMeshClothBuildParams`의 Basic·Collision 칸).
  2. 그 LOD의 빌드 입력은 쿠킹과 같이 고른다(5.2절 — 생성 LOD는 baked가 있으면 baked, 없으면 축소 없이 원본). 원본이 없는 LOD(`hasSource` 거짓 — 쿠킹도 빼는 LOD)면 실패다.
  3. 그 LOD를 쿠킹과 같은 입력으로 빌드한다(`BuildSkinnedMeshLod` — source·baked 고르기도 쿠킹과 같다). 단 가중치는 메시 설정과 상관없이 고정밀(`useHighPrecisionSkinWeights` 참 — 합 65535)로 빌드한다. UE가 양자화 전 16비트 가중치를 쓰기 때문이다. 섹션 k는 빌드 결과 섹션 k의 연속 정점 범위다(MeshAnimationAssets 6.5절 18).
  4. 이미 그 섹션에 바인딩이 있으면 실패다(UE `HasClothingData`).
  5. 용접·정점 값·index·넓이 0 삼각형 거부는 1.6절 3·6 그대로다. 문턱은 UE 값(위치 거리² ≤ 1e-16, 외적 길이² ≤ 1e-8)이다. 법선은 빌드 결과 법선이다.
  6. 영향: 정점의 영향 칸을 앞에서부터 가중치가 0이 아닌 동안 돈다. 영향 본은 빌드 bone map → 메시 본 → 이름이다. 이름을 `usedBoneNames`에 중복 없이 더한 번호와 가중치(빌드 가중치 / 65535)를 쓴다. 남은 칸은 `(ClothUnusedBoneSlot, 0)`이다(천 2.8절 정규화). `maxBoneWeights`는 섹션 정점의 최대 영향 수다.
  7. 대상 LOD의 활성 본으로 올라가기(UE 부모 사슬)는 Rocks 필요 본이 메시 본 전체라(6.5절 11) 지금은 하지 않는다. LOD 본 빼기가 생기면 UE처럼 부모로 올라간다.
  8. 칠한 map에 MaxDistance 하나(값 0 — 모두 고정, `enabled` 참)를 둔다. 설정은 기본값(`ClothConfig`·`ClothSharedConfig`)이다. 공유 설정은 메시에 이미 천이 있으면 첫 천의 값을 복사한다(CX9b 규칙 — 메시 안 공유 설정은 하나다).
  9. 이름: UE `SanitizeObjectName`과 같은 정리 → 메시 안 고유화다(앞뒤 공백 자르기는 이름 바꾸기만 — UE와 같음, None 거부 — 5.4절 8). 고유화는 결정적으로 한다: 이름이 겹치면 `_1`, `_2`, … 중 가장 작은 빈 접미를 붙인다. 비교는 `ValidateClothingSet`과 같은 Name 비교다. 이름 바꾸기(MXC3)도 같은 규칙이다.
  10. `lodMap`은 메시 LOD 수 길이로 모두 `ClothNoLod`다(묶지 않는다 — UE와 같이 Apply가 따로다). `usedBoneIndices`는 본 이름으로 다시 찾는다(공용 `ResolveClothUsedBones` — UE `RefreshBoneMapping`, 없는 본은 0). `referenceBoneIndex`는 0이고, 묶을 때 계산한다(MXC3 `BindCloth`).
  11. `removeFromMesh`면 그 섹션을 그리기에서 뺀다(UE `RemoveMeshSection` = 섹션 사용자 자료 `bDisabled`). 자리는 MXC15다.
  12. 시뮬레이션 정점 예산(UE 에디터 ini `[ClothSettings] LODVertexBudget`)을 넘으면 Warning만 한다. Rocks는 에디터 설정 `ClothEditSettings`다(5.4절 10·15.4절 3).
- **MXC3 나머지 연산과 Transaction 제목.** UE 글이 있으면 그대로 쓴다. "Rocks"라고 적은 것은 UE가 Transaction 없이 고치는 동작에 Rocks가 붙인 제목이다(3.2절 4).

  | 함수 | UE | Transaction 제목 |
  |---|---|---|
  | `CreateClothFromSection` | `CreateFromSkeletalMesh` | Create Clothing Data from Section(Rocks — 메뉴 글) |
  | `CreateClothLodFromSection` | `ImportLodToClothing` | Create Clothing LOD from Section(Rocks — 메뉴 글) |
  | `BindCloth`(메시 LOD, 섹션, 천, 천 LOD) | `BindToSkeletalMesh` | Persona editor: Section cloth changed(Details 콤보), Assign Section Cloth(viewport Apply) |
  | `UnbindCloth`(메시 LOD, 섹션) | `UnbindFromSkeletalMesh` | 콤보는 위와 같음, Remove Cloth from Section(viewport Remove) |
  | `DeleteCloth` | 천 지우기(바인딩을 끊고 뒤 천의 `dataIndex`를 당긴다) | Delete Clothing Data. |
  | `RenameCloth` | 칸 안 이름 바꾸기(MXC2 9 규칙) | Rename Clothing Data. |
  | `DeleteLastClothLod` | 마지막 LOD 지우기(그 LOD를 가리키는 `lodMap`·바인딩도 지움). LOD가 하나뿐이면 실패 | Delete the last Clothing Data LOD. |
  | `CopyClothFrom`(다른 메시의 천) | Add Clothing(`CreateFromSourceAsset`) | Creating clothing asset from another asset. |
  | `RebuildClothMasks` | Rebuild Asset Parameter Masks — LOD n 마스크를 LOD n+1 정점으로 옮겨 차례로 덮어씀(`FVertexParameterMapper`, LOD 둘 이상, MX7) | Rebuild Asset Parameter Masks(Rocks — 메뉴 글) |
  | `AddClothMask` | 새 마스크(이름 "New Mask", 대상 None, 값 0) | Add a Mask(Rocks — 버튼 도움말) |
  | `DeleteClothMask` | 마스크 지우기 | Delete clothing parameter mask.(Rocks — 메뉴 도움말) |
  | `RenameClothMask` | 칸 안 이름 바꾸기 | Rename Mask(Rocks) |
  | `SetClothMaskTarget` | 대상 고르기 — None이면 그 마스크를 끔 | Set clothing parameter mask target.(Rocks — 메뉴 도움말) |
  | `SetClothMaskEnabled` | 켜기 — 켜면 같은 대상의 다른 마스크를 끔 | Enable Mask(Rocks) |
  | `CopyClothMask`(다른 마스크에서) | Copy From Mask | Copy Mask.(UE `SClothAssetSelector.cpp` 692행) |
  | `CopyClothMaskFromVertexColor`(채널 R·G·B·A 기본 R, 배율 기본 1) | Copy From Vertex Color — 값 = 채널 / 255 × 배율 | Copy From Vertex Color(Rocks — 메뉴 글) |
  | 칠하기 한 획 | `FClothPaintTool_*` | Painting Cloth Property Values |
  | Gradient 적용 | `ApplyGradient` | Apply gradient |
  | `SmoothClothMask`(전체) | Smooth Mesh 버튼 | Smooth Mesh(Rocks — 버튼 글) |

  - `BindCloth` 규칙(UE `BindToSkeletalMesh`):
    - 천 LOD가 있어야 한다(없으면 UE 알림 `Error_NoClothingLod`).
    - 그 천 LOD가 `lodMap`의 어느 칸에든(이 메시 LOD 포함) 있으면 실패다. 알림 "Failed to bind clothing asset {0} LOD{1} as LOD{2} is already mapped to mesh LOD{3}."(UE 글).
    - `lodMap[메시 LOD]`가 다른 천 LOD를 가리키면 알림 없이 실패한다(UE와 같음).
    - 성공하면 `lodMap[메시 LOD] = 천 LOD`, 섹션 바인딩을 더하고 기준 본을 다시 계산한다(공용 `ClothReferenceBone` — UE `CalculateReferenceBoneIndex`, 모든 LOD 가중 본의 가장 깊은 공통 조상).
    - 렌더 매핑(UE `MeshToMeshData`)은 Rocks에서 쿠킹이 만든다(천 시뮬레이션 7장)라 여기서 하지 않는다.
  - 실패 알림은 UE가 알림을 띄우는 경우에만 UE 글 그대로 Warning 알림으로 띄운다(Strata 27장 알림).
  - `CreateClothLodFromSection`(UE 1.4절 2.4):
    - 인자: 대상 천, 대상 LOD(끝이면 더하기, 아니면 바꾸기), Remap Parameters, Remove From Mesh(UE 하위 설정 판도 보인다).
    - Remap이면 마스크를 옮겨 온다. 원본은 대상 LOD가 0보다 크면 앞 LOD(대상 LOD − 1)이고, 0이면 바꾸기 전 LOD0이다. 옮기기는 UE `FVertexParameterMapper`(MX7)다.
    - Remap이 아니면 새 LOD는 MaxDistance 하나(값 0)로 시작한다. 바꾸기에서 옛 마스크를 남기는 UE 동작은 정점 수가 달라 검증을 통과하지 못하므로 따르지 않는다(3.2절 5).
    - 바인딩·`lodMap`은 바꾸지 않는다. UE 메뉴 경로의 remap 때 다시 묶기(1.4절 2.4)는 렌더 매핑을 다시 계산하려는 것이라, 매핑을 쿠킹이 만드는 Rocks에서는 할 일이 없다. 바꾸기는 LOD 설정(`useMultipleInfluences` 등)을 그대로 두고 시뮬레이션 메시·마스크만 새로 한다. 세부는 5장.
  - `ClothSimMesh::colors`: Copy From Vertex Color에 필요한 시뮬레이션 정점 색이다(UE `FClothPhysicalMeshData::VertexColors`).
    - 형식은 정점마다 byte RGBA(`Array<Color>` — UE `FColor`)다.
    - EditorOnly다(`#if ROCKS_WITH_EDITOR_DATA` — 실행 중에는 쓰지 않는다. UE도 편집에서만 읽음). 쿠킹 결과에 들어가지 않으므로 쿠킹 형식은 바뀌지 않는다. stable ID는 등록한다.
    - 섹션에서 만들기는 빌드 정점 색(선형 float)을 쿠킹 패킹과 같은 8비트 sRGB로 바꿔 옮긴다(UE `FSoftSkinVertex::Color` = 렌더 정점 색 byte와 같은 값).
    - 천 시뮬레이션 2장 개정과 UnrealExchange UX10b 개정(`VertexColors` 읽기)을 MX7이 같이 한다.
- **MXC4 Details 섹션 Clothing 콤보**(UE 1.3절 2). 스킨 메시 Asset Details의 섹션 행(MXD8 사용자 정의 행)에 콤보를 둔다.
  - 항목: "None"과 천마다·천 LOD마다 "{이름} - LOD{번호}". 열 때마다 다시 만든다. 지금 값은 그 섹션 바인딩이다.
  - 고르면 Transaction 하나로 `UnbindCloth` 뒤 `BindCloth`(None이면 `UnbindCloth`만)다.
  - 묶지 못하면 UE와 같이 Transaction은 남기고(끊은 상태) 콤보는 "None"이다. 알림은 `BindCloth` 규칙대로다.
  - viewport 없이 동작한다(MX4).
- **MXC5 viewport 섹션 메뉴**(UE 1.4절). 섹션을 클릭으로 고르고(MXD9) 오른쪽 클릭하면 열린다(MX5). 묶음과 순서는 UE 그대로다.
  - Asset 묶음: 정보 줄 "LOD{n} - Section {k}".
  - Clothing 묶음(항목은 늘 보이고 조건이 안 맞으면 흐림):
    - Apply Clothing Data...: 하위 메뉴 "Available Assets", "{이름} - LOD{번호}". 섹션에 바인딩이 없고 천이 있을 때 켜짐.
    - Remove Clothing Data: 섹션에 바인딩이 있을 때 켜짐.
    - Create Clothing Data from Section: 섹션에 바인딩이 없을 때 켜짐. 설정 판(Asset Name·Remove From Mesh·Physics Asset 고르기 — 기본값은 UE `SCreateClothingSettingsPanel`·`FSkeletalMeshClothBuildParams` 생성자 값을 MX5 세부에서 코드로 옮긴다)과 Create 버튼.
    - Create Clothing LOD from Section: 섹션에 바인딩이 없고 천이 있을 때 켜짐. 대상 천·대상 LOD·Remap Parameters·Remove From Mesh 칸.
  - LOD 묶음: "Generate section {k} up to LOD {n}"(늘 켜짐 — Details의 Generate Up To와 같은 값).
- **MXC6 Clothing 탭**(UE 1.5절 2). 탭 이름 "Clothing", 탭 id `ClothPainting`, 도움말 "Tab for Painting Cloth properties"다. 처음 열면 떠 있는 패널 창이다(MXD4). 위에서 아래로:
  1. 천 선택기 "Clothing Data":
     - 천 목록(이름 칸 안 편집 — `RenameCloth`). 행 문맥 메뉴 Actions: Delete, Delete LOD{n}(천 LOD가 둘 이상일 때만), Rebuild Asset Parameter Masks. 고르면 그 천이 탭의 대상이다.
     - "Add Clothing"(다른 메시의 천 복사 — `CopyClothFrom`)은 15.4절이다. "Export To {0}"는 Rocks에 다른 천 에셋 종류가 없어 보이지 않는다(UE도 등록된 내보내기 종류만 보인다).
     - LOD 버튼 "LOD{n}"(천이 없으면 "Select an asset...").
     - Masks: 열 Name(칸 안 편집)·Target, 켜기 체크, "Add a Mask" 버튼, 비면 "No masks available". 행 문맥 메뉴: Set Target(묶음 머리 "Targets" — Rocks `ClothWeightTarget` 이름), Delete, Copy From Mask, Copy From Vertex Color(MX7 — 채널·배율 칸).
     - Mesh Proxy Deformer: Use Multiple Influences·Search Radius·Smooth Transition(`ClothingLod::useMultipleInfluences`·`skinningKernelRadius`·`smoothTransition`).
  2. 천 객체 Details: 고른 천 전체(`config`·`sharedConfig` — CX9a 메타데이터, CX9b 퍼뜨리기, `physicsAsset` 등). 고른 천이 없으면 흐린 기본값이다.
  3. 칠하기 설정(MXC10의 보기 설정 + 브러시 공통 + 고른 도구 설정): 칠하기 모드일 때만 붙는다(MX6).
  - 칸들은 Inspector 보기(struct 값 대상)다. 목록은 ToolElements 목록이다.
- **MXC7 칠하기 모드.** 툴바 `SkeletalMesh` 묶음의 토글이다(MX6). 글은 꺼짐 "Activate Cloth Paint"·켜짐 "Deactivate Cloth Paint"이고 도움말도 UE 글(1.2절 3)이다.
  - 켜면 Clothing 탭을 열고(없으면 만들고 앞으로) 칠하기 모드다. 고른 천이 묶인 렌더 섹션을 숨기고 천 시뮬레이션을 끄며 미리보기 컴포넌트를 기준 pose에 둔다(UE 1.5절 6).
  - H를 누르고 있는 동안은 시뮬레이션한다. J를 누르고 있는 동안은 가려진 정점도 보인다(UE와 같음).
  - 고른 천·LOD·마스크가 칠하기 대상이다. 셋 중 하나라도 없으면 brush를 그리지 않고 클릭은 아무것도 하지 않는다.
  - 끄면 선택 모드로 돌아가고 섹션 숨기기를 풀고 시뮬레이션 미리보기를 다시 켠다.
- **MXC8 picking.** viewport 화면 점에서 ray를 만들고(EditorViewport 카메라) 고른 천 LOD 시뮬레이션 메시 삼각형과 가장 가까운 교점을 찾는다. 정점 위치는 미리보기 컴포넌트 본 변환으로 skin한 위치다(UE `FClothMeshPaintAdapter`). 앞뒤를 가리지 않는다. Ignore Back-Facing은 브러시 안 정점을 고를 때만 쓴다(14.3절 1·2). 교점이 없으면 brush를 그리지 않는다.
- **MXC9 도구**(UE `ClothPaintTools.cpp` — 1.5절 4·5). 도구는 Brush·Gradient·Smooth·Fill이고 고르기는 Clothing 탭 칠하기 설정의 도구 콤보다. 설정 이름·기본값·범위·메타데이터는 UE 그대로다.
  - 브러시 공통: Radius 128·Strength 0.5·Falloff 0.5·Enable Brush Flow 참·Ignore Back-Facing **거짓**(천 칠하기가 덮어쓴 UE 값). 영향 정점은 교점에서 반경 안 정점이고, 세기는 UE MeshPaint 감쇠 식이다.
  - Brush: Paint Value(기본 100) 쪽으로 옮긴다. Flow면 누르고 있는 동안 프레임마다 적용한다.
  - Gradient: 시작 0·끝 100. Ctrl을 누르지 않은 동안은 시작 집합, 누르고 있는 동안은 끝 집합을 고른다. Use Regular Brush가 거짓이면 가장 가까운 정점 하나, 참이면 브러시 안 정점 전부다. 지우기 동작으로 집합에서 뺀다. Enter("Apply gradient")로 적용한다. 값 = `LerpStable(start, end, d시작² / (d시작² + d끝²))`(거리 제곱 비 — 1.5절 5).
  - Smooth: Strength(기본 0.2) 비율로 이웃 평균 쪽으로 옮긴다. "Smooth Mesh" 버튼은 고른 마스크 전체에 한 번 적용한다.
  - Fill: Threshold(기본 0)·Fill Value(기본 100). 누른 정점에서 변으로 이어진 정점 중 값 차이 ≤ Threshold인 것을 Fill Value로 채운다.
  - 식은 [14장](14-MX6ClothPaint.ko.md)이다. UE 함수(`FClothPaintTool_*::PaintAction`·`ApplyGradient`·`SmoothVertices`)를 옮겨 `ClothPaintOps`(MXC1)에 둔다. 칠하기 연산은 값 배열과 시뮬레이션 메시 위상을 받는 순수 함수라 화면 없이 시험한다.
  - 한 획(누름부터 뗌까지, Fill은 클릭 한 번)이 Transaction 하나다. Gradient는 Enter 한 번이 Transaction 하나다.
- **MXC10 칠한 값 보기**(UE `UClothPainterSettings` — 1.5절 3·6).
  - 칠하기 모드에서 시뮬레이션 메시를 값 색으로 그린다. 값 = 0이면 magenta, 아니면 흰색 × (값을 `[ViewMin, ViewMax]`로 정규화한 것)이다. Auto View Range면 마스크의 최소·최대다. ViewMin은 1e-8 이상으로 자른다.
  - 기본값: ViewMin 0·ViewMax 100(범위 0–100000), Opacity 1. 고급 칸 Flip Normal·Cull Backface·Opacity(0–1)다.
  - 면과 와이어프레임 두 패스이고 앞 깊이 그룹(UE `SDPG_Foreground` — 장면 위에 그림)이다. Opacity가 1이면 불투명이다.
  - 마우스 아래 정점 값 글 "Cloth Value: {0}"(소수 셋째 자리, 없으면 "N/A")과 브러시 원(교점 중심, 법선 방향 원)을 그린다.
  - 보기·브러시 설정은 프로젝트별 사용자 설정이다(UE `config = EditorPerProjectUserSettings` — Strata 31장 설정 자리).
- **MXC11 정점 색 디버그 메시.** 값 색 메시는 World 디버그 그리기(`DrawDebugMesh` — Renderer 39.5d절 RS13d1)로 그린다. 지금 함수는 단색이라 판을 더한다(MXR2 — 렌더 세션과 정한다):
  - 정점별 색(`Span<const Color> vertexColors` — 길이 = 정점 수, unlit, 반투명은 색 알파).
  - 와이어프레임 겹쳐 그리기, 앞 깊이 그룹(장면 깊이 무시), 뒷면 처리 고르기(Cull Backface·Flip Normal).
  - 미리보기 World에 `LineBatchSubsystem`을 둔다.
  - 미리보기 `SkeletalMeshComponent`의 섹션 숨기기(UE `ShowMaterialSection` 계열)도 같은 요청에 넣는다(MXC7).
- **MXC12 시뮬레이션 미리보기.** 칠하기를 끈 동안 미리보기 World를 Tick해 미리보기 `SkeletalMeshComponent`의 천을 시뮬레이션한다(UE Persona와 같음). viewport가 화면에 있고 Realtime일 때만 돈다. UE는 viewport가 보이는지(0.25초 안에 그렸는지)만 보고 Realtime은 보지 않는다. Realtime을 끄면 멈추는 것은 Rocks의 선택이다. 천 설정·마스크를 고치면 그 천의 시뮬레이션 자료를 다시 만든다(UE `ClothConfigUpdated`·컴포넌트 다시 등록 — 천 시뮬레이션 15.3절 "실행 중 천 갱신"이 범위 밖으로 둔 일을 여기서 정한다). 강체 step은 하지 않는다(PMD16). 세부는 [15.5절](15-MX7ClothPreview.ko.md)이다.
- **MXC13 CX9b 퍼뜨리기와의 관계.** 천 설정 칸 고치기는 `SkeletalMesh::AfterEdit`의 공유 설정 퍼뜨리기를 그대로 탄다(편집 명령 경로 — MXD10). Clothing 탭의 천 Details는 고른 천 하나를 보이지만 공유 설정 칸을 고치면 모든 천에 퍼진다(UE와 같음).
- **MXC14 검증.** 연산 뒤 메시는 천 검증(`ValidateSkeletalMeshClothing`)을 통과해야 한다. 함수 시험이 연산마다 확인한다. UI는 검증 실패를 만들 수 없게 막는다(흐림·알림).
- **MXC15 섹션 그리기 빼기(`disabled`).** UE 섹션 사용자 자료 `bDisabled`의 Rocks 자리다.
  - 저장: 스킨 메시 `sectionInfo` 항목의 `MeshSectionInfo`에 `disabled`(기본 거짓)를 더한다. 정적 메시는 UE에도 없으므로 정적 메시 Details에서는 숨긴다(Inspector 클래스 배치). MeshAnimationAssets 개정이다.
  - 쿠킹: 쿠킹 `ChooseSections`가 빌드 입력으로 옮기고, 쿠킹 `MeshRenderSection`에 `disabled`를 더한다. 빌드는 그 섹션 삼각형을 빼지 않는다(UE와 같음 — 천 렌더 매핑과 충돌 데이터는 그대로). 섹션 쿠킹 키(`WriteSectionKey`)와 빌드 버전을 올리고, stable ID를 등록하고, TestContent를 다시 쿠킹한다.
  - 그리기: 렌더러가 `disabled` 섹션을 그리지 않는다(MXR6 — 렌더 세션). 그 전에는 데이터만 있고 섹션이 그려진다.
  - MX3이 저장·쿠킹을 하고, 그리기는 MXR6 뒤 MX5에서 확인한다.

### 3.2 UE와 다른 점

1. **렌더 매핑은 쿠킹에서 만든다.** UE `BindToSkeletalMesh`는 묶을 때 렌더 정점 → 시뮬레이션 삼각형 매핑을 만든다. Rocks는 쿠킹이 만든다(천 시뮬레이션 7장). 미리보기는 MXD7 에디터 빌드가 같은 처리를 부른다.
2. **용접은 같은 결과의 빠른 방법을 써도 된다.** UE는 O(n²) 첫 일치다. Rocks는 결과(대표 정점 = 첫 정점, 번호 순서)가 같으면 공간 해시를 쓸 수 있다. 시험은 UE 방식 결과와 비교한다.
3. **Export To는 보이지 않는다.** 다른 천 에셋 종류가 없다.
4. **모든 천 편집이 undo된다.** UE는 섹션에서 만들기·LOD 만들기·마스크 더하기·켜기·이름 바꾸기·Copy From Vertex Color를 Transaction 없이 고친다(`Modify`만이거나 그것도 없음). Rocks는 모든 고치기가 편집 명령이므로(MXD10) 이 동작에 제목을 붙인다(MXC3 표의 "Rocks").
5. **remap 없는 LOD 바꾸기는 마스크를 새로 시작한다.** UE는 옛 마스크(정점 수가 다름)를 남기고 MaxDistance를 하나 더 붙인다. Rocks 검증은 이를 InvalidSetting으로 거부하므로 MaxDistance 하나로 시작한다.
6. **가중치 0인 영향 칸은 `usedBoneNames`에 이름을 더하지 않는다.** UE는 영향 칸 12개를 모두 돌아 빈 칸의 `BoneMap[0]` 이름도 더한다. Rocks bone map은 섹션별이 아니라 LOD 통합이라 같은 이름을 만들 수 없고, 빈 칸 이름은 시뮬레이션에 쓰이지 않는다. `usedBoneNames`에 덜 쓰인 이름이 빠질 수 있을 뿐 결과 동작은 같다.
7. **이름 고유화가 결정적이다.** UE `MakeUniqueObjectName`은 세션 카운터라 같은 입력에서도 접미가 달라질 수 있다. Rocks는 가장 작은 빈 접미다(MXC2 9).
8. **생성 LOD는 쿠킹이 그리는 메시로 만든다.** UE는 축소한 LOD 모델의 섹션을 쓴다. Rocks는 축소가 아직 없어 쿠킹이 baked 원본이나 축소 없는 원본을 그리므로, 천도 그 메시로 만든다(MXC2 2 — 그리는 것과 천이 맞는다). 원본이 없는 LOD는 만들 수 없다. 축소가 생기면 다시 정한다.
9. **실패한 만들기는 아무것도 남기지 않는다.** UE 메뉴 경로는 가져오기 전에 섹션을 끄므로 실패해도 섹션이 꺼진 채 남는다. Rocks 함수는 실패하면 메시를 그대로 둔다(5.3절).
10. **마스크 이름 바꾸기는 자르지 않고 빈 이름과 "None"을 거부한다.** UE는 자르고 빈 이름(None)도 받는다(`SClothAssetSelector.cpp` 545–549행). Rocks는 마스크 이름을 목록 표시에 쓰므로 빈 이름을 막는다. "None"도 Name None이 되어 같다.
11. **만들기 이름에 "None"을 쓸 수 없다.** Name None이 되어 천 검증(`ClothName`)에 걸린다. UE는 이 경우를 막지 않는다.
