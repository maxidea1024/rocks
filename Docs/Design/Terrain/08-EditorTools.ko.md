# 지형 — 8. 편집 도구

[목차](README.ko.md)

## 8. 편집 도구

모든 도구는 `TerrainTools`(Developer — 에디터 없이도 도구·시험·명령줄이 쓴다)에 계산과 edit layer 조작(`TerrainEditLayerOps`)을 두고, `TerrainEditor`는 입력·화면·Transaction과 병합 처리 시점(5.4절)을 갖는다. 계산은 정점 격자(지형 local 좌표, 칸 = 1 quad) 위 고른 edit layer 데이터(5.2절)를 읽고 쓴다. 높이 대상의 Smooth·Flatten·Erosion·Hydro Erosion·Ramp는 `bCombinedLayersOperation`(기본 참)이면 아래 layer까지 합성한 높이(`TerrainEditData::ReadCombinedHeights`)를 읽어 계산하고 합성 높이와의 차이만 고른 layer에 쓴다(5.1절 10). 식은 UE 식을 그대로 옮기고, 시험은 같은 입력에서 UE 식으로 옮긴 참조 계산과 비교한다(12장).

### 8.1 붓(TerrainBrush)

UE 붓 집합(`LE/Private/LandscapeEdModeBrushes.cpp:1666–1689`): Circle(Smooth·Linear·Spherical·Tip), Alpha, Pattern, Component, Gizmo, Splines, Dummy.

- **원형 붓.** 전체 반경 R = 현재 도구 모드의 붓 반경(Sculpt `BrushRadius`·Paint `PaintBrushRadius` — UE `GetCurrentToolBrushRadius`) / 지형 XY scale(정점 단위), 안 반경 r = (1 − Falloff)·R, 감쇠 폭 f = Falloff·R(:172–174 — Falloff도 모드마다 따로). 거리 d에서 값: d ≤ r이면 1, d ≥ R이면 0, 그 사이 t = (d − r)/f로
  - Linear 1 − t(:1020)
  - Smooth = smoothstep(1 − t)(:1048)
  - Spherical √(1 − t²)(:1076)
  - Tip 1 − √(1 − (1 − t)²)(:1108).
- **선택 영역 mask.** `bUseSelectedRegion`이면 붓 값에 영역 mask를 곱하고, `bUseNegativeMask`면 1 − mask를 곱한다(:403–415). 영역 값이 하나라도 있을 때만 곱한다(UE `SelectedRegion.Num() > 0`). mask는 `TerrainInfo`의 `TerrainSelection`이 갖는다(7.8.2절).
- **Alpha·Pattern.** 텍스처 channel을 붓 모양(Alpha — 붓 중심에 놓고 회전 가능·`bAlphaBrushAutoRotate`)이나 지형에 tiling한 무늬(Pattern — world-space 설정 포함)로 쓴다. 텍스처는 에디터가 CPU로 읽을 수 있어야 한다(원본 텍스처 데이터 — Rocks 텍스처 에셋의 원본 접근 API).
- **Component 붓**: 포인터 아래 component 전체. **Gizmo 붓**: region gizmo 상자(8.7절). **Splines 붓**: spline 도구의 표시 전용. **Dummy**: 붓 없는 도구.
- 단축키·끌어 크기 바꾸기는 7.1절 5. 크기 UI 상한·clamp 상한은 `TerrainSettings::brushSizeUiMax`·`brushSizeClampMax`(8192·65536)다.

### 8.2 세기 규칙(공통)

