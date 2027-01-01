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

세부는 [8.12절](08-SplineTools.ko.md)이다. 여기는 뼈대만 적는다.

- **소유자.** UE 4·5와 같이 둘이다: region 없는 지형(한 레벨)은 `Terrain`의 splines component, World Partition 지형은 spline Actor다. Rocks는 앞의 것만 둔다(TND24). 만든 메시는 `TerrainSplineMeshesActor`에 둔다(8.13.5절).
- **데이터.** `TerrainSplinesComponent`가 제어점(`TerrainSplinePoint`)과 segment(`TerrainSplineSegment`)를 하위 객체로 갖는다. 에디터에만 있다. 게임은 병합한 결과를 쓴다.
- **곡선.** Core `InterpCurve<Vec3d>`를 쓴다(`SplineComponent`와 같은 타입). 접선은 UE처럼 양끝의 길이와 제어점의 회전에서 만든다.
- **메시.** 점의 메시는 `StaticMeshComponent`, segment의 메시는 `SplineMeshComponent`다. 갱신이 `TerrainSplineMeshesActor`에 만든다([8.13절](08-SplineMeshes.ko.md)).
- **래스터.** `TerrainTools`가 6.1절 4의 식 그대로 spline layer의 데이터(높이, alpha, 마커, 칠 weight)를 쓴다.
- **갱신.** spline을 고치면 에디터의 병합 처리기가 spline layer를 다시 계산하고, 달라진 component의 병합을 예약한다(UE `RequestSplineLayerUpdate` — `LandscapeEditLayers.cpp:6715`).
- **텍스트 복사, 붙이기, `EditorApplySpline`.** 6.1절 7과 같다.

### 6.3 spline — 에디터

[8.12절](08-SplineTools.ko.md)(Splines 도구).

### 6.4 칠 layer 감쇠 변조

`TerrainLayerInfo` spline 감쇠 변조(2.6절)는 UE와 같은 식이다: tiling한 지형 좌표에서 텍스처 channel 값을 읽어 α에 (값 − bias) × scale을 더한다(`LandscapeSplineRaster.cpp:209–221`). CVar `terrain.spline_falloff_modulation`(UE `landscape.SplineFalloffModulation`, 기본 1).

### 6.5 grass — UE 5.8 방식(확인한 사실)

1. **grass type**(`L/Classes/LandscapeGrassType.h`): `GrassVarieties`(176)마다 `GrassMesh`(38), `GrassDensity`(45 — 10 m × 10 m당 인스턴스 수), `bUseGrid`(52)·`PlacementJitter`, `StartCullDistance`·`EndCullDistance`(59·69), `MinLOD`, `AllowedDensityRange`, `Scaling`(Uniform·Free·LockXY — 20)·`ScaleX/Y/Z`, `bWeightAttenuatesMaxScale`(103, 끔)·`MaxScaleWeightAttenuation`(107, 0.5 — weight가 낮을수록 최대 크기를 줄임), `RandomRotation`, `AlignToSurface`(115)·`bAlignToTriangleNormals`, 그림자·조명 마커, `bEnableDensityScaling`.
2. **grass map.** 지형 머티리얼의 `GrassOutput` 노드가 grass type마다 밀도(0–1)를 낸다. component마다 고정 LOD로 그 출력을 GPU에 그려 읽은 값(+높이)이 `FLandscapeComponentGrassData`다(`L/Classes/LandscapeComponent.h:207–273`, 셰이더 `SH/LandscapeGrassWeight.usf`). 쿠킹 때 저장하거나 런타임에 만든다(`grass.GrassMap.UseRuntimeGeneration`).
3. **배치**(`L/Private/LandscapeGrass.cpp`). **component 전체** 영역(Extent = DrawScale × ComponentSizeQuads — `:2062–2064`)에서 인스턴스 수 한 변 N = ceil(√|Ex · Ey · density / 10⁶|)(`:2070`). N²이 `grass.MaxInstancesPerComponent`(기본 65536, 최소 1024 — `:118`, `:2879`)를 넘으면 잘라 버리지 않고 component를 SqrtSubsections = clamp(ceil(N / √Max), 1, 16)개씩 축마다 나눠 grass 하위 component를 여러 개 만든다(`:3020–3037`). 하위 component마다 한 변 N / SqrtSubsections, 영역도 같은 비로 나눈다(`:2076–2087`). 격자면 격자 + jitter, 아니면 Halton(2, 3) 수열(`:2415–2416` — Halton 시작 번호는 component·하위 component 순서로 이어진다). 샘플 위치의 grass map 밀도가 난수 이상이면 둔다. 높이·법선은 grass map 높이에서 읽는다. 결과는 `UGrassInstancedStaticMeshComponent`(HISM)다.
4. **거리.** 카메라 주변 guard band(`grass.GuardBandMultiplier`) 안 component만 만들고, 밖으로 나간 뒤 `grass.MinTimeToKeepGrass`·`grass.MinFramesToKeepGrass`가 지나면 버린다. 비동기 작업 수·프레임당 생성 수 상한(`grass.MaxAsyncTasks`·`grass.MaxCreatePerFrame`), 전체 배율(`grass.densityScale`·`grass.CullDistanceScale`), 끄기(`grass.Enable`, 지형마다 `ALandscape::SetGrassEnabled` — `L/Classes/Landscape.h:344`). 제외 상자(`grass.IgnoreExcludeBoxes`)가 있다.

