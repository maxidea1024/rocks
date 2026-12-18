# 지형 — 6. spline·grass

[목차](README.ko.md)

## 6. spline·grass

### 6.1 spline — UE 5.8 방식(확인한 사실)

1. **제어점**(`L/Classes/LandscapeSplineControlPoint.h`): `Location`(56)·`Rotation`(60), `Width`(반폭 — 64), `LayerWidthRatio`(68, 1), `SideFalloff`(72), `Left/RightSideFalloffFactor`(75·78, 1), `Left/RightSideLayerFalloffFactor`(81·84, 0.5), `EndFalloff`(88), `SegmentMeshOffset`(93), `LayerName`(100), `bRaiseTerrain`·`bLowerTerrain`(104·108), 제어점 메시 `Mesh`·`MaterialOverrides`·`MeshScale`(112–120), 그림자·custom depth·표시 거리·RVT·충돌(`BodyInstance` — 196), 계산 값 `Points`·`Bounds`(218·222).
2. **segment**(`L/Classes/LandscapeSplineSegment.h`): 양끝 `Connections[2]`{제어점, `TangentLen`, `SocketName`}(199, 102–110), `LayerName`(207), `bRaiseTerrain`·`bLowerTerrain`(211·215), `SplineMeshes`[]{`Mesh`, `MaterialOverrides`, `bCenterH`, `CenterAdjust`, `bScaleToWidth`, `bNoZScaling`, `Scale`, `ForwardAxis`, `UpAxis`}(219, 136–172), `RandomSeed`(241), 계산 값 `SplineInfo`(`FInterpCurveVector` — 317)·`Points`(321 — `FLandscapeSplineInterpPoint` {Center, Left, Right, FalloffLeft, FalloffRight, LayerLeft, LayerRight, LayerFalloffLeft, LayerFalloffRight, StartEndFalloff} — 27–64).
3. **소유.** `ULandscapeSplinesComponent`가 제어점·segment와 만든 메시 component(`UControlPointMeshComponent`·`USplineMeshComponent`)를 갖는다. 다른 proxy 영역에 놓인 메시는 그 proxy의 splines component에 "외부 데이터"로 둔다(`ForeignControlPointData`·`ForeignSplineSegmentData` — `L/Classes/LandscapeSplinesComponent.h:81·89`).
4. **래스터**(`L/Private/LandscapeSplineRaster.cpp`). 길의 삼각형(중심·좌우·감쇠 가장자리)을 지형 격자에 그린다(`FTriangleRasterizer`). 높이 감쇠 α = (0.5 − 0.5 cos πu) · (0.5 − 0.5 cos πv)(u·v = 가장자리·끝 보간 값, ≥ 1이면 1 — `:75–79`). spline edit layer에서는 높이 = lerp(기존, 목표, α), 남은 alpha β ← β · (1 − α), 올림·내림 마커를 그 칸에 남긴다(`:81–98`). uint16 높이로 바꿀 때 반올림이 아니라 잘라낸다(참조 계산 주의). layer가 없을 때(옛 경로)는 올림이면 큰 쪽, 내림이면 작은 쪽만 받는다(`:102–112`). 칠 layer weight는 `LayerName` layer에 같은 cos 감쇠로 쓰고, 칠 layer의 감쇠 변조 텍스처가 있으면 그 값으로 바꾼다(`landscape.SplineFalloffModulation` — `:35`, `:132–221`, `:267–279`).
5. **World Partition에서의 소유.** 격자 기반 지형(World Partition)에서는 spline이 proxy가 아니라 따로 놓는 `ALandscapeSplineActor`(지형 GUID로 대상 지형을 가리킴, splines component 하나 — `L/Classes/LandscapeSplineActor.h:14–40`)에 있다. 새 spline Actor는 `ULandscapeInfo::CreateSplineActor`(`L/Private/Landscape.cpp:6820–6836`)가 만들고, spline 도구는 격자 기반이면 그것을 쓴다(`LE/Private/LandscapeEdModeSplineTools.cpp:894–900`). 만든 메시는 쿠킹 전 builder가 셀마다 `ALandscapeSplineMeshesActor`(partition Actor, 정적 메시 component 목록 — `L/Classes/LandscapeSplineMeshesActor.h:8–26`)로 옮겨 스트리밍한다.
6. **spline edit layer.** 지형에 하나뿐이고 래스터 결과를 담는다(5.1절 1). spline을 고치면 그 영역을 지우고 다시 그린다.
7. **그 밖.** 고른 제어점·segment를 텍스트로 복사·붙이기(`LE/Private/LandscapeSplineImportExport.cpp`), `USplineComponent`를 지형에 바로 적용(`ALandscapeProxy::EditorApplySpline` — `L/Classes/LandscapeProxy.h:1040`, 폭·감쇠·roll·분할 수·올림/내림·칠 layer·edit layer 인자).