- 높이 대상 세기 배율 = 붓 반경·128 / 지형 Z scale("세기 1 = 반구" — `LE/Private/LandscapeEdModeTools.h:1121–1129`), weight 대상 = 255(:1152).
- Sculpt 한 번 적용 세기 = ToolStrength·Pressure·배율·min(dt, 0.1)·3, clay 붓이 아니면 ≥ 1(`LandscapeEdModePaintTools.cpp:673–686`).
- 칠하기의 식과 규칙은 [8.10절](08-PaintTools.ko.md)이 기준이다. 아래 두 줄은 UE의 근거다.
- Paint 세기 = ToolStrength^PaintStrengthGamma(기본 2.2)·Pressure·배율(:102–104·380–382)이고 **dt를 곱하지 않는다**(:386–388 주석). target value를 쓰지 않으면 ≥ 1(:400).
- Paint의 소스 값: `disablePaintingStartupSlowdown`(기본 참)이면 이번 적용의 현재 값이다. 끄면 획 시작 값을 정점 누적 영향 × 0.05만큼 현재 값 쪽으로 옮긴 값이다(:351–377).

### 8.3 Sculpt 도구 모드

자리와 구조, 테이블에 없는 규칙은 [8.9절](08-SculptTools.ko.md)이다.

| 도구 | 규칙(UE 근거) |
| --- | --- |
| Sculpt | 소스는 **이번 적용의 현재 값**(`LandscapeEdModePaintTools.cpp:667` `SourceDataArrayPtr = &Data`)이라 누르고 있으면 계속 쌓인다: 값 = clamp(max(src + round(붓·세기), 현재))(Invert는 min·뺄셈 — :820–827). clay 붓은 적용마다 현재 데이터의 붓 가중 평균 점·평균 법선으로 평면을 잡아 세기만큼 법선 쪽으로 민 뒤, 그 평면에 투영한 높이로 lerp(현재, 투영, 붓)하고 max(Invert는 min)(:692–816) |
| Erase | 고른 edit layer 값을 상대 0(32768)쪽으로 당긴다: 세기 = clamp(붓·ToolStrength·Pressure, 0, 1)(배율·dt 없음), 값 = lerp(현재, 32768, 세기)를 현재가 32768보다 크면 floor, 작으면 ceil(`:508–595`) |
| Smooth | 커널 반경 `SmoothFilterKernelSize`(기본 4)의 상자 평균, 붓 안에서 대칭인 샘플만 쓴다(붓 경계에서 반경이 줄어든다), 값 = lerp(현재, 평균, 붓·세기)(:966–1027). `bDetailSmooth`면 `DetailScale`의 저역 통과 필터(`LowPassFilter`). 합성 읽기 |
| Flatten | 기준 높이(누름 시작 높이, `bPickValuePerApply`면 적용마다, `bUseFlattenTarget`의 목표 높이 — viewport eyedropper로 고를 수 있음, `bUseSlopeFlatten`이면 기울기 평면), 모드 Both·Raise·Lower·Interval·Terrace(`TerraceInterval`·`TerraceSmooth`)에 따라 ceil·floor lerp(:1060–1372). 합성 읽기 |
| Ramp | 두 점(시작·끝)과 `RampWidth`(2000)·`RampSideFalloff`(0.4)로 경사로를 래스터(`LandscapeEdModeRampTool.cpp:29–75` 래스터 정책), Transaction "Terrain Editing: Add ramp". 합성 읽기 |
| Noise | Perlin 샘플(`FNoiseParameter` — 0, NoiseScale, 크기), 모드 Both·Add·Sub(:1550–1673) |
| Erosion | 열 침식: `ErodeThresh`(64)·`ErodeSurfaceThickness`(256)·`ErodeIterationNum`(28)·noise 모드·scale·`bErosionUseLayerHardness`(`LandscapeEdModeErosionTools.cpp:66–308`). 합성 읽기 |
| Hydro Erosion | 물 침식: `RainAmount`(128)·`SedimentCapacity`(0.3)·`HErodeIterationNum`(75)·비 분포 모드·scale·`bHErosionDetailSmooth`(참)·`HErosionDetailScale`(0.01)(:329–545). 합성 읽기 |
| Visibility | 구멍 layer 칠하기(누름 = 구멍, Invert = 메움) — 2.6절 구멍 layer |
| Mask | 선택 영역 mask 칠하기(`FLandscapeToolStrokeMask` — `LandscapeEdModeComponentTools.cpp:164`) |
| Copy/Paste | region gizmo로 높이(`bApplyToAllTargets`면 weight도)를 복사·붙여넣기, PasteMode Both·Raise·Lower, `bSmoothGizmoBrush`, snap(:969–1878) |
| Mirror | 축(MirrorOp — 기본 MinusXToPlusX)·mirror 점·smoothing 폭으로 대칭 복사, Transaction "Terrain Editing: Mirror Terrain"(`LandscapeEdModeMirrorTool.cpp`) |