### 6.6 grass — Rocks 구조

세부와 단계는 [6.8절](06-Grass.ko.md)이다.

- `TerrainGrassType`(에셋): UE 1의 필드(품질·플랫폼별 값은 Rocks 품질 묶음 — CVarGroup — 규칙으로).
- `TerrainGrassMap`(component마다): grass type마다 `uint8` 밀도 평면 + 높이 평면. 크기는 component 정점 격자(UE와 같은 해상도). 칠 layer weight는 담지 않는다. 에디터가 병합·머티리얼 변경 때 만들고, 쿠킹이 레벨 패키지 쿠킹 bulk(TNR13)로 옮긴다.
- **grass map 생성(TND13).** UE는 GPU 렌더다. Rocks 첫 판도 GPU다: 렌더러에 "고정 LOD로 component를 오프스크린에 그려 머티리얼 `Terrain.GrassOutput` 값을 읽는" 경로를 요청한다(TNR10 — UE `FIXED_GRID` 변형과 같은 몫). 에디터가 만들어 편집 데이터와 함께 저장하고, 쿠커는 저장된 것을 읽는다(TND26 — 쿠킹에 GPU가 필요 없다). grass가 없는 지형은 이 경로를 타지 않는다. grass map 쿠킹은 TN11 안에서 하고, TN12 쿠킹(렌더·충돌)은 grass를 기다리지 않는다(10.1절).
- **배치·수명.** `TerrainWorldSubsystem`이 grass Tick을 돈다(UE 4의 규칙). 배치 계산은 Task(결정적 — 같은 component·같은 seed면 같은 인스턴스, 하위 component 분할 포함). 결과는 `GrassInstancedStaticMeshComponent`(ISM 상속 — 카탈로그 CM6). CM6 전에는 TN11을 시작하지 않는다. `Terrain::SetGrassEnabled(enabled)`가 지형마다 켜고 끈다.
- **CVar**(UE `grass.*` 대응, 이름 규칙 3.8절, 기본값은 UE와 같다): `terrain.grass.enable`, `terrain.grass.density_scale`, `terrain.grass.cull_distance_scale`, `terrain.grass.guard_band_multiplier`, `terrain.grass.guard_band_discard_multiplier`(1.4), `terrain.grass.tick_interval`(1), `terrain.grass.min_time_to_keep`, `terrain.grass.min_frames_to_keep`, `terrain.grass.max_instances_per_component`, `terrain.grass.max_async_tasks`, `terrain.grass.max_create_per_frame`, `terrain.grass.ignore_exclude_boxes`, `terrain.grass.ray_tracing`(기본 거짓 — UE `r.RayTracing.Geometry.LandscapeGrass`). 명령은 `terrain.grass.flush`다.
- 서버·전용 서버는 grass를 만들지 않는다(렌더 없는 세계 — TND31).

### 6.7 foliage와의 경계

손으로 칠하는 식생(UE Foliage 모드·`UFoliageInstancedStaticMeshComponent`)은 이 문서 범위 밖이다(식생 문서가 정한다). 지형이 주는 것은 둘이다.