### 6.2 spline — Rocks 구조

- **소유자.** UE 4·5와 같이 둘이다: region 없는 지형(한 레벨)은 `Terrain`·`TerrainRegion`의 splines component, World Partition 지형(CR22 뒤)은 `TerrainSplineActor`(대상 지형 GUID). 둘 다 같은 접근 interface `TerrainSplineOwner`(UE `ILandscapeSplineInterface`)로 다룬다. 셀 단위 메시 Actor `TerrainSplineMeshesActor`는 CR22·CM6 뒤 TN12b다.
- `TerrainSplinesComponent`(`PrimitiveComponent` — 편집 표시만, 게임 렌더 없음): `points: ObjectRefArray<TerrainSplinePoint>`, `segments: ObjectRefArray<TerrainSplineSegment>`(하위 객체), 만든 메시 component 목록, 외부 메시 테이블.
- `TerrainSplinePoint`·`TerrainSplineSegment`: UE 1·2의 필드 그대로(이름은 Rocks 규칙의 lower camel). 곡선 계산은 UE `FInterpCurveVector`에 대응하는 Core `InterpCurve<Vec3d>`(`Core/Math/InterpCurve.h` — `SplineComponent`가 쓰는 것과 같은 형 — `World/Spline/SplineComponent.h:112`)를 쓰고 따로 구현하지 않는다. 접선은 UE처럼 양끝 `tangentLen`과 제어점 회전에서 만든다(UE `ULandscapeSplineSegment::UpdateSplinePoints`).
- **메시.** 제어점 메시는 `ControlPointMeshComponent`(정적 메시 하위), segment 메시는 `SplineMeshComponent`(카탈로그 CM6 — 아직 없음)다. CM6가 없는 동안 TN10은 래스터만 하고 메시 생성은 CM6 뒤 TN10b다.
- **래스터.** `TerrainSplineRaster`(`TerrainTools`)가 UE 4의 식 그대로 spline layer 데이터(높이·alpha·마커·칠 weight)를 쓴다. 삼각형 래스터는 지형 격자 정점 중심 규칙(UE `FTriangleRasterizer` 픽셀 중심 규칙과 같게 — TN10 시험에서 UE 식과 표본 대조). uint16 변환은 UE처럼 잘라낸다.
- **갱신.** 제어점·segment 변경 Transaction이 끝나면 영향 영역(옛 bounds ∪ 새 bounds)의 spline layer를 지우고 다시 그린 뒤 병합을 예약한다(UE `RequestSplineLayerUpdate` — `LandscapeEditLayers.cpp:6715`).
- **텍스트 복사·붙이기·`EditorApplySpline`.** UE 7과 같다: 고른 점·segment를 텍스트로 클립보드에 두고 붙인다(TN10). `TerrainProxy::EditorApplySpline(splineComponent, …)`은 UE와 같은 인자로 `SplineComponent` 곡선을 spline layer가 아니라 고른 edit layer에 래스터한다(TN10).

### 6.3 spline — 에디터

8.6절(Splines 도구).

### 6.4 칠 layer 감쇠 변조

`TerrainLayerInfo` spline 감쇠 변조(2.6절)는 UE와 같은 식이다: 텍스처 channel 값 × scale + bias를 tiling한 지형 좌표에서 읽어 α를 바꾼다(`LandscapeSplineRaster.cpp:209–221`). CVar `terrain.spline_falloff_modulation`(UE `landscape.SplineFalloffModulation`, 기본 1).

### 6.5 grass — UE 5.8 방식(확인한 사실)