### 8.4 Paint 도구 모드

자리와 구조, 테이블에 없는 규칙은 [8.10절](08-PaintTools.ko.md)이다.

| 도구 | 규칙 |
| --- | --- |
| Paint | 고른 칠 layer weight를 올린다. target value 모드면 값 = lerp(현재, 255·WeightTargetValue, 붓·세기/배율)(:423–425 — 지우기(Invert)는 target value를 끈다 :397). exclusive 칠(5.6절 `TerrainWeightBlendPaintMode` — 기본 ExclusiveRequiresNoCtrl)이면 같은 섞기 묶음의 다른 layer에 반대 방향으로 칠한다(합을 255로 맞추는 일은 병합이 한다). 반전 칠·섞기 방식이 None인 layer 규칙, 칠 제한(`TerrainLayerPaintingRestriction`·component allow list — `=`·`-` 키로 목록 더하기·빼기 — :170–172)은 UE 그대로 |
| Smooth·Flatten·Noise | 8.3절 식을 weight 대상에(합성 읽기 없음 — 높이 대상만) |
| Mask | Sculpt와 같다. Visibility는 UE의 Paint 도구 막대에 없다(`SLandscapeEditor.cpp:272–279`) |

### 8.5 Manage 도구 모드

| 도구 | 내용 |
| --- | --- |
| New | 빈 지형 만들기(`TerrainSizing` 규칙 — 2.2절)·파일에서 가져오기(8.8절). 위치 (0, 0, 0)·회전 0·scale (100, 100, 100)(`LE/Private/LandscapeEditorObject.cpp:32–34`), 머티리얼(마지막 쓴 것을 프로젝트 사용자 설정에), 칠 layer 목록(머티리얼의 layer 노드에서 채움), World Partition 격자·영역 크기. 미리보기는 viewport에 크기 상자를 그린다 |
| Select | component 선택(누르기·끌기). 첫 칸이 이미 골라져 있으면 그 끌기 내내 빼고, 아니면 더한다(7.9절) |
| Add | 비어 있는 격자 자리에 component 더하기(이웃 가장자리 높이를 이어 받음 — UE `FLandscapeToolStrokeAddComponent` :556) |
| Delete | 고른 component 지우기. 고른 것이 없으면 붓 아래를 지운다(7.9절) |
| Move to Region | 고른 component를 다른 region(World Partition 셀)으로 옮기기(UE MoveToLevel — 9장) |
| Resize | QuadsPerSection·SectionsPerComponent·ComponentCount 바꾸기, 변환 모드 Expand(기본)·Clip·Resample(`ELandscapeConvertMode` — `LE/Public/LandscapeEditorObject.h:118–130`) — 새 지형을 만들어 데이터를 옮긴다(UE `FLandscapeToolResizeLandscape` :2342). 새 지형에 edit layer를 같은 종류·속성으로 복제한다(UE `DuplicateLayerAndMoveBrushes` — 새 GUID, 데이터는 옮기는 쪽이 쓴다, 5.5절 TN2d2 세부) |
| Splines | 8.6절 |
| Import/Export | 8.8절 |