- 높이·법선 질의(4.4절).
- "바닥이 바뀌었으니 위에 놓인 것을 다시 붙이라"는 알림 `TerrainWorldSubsystem::OnHeightsChanged()`(에디터 데이터 빌드). UE는 충돌 component에 상자를 쌓아 두었다가(`MarkAreaForSnapFoliageInstances` — `LandscapeHeightfieldCollisionComponent.h:100`, `LandscapeEdit.h:470`) 병합이 끝나고 열린 Transaction이 없을 때 식생을 붙인다(`LandscapeEditLayers.cpp:7476–7499`).

**내용** `TerrainHeightsChange`: 지형 GUID, 종류 `kind`, 바뀐 곳 `areas`.

- `areas`는 바뀐 component마다 하나인 정점 사각형이다(지형 정점 좌표, 양 끝 포함). 하나로 합치지 않는다: 멀리 떨어진 두 곳을 고쳤을 때 그 사이까지 다시 붙이면 사람이 일부러 띄워 둔 식생이 움직인다. 모양은 정점 둘레의 삼각형까지 바뀌므로 받는 쪽은 사방으로 한 칸을 넓혀 본다.
- 바뀐 곳은 병합한 높이를 앞의 병합 결과와 견줘 구한다. 붓이 지났어도 값이 그대로면 넣지 않는다. 고쳤다가 알리기 전에 제자리로 돌아온 component(끌다가 취소한 획)도 뺀다: component마다 처음 값과 마지막 값의 해시를 견준다. 구멍은 weight가 `TerrainHoleWeightThreshold`를 넘는지가 바뀐 정점이다. 높이가 바뀐 것과 구별하지 않는다.
- Transaction 안에서 칸이 생기거나 없어졌으면(component 더하기와 지우기, Resize) 그 칸 전체다. Transaction 밖에서 드나든 칸은 레벨을 열고 닫은 것이므로 넣지 않는다: 알리면 땅과 함께 아직 올라오지 않은 곳의 식생을 지운다.

**종류** `TerrainHeightsChangeKind`:

| 값 | 때 | 받는 쪽 |
|---|---|---|
| `Edited` | Transaction을 닫기 직전. 병합이 끝났고 Transaction은 열려 있다 | 고치면 같은 Transaction에 들어가 undo 한 번으로 지형과 함께 돌아온다 |
| `Restored` | undo, redo, Cancel 뒤 | 같은 Transaction에서 고친 것은 이미 돌아왔다. 다시 붙이면 되돌린 자리를 덮어쓰므로, 기록하지 않은 값(캐시)만 맞춘다 |
| `Unrecorded` | 그 밖의 병합 뒤: 프레임, 저장 전, 스크립트 brush의 늦은 결과, 바뀐 텍스처 | 기록 없는 편집 구간 안이다. 고친 것은 undo에 들지 않는다 |

**때.** 병합 처리기(`TerrainEditorMerge`)가 부른다. 획을 끄는 동안의 병합은 모으기만 하고, 위의 때에 지형마다 한 번 알린다. 진행 중인 Interactive 편집이 있거나 편집 진입이 막혀 있으면 모은 것을 두고 다음 때에 알린다. 바뀐 곳이 없으면 알리지 않는다.

**알리지 않는 것.** 지형을 옮기거나 돌린 것(정점 높이는 그대로다. 받는 쪽은 바닥 Actor의 이동으로 다룬다), 지형 전체를 지운 것(색인과 frame이 없다. 바닥 Actor를 지운 것으로 다룬다), 칠 layer의 weight, World 없이 `TerrainWorldMerge::Process`를 직접 부르는 commandlet(`TerrainWorldMergeOptions::heightChanges`로 직접 받는다).

**바뀐 지형.** 크기 바꾸기(8.9.8절)는 새 GUID의 지형을 만들고 옛 지형을 지운다. `TerrainWorldSubsystem::OnTerrainReplaced()`가 (옛 GUID, 새 GUID)를 한 번 알려, 받는 쪽이 옛 지형에 묶은 것을 새 지형에 잇게 한다. 전체 병합을 요청한 뒤에 부르므로 높이는 아직 묻지 않는다. 옛 지형의 Actor는 지우기로 했을 뿐이라 World의 다음 Tick까지는 아직 찾힐 수 있다. undo와 redo에서는 부르지 않는다.

**받는 쪽의 규칙.** 알림 안에서 지형을 고치지 않는다. 높이는 알림 안에서 질의하면 새 값이다.