1. **grass type**(`L/Classes/LandscapeGrassType.h`): `GrassVarieties`(176)마다 `GrassMesh`(38), `GrassDensity`(45 — 10 m × 10 m당 인스턴스 수), `bUseGrid`(52)·`PlacementJitter`, `StartCullDistance`·`EndCullDistance`(59·69), `MinLOD`, `AllowedDensityRange`, `Scaling`(Uniform·Free·LockXY — 20)·`ScaleX/Y/Z`, `bWeightAttenuatesMaxScale`(103, 끔)·`MaxScaleWeightAttenuation`(107, 0.5 — weight가 낮을수록 최대 크기를 줄임), `RandomRotation`, `AlignToSurface`(115)·`bAlignToTriangleNormals`, 그림자·조명 마커, `bEnableDensityScaling`.
2. **grass map.** 지형 머티리얼의 `GrassOutput` 노드가 grass type마다 밀도(0–1)를 낸다. component마다 고정 LOD로 그 출력을 GPU에 그려 읽은 값(+높이)이 `FLandscapeComponentGrassData`다(`L/Classes/LandscapeComponent.h:207–273`, 셰이더 `SH/LandscapeGrassWeight.usf`). 쿠킹 때 저장하거나 런타임에 만든다(`grass.GrassMap.UseRuntimeGeneration`).
3. **배치**(`L/Private/LandscapeGrass.cpp`). **component 전체** 영역(Extent = DrawScale × ComponentSizeQuads — `:2062–2064`)에서 인스턴스 수 한 변 N = ceil(√|Ex · Ey · density / 10⁶|)(`:2070`). N²이 `grass.MaxInstancesPerComponent`(기본 65536, 최소 1024 — `:118`, `:2879`)를 넘으면 잘라 버리지 않고 component를 SqrtSubsections = clamp(ceil(N / √Max), 1, 16)개씩 축마다 나눠 grass 하위 component를 여러 개 만든다(`:3020–3037`). 하위 component마다 한 변 N / SqrtSubsections, 영역도 같은 비로 나눈다(`:2076–2087`). 격자면 격자 + jitter, 아니면 Halton(2, 3) 수열(`:2415–2416` — Halton 시작 번호는 component·하위 component 순서로 이어진다). 표본 위치의 grass map 밀도가 난수보다 작으면 둔다. 높이·법선은 grass map 높이에서 읽는다. 결과는 `UGrassInstancedStaticMeshComponent`(HISM)다.
4. **거리.** 카메라 주변 guard band(`grass.GuardBandMultiplier`) 안 component만 만들고, 밖으로 나간 뒤 `grass.MinTimeToKeepGrass`·`grass.MinFramesToKeepGrass`가 지나면 버린다. 비동기 작업 수·프레임당 생성 수 상한(`grass.MaxAsyncTasks`·`grass.MaxCreatePerFrame`), 전체 배율(`grass.densityScale`·`grass.CullDistanceScale`), 끄기(`grass.Enable`, 지형마다 `ALandscape::SetGrassEnabled` — `L/Classes/Landscape.h:344`). 제외 상자(`grass.IgnoreExcludeBoxes`)가 있다.

### 6.6 grass — Rocks 구조

- `TerrainGrassType`(에셋): UE 1의 필드(품질·플랫폼별 값은 Rocks 품질 묶음 — CVarGroup — 규칙으로).
- `TerrainGrassMap`(component마다): grass type마다 `uint8` 밀도 평면 + 높이 평면. 크기는 component 정점 격자(UE와 같은 해상도). 칠 layer weight는 담지 않는다. 쿠킹이 만들어 레벨 패키지 쿠킹 bulk(TNR13)에 둔다. 에디터는 병합·머티리얼 변경 때 다시 만든다.
- **grass map 생성(TND13).** UE는 GPU 렌더다. Rocks 첫 판도 GPU다: 렌더러에 "고정 LOD로 component를 오프스크린에 그려 머티리얼 `Terrain.GrassOutput` 값을 읽는" 경로를 요청한다(TNR10 — UE `FIXED_GRID` 변형과 같은 몫). 쿠커는 GPU 장치가 있는 쿠킹 프로세스여야 한다(셰이더·머티리얼 쿠킹과 같은 조건). grass가 없는 지형은 이 경로를 타지 않는다. grass map 쿠킹은 TN11 안에서 하고, TN12 쿠킹(렌더·충돌)은 grass를 기다리지 않는다(10.1절).
- **배치·수명.** `TerrainWorldSubsystem`이 grass Tick을 돈다(UE 4의 규칙). 배치 계산은 Task(결정적 — 같은 component·같은 seed면 같은 인스턴스, 하위 component 분할 포함). 결과는 `GrassInstancedStaticMeshComponent`(ISM 상속 — 카탈로그 CM6). CM6 전에는 TN11을 시작하지 않는다. `Terrain::SetGrassEnabled(enabled)`가 지형마다 켜고 끈다.
- **CVar**(UE `grass.*` 대응, 이름 규칙 3.8절, 기본값은 UE와 같다): `terrain.grass.enable`, `terrain.grass.density_scale`, `terrain.grass.cull_distance_scale`, `terrain.grass.guard_band_multiplier`, `terrain.grass.min_time_to_keep`, `terrain.grass.min_frames_to_keep`, `terrain.grass.max_instances_per_component`, `terrain.grass.max_async_tasks`, `terrain.grass.max_create_per_frame`, `terrain.grass.ignore_exclude_boxes`.
- 서버·전용 서버는 grass를 만들지 않는다(UE `bStripGrassWhenCookedServer`와 렌더 없는 세계).

### 6.7 foliage와의 경계

손으로 칠하는 식생(UE Foliage 모드·`UFoliageInstancedStaticMeshComponent`)은 이 문서 범위 밖이다. 지형이 주는 것은 높이·법선 질의(4.4절)와 "지형 높이가 바뀌면 위에 놓인 인스턴스를 다시 붙이라"는 통지(`TerrainInfo::OnHeightsChanged(rect)` — UE `ESnapFoliageInstancesFlags`·`DeferredSnapFoliageInstanceBoxes` — `LandscapeHeightfieldCollisionComponent.h:100·340`)다.