**TN2d3 세부 — 새 지형 만들기**(개정 52 — UE `FLandscapeEditorDetailCustomization_NewLandscape::OnCreateButtonClicked`(`LE/Private/LandscapeEditorDetailCustomization_NewLandscape.cpp:1145–1293`)·`ALandscapeProxy::Import`(`L/Private/LandscapeEdit.cpp:3156–3866`)·`ALandscape::CreateDefaultLayer`(`L/Private/LandscapeEditLayers.cpp:8821`)·`ULandscapeEditorObject::ClampLandscapeSize`(`LE/Public/LandscapeEditorObject.h:837–841`)·`InitializeDefaultHeightData`(`LE/Private/LandscapeEditorObject.cpp:823`)). 함수만 둔다(화면·도구 전환은 TN6).

- **함수.** `CreateTerrain(World&, const TerrainCreateParams&, Span<const uint16> heights, TerrainChangeSink&)` → `Result<ObjectHandle>`(만든 `Terrain`)이다(`TerrainTools/World/TerrainCreate.h`). `TerrainCreateParams`: `sizing`(`TerrainSizing` — subsection quad·subsection 수·component 수 X·Y), `location`·`rotation`·`scale`(기본 0·0·(100, 100, 100) — 8.5절 New), `level`(null이면 영구 Level — `SpawnParams::level`), `targetLayers`(`TerrainCreateTargetLayer{name, layerInfo}` 목록 — layerInfo는 null일 수 있다, UE `NewLandscape_Layers`).
- **입력 검사**(어기면 `InvalidArgument`와 Warning — 아무것도 만들지 않는다):
  - `sizing.Validate()`(2.2절 TND4).
  - 한 변 component 수 ≤ min(256, ⌊8191 / component quad 수⌋)(UE `ClampLandscapeSize` — "8192 정점 아래의 온전한 component"). UE는 화면이 값을 자르고, Rocks 함수는 거부한다(화면 TN6이 자른다). 256 상한은 `TerrainSizing::Validate`가 먼저 거부한다(크기 범위 글 — 개정 54).
  - `heights`는 비었거나 정점 수(`VertexCountX × VertexCountY`, 행 우선)와 같다. 비면 모두 32768이다(UE `HEIGHTDATA` — 빈 배열은 `GetTexHeight(0)`, 새 지형 화면의 `InitializeDefaultHeightData`도 `MidValue`).
  - `scale` 세 값과 `location`·`rotation`이 유한하고 scale은 0이 아니다(UE는 보지 않는다 — Rocks는 0 scale 지형을 만들지 않는다).
  - 칠 layer 이름은 None이 아니고 서로 다르다(`Name` 비교 — 대소문자 무시, UE `TargetLayers`는 `FName` 키). 키는 받은 이름이다. UE는 layerInfo가 있으면 그 에셋의 `GetLayerName()`을 키로 쓰지만(`LE/Private/LandscapeEditorDetailCustomization_NewLandscape.cpp:1259–1269`) 이 함수는 에셋을 읽지 않는다 — 화면(TN6·TN8)이 에셋의 이름을 `name`으로 넘긴다(개정 55). 구멍 layer 이름 "Hole"이 layerInfo 없이 오면 2.7절 TN2c2a처럼 사용 테이블이 구멍 layer로 채운다.
- **자리.** Actor 위치 = `location` + (`rotation`·`scale` 변환한 (−X·CSQ/2, −Y·CSQ/2, 0))이다(UE `Offset` — 지형 가운데가 `location`). 회전·scale은 Actor root Transform이다(UE `SpawnActor(Location + Offset, Rotation)`·`SetActorRelativeScale3D`).
- **만드는 것**(UE `Import` 순서를 Rocks 등록 규칙에 맞춘다 — proxy는 `terrainGuid`가 있어야 등록되므로(2.7절 TN2c1) 모두 `FinishSpawning` 전에 채운다):
  1. GUID 둘(지형·기본 layer — `TryNewGuid`)과 component 편집 소스를 모두 먼저 만든다(행 우선 — cy 바깥, cx 안). component마다 `TerrainComponentEditData::TryCreate(CSQ)`에 기본 layer 항목 하나(높이 = 가져온 높이의 그 칸 — 이웃과 경계 줄을 함께 쓴다, 평면 없음). 할당 실패면 아무것도 만들지 않는다.
  2. sink 구조 함수 `SpawnActor(world, Terrain 형, params, prepare)`로 Actor를 만든다. prepare(Spawn과 `FinishSpawning` 사이)가 proxy 값(`terrainGuid`·`componentSizeQuads`·`subsectionSizeQuads`·`numSubsections`)과 `targetLayers`(받은 순서 — UE `AddTargetLayer` 순서)를 쓰고, component를 `AddComponent`해 `sectionBase` = (cx·CSQ, cy·CSQ), 크기 필드 셋(`componentSizeQuads`·`subsectionSizeQuads`·`numSubsections` — 주인과 같아야 등록되고 편집 소스 크기도 이 값으로 본다, 개정 54), 상대 위치(`TerrainComponent::ExpectedRelativeLocation`)와 편집 소스를 넣고, 기본 layer 객체(`TerrainStandardLayer`, 이름 "Layer" — UE `CreateDefaultLayer`의 `FName("Layer")`, 객체 이름 `TerrainStandardLayer_0` — 5.5절 TN2d2a3 규칙)를 World Registry 생성으로 만들어 `editLayers`에 잇는다(sink 기본 `CreateSubobject`와 같은 내부 함수 — prepare 안에서는 sink 기록 함수를 부르지 않는다). 기본 layer는 보임·잠기지 않음·alpha 1이다(Create와 같다).
  3. `FinishSpawning`이 proxy·component를 지형 색인에 등록한다(UE `CreateLandscapeInfo`·`RegisterAllComponents`).
  4. 전체 병합을 예약한다(높이·weight — UE `RequestLayersContentUpdateForceAll`). 병합 처리는 에디터가 정한 시점에 한다(5.4절 — 처리한 뒤 병합 결과 = 가져온 높이).
- **sink 구조 함수 `SpawnActor`**(TerrainChangeSink에 더함). prepare는 interface `TerrainSpawnPrepare`(`TerrainTools/Edit/TerrainSpawnPrepare.h` — `Prepare(World&, ObjectHandle actor)` → `Result<void>`)다. 에디터 sink는 이것을 Strata `SpawnPrepare{함수 포인터, user}`(TNR22 접수 형태)로 감싼다. 기본 구현은 기록하지 않고 `SpawnActorDeferred` → prepare → `FinishSpawning`이다. prepare나 `FinishSpawning`이 실패하면 Actor를 파괴 요청하고 그 오류를 돌려준다(World에 남는 것이 없다). 에디터 sink(TN2d4)는 Spawn과 prepare를 한 구조 단계로 기록한다(undo는 Actor를 없애고 redo는 같은 handle·부분 트리로 되살림 — 기본 layer 객체와 component 편집 소스(TN2f 부가 byte)도 그 부분 트리에 든다). Strata `SpawnActorRecorded`에는 `FinishSpawning` 전 준비 단계가 없어 요청한다(TNR22).
- **실패.** 입력 오류는 위 Warning. 이름 pool이 없으면 Error와 `NotReady`, 지형 색인(`TerrainWorldSubsystem`)이 없으면 Error와 `NotFound`다(GUID를 만들기 전에 본다 — 아무것도 만들지 않는다, 개정 55). GUID·할당·Spawn·prepare·`FinishSpawning` 실패는 원인을 적은 Error 하나("Terrain creation could not {무엇}: {오류}" — 무엇은 실패한 단계: spawn the terrain owner·set up the terrain owner·add the terrain components·create the default edit layer·finish spawning the terrain owner)와 그 오류이고 Actor를 남기지 않는다(파괴 요청 — 등록·병합 예약 없음). 기본 sink는 실패 뒤 파괴 요청이 실패하면 그것도 Error로 남긴다. 등록 hook은 실패를 Terrain Error로만 남기고 `FinishSpawning`은 성공하므로, Spawn 뒤 색인이 이 주인과 모든 component를 받았는지 본다. 아니면 Error("could not register the terrain: …")·sink 구조 함수 `DestroyActor`로 파괴(기본 sink는 파괴 요청, 에디터 sink는 기록 파괴 — 5.7절 TN2d4d, 개정 68)·`InvalidArgument`다(개정 55). 병합 예약 실패는 Error와 그 오류이고 Actor는 남는다(호출자 Cancel — 에디터 Transaction이 되돌린다).
- **하지 않는 것**(근거와 단계):
  - World Partition region으로 나눠 만들기(UE `bNeedsLandscapeRegions` — region Actor·LocationVolume)는 region 단계 TN12다. 지금은 주인 하나에 모든 component다.
  - 머티리얼(`LandscapeMaterial`)은 렌더 단계 TN4a에서 proxy 필드와 함께 더한다(3.10.1절). `StaticLightingLOD`는 Rocks에 lightmass가 없어 두지 않는다. Actor label 고유화(`SetActorLabelUnique`)는 Strata 배치 명령(TN6)이 한다.
  - 칠 layer info 에셋 만들기(UE `AutoFillTargetLayers` — `CreateTargetLayerInfo`, 2.6절 기본값 함수)는 에셋을 쓰는 일이라 TN8(TargetLayers·Create Layer Info)이 화면과 함께 한다. 여기서는 받은 layerInfo를 그대로 쓴다.
  - 칠 layer weight 가져오기와 alphamap 형식(Additive·Layered — `Import` 3289–3387)은 가져오기 단계(8.8절)다. 이 함수는 높이만 받는다.
  - 편집 모드 전환(Sculpt 도구·선택 layer 0·대상 Heightmap)과 Transaction 이름 "Creating New Terrain"·"Creating and Importing New Terrain"은 TN6이다.
- **시험**(12장): 크기 경계(subsection 7·255, subsection 수 1·2, component 수 1과 상한 — 255 quad × 2면 16은 되고 17은 거부, 7 quad면 256은 되고 257은 거부), 높이 길이 틀림·0 scale·같은 칠 layer 이름 거부(아무것도 만들지 않음), 만든 지형의 등록(색인의 크기·component 수·범위·주인), 기본 layer 하나("Layer"·객체 이름·항목), component 경계 줄 높이, Actor 위치(가운데 맞춤·회전·scale), `targetLayers` 순서, 전체 병합 예약, 병합 처리 뒤 병합 높이 = 가져온 높이와 높이 질의, prepare 실패 뒤 World에 남는 Actor 없음, Spawn 거부·이름 pool 없음·지형 색인 없음.

### 8.6 Splines 도구

`LE/Private/LandscapeEdModeSplineTools.cpp`의 조작을 그대로 옮긴다:

- Ctrl+왼쪽 누름: 빈 곳이면 제어점 더하기(고른 점이 있으면 segment로 잇기), segment 위면 split, 다른 제어점 위면 잇기(:1181–1340).
- 누르기·Shift 누르기: 점·segment 고르기·더하기(:1035–1063). Ctrl+A: 이어진 것 모두 고르기(:1167).
- 키: F4 속성 창(:1077), R 자동 회전(:1086), F segment 뒤집기(:1111), T 접선 자동 뒤집기(:1121), End 땅에 붙이기(:1146), Delete 지우기, Alt+끌기 복제(:1676–1683).
- Copy·Paste: 고른 점·segment를 텍스트로 복사·붙이기(UE `LE/Private/LandscapeSplineImportExport.cpp` — 6.2절).
- 접선 끌기 핸들, gizmo로 점 옮기기(ST9c gizmo 필요).
- Transaction 문구는 UE 문구에서 "Landscape"를 "Terrain"으로(예 "Add Terrain Spline Control Point").
- 메뉴: 고른 spline을 다른 지형으로 옮기기, spline 메시를 Actor로 바꾸기(UE "Convert to Spline Mesh Actors" — CM6 뒤).

### 8.7 Region gizmo

UE `ALandscapeGizmoActiveActor`(복사·붙여넣기 상자 — 크기·회전·높이 데이터를 담는다)에 대응하는 것은 도구 문서에 있는 상자의 값과 그것을 끄는 `TerrainRegionGizmo`다. Actor는 두지 않는다([8.9.7절](08-RegionTools.ko.md)). 이동·회전·크기는 ST9c gizmo로 한다. 기존 지형 가져오기(8.8절)의 위치 기준도 이 gizmo다.

### 8.8 가져오기·내보내기

- **형식**(UE — `LE/Private/LandscapeEditorModule.cpp:162–165`):
  - 높이: `.png`(16-bit 회색), `.r16`·`.raw`(16-bit little endian, 같은 이름의 `.json` 메타가 있으면 크기를 읽는다 — `LandscapeFileFormatRaw.cpp:26·45·68`).
  - 칠 layer: `.png`(8-bit 회색), `.r8`·`.raw`.
  - 형식은 등록부(`TerrainFileFormatRegistry` — UE `ILandscapeHeightmapFileFormat`·`ILandscapeWeightmapFileFormat`)로 더한다. PNG 읽기·쓰기는 Runtime 모듈 `RasterCodec`(`raster::DecodePng`·`raster::EncodePng`, G8·G16 포함 — `RasterCodec/RasterEncode.h:9–22`)을 쓴다(따로 구현하지 않음).
- **타일 가져오기.** 파일 이름의 `<x>`·`<y>`(또는 `<u>`·`<v>`) 자리 표시(정규식 `-?[0-9]+`)로 여러 파일을 한 지형으로 모은다(`LE/Private/LandscapeTiledImage.cpp:13–41`).
- **alphamap 형식.** Additive(합이 1) · Layered(앞 layer의 나머지 — 마지막은 1)(`ELandscapeImportAlphamapType` — `L/Classes/LandscapeProxy.h:178–190`).
- **새 지형 크기 맞추기.** 파일 크기에 맞는 component 배치를 UE `FLandscapeImportHelper`처럼 고르고 후보 목록을 보인다.
- **기존 지형에 가져오기.** gizmo의 자리를 기준으로 변환을 고른다(UE `ELandscapeImportTransformType` — `LE/Public/LandscapeImportHelper.h:49–57`): Original, Expand, Resample, Subregion. 식과 화면은 [8.9.8절](08-ImportExport.ko.md)이다. 크기 바꾸기 도구의 Expand·Clip·Resample(8.5절)과 다르다.
- **가져오는 자리.** 고른 edit layer(또는 새 지형의 첫 layer)에 쓴다. Transaction "Importing Terrain Heightmap"·"Importing Terrain Layer"(UE `LandscapeEdMode.cpp:3456·3472`).
- **내보내기**([8.9.8절](08-ImportExport.ko.md)): 지형 전체와, Copy/Paste 상자의 복사본. 선택지는 UE와 같다(`LandscapeEditorObject.h:626–660`): `exportEditLayer`(참이면 고른 edit layer, 거짓이면 병합 결과). `exportSingleFile`(거짓이면 region마다 타일 파일), `importExportMode`(LoadedOnly·All — 로드되지 않은 region 포함 여부), 내보낼 때의 `flipYAxis`는 region이 생기는 TN12b다.
- **명령줄**: 화면 없이 레벨을 열어 가져오기·내보내기를 하는 `RocksStrata --run=terrain-import`·`terrain-export`(사용법 오류 2·실행 실패 1·성공 0)를 둔다([8.9.8절](08-ImportExport.ko.md) — 시험과 자동화).
