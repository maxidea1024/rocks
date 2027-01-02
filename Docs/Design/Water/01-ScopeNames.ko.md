# 1. 범위, 이름, 플러그인

[목차](README.ko.md)

## 1.1 완성되면 할 수 있는 일

- 레벨에 바다, 호수, 강을 놓고 spline의 점을 끌어 모양을 잡는다. 강은 점마다 폭, 깊이, 유속을 정한다.
- 물을 놓으면 지형이 파이고 물가의 지형 layer가 칠해진다. 물을 옮기면 지형도 따라 바뀐다. 지형에 손으로 조각한 것은 그대로 남는다.
- 넓은 바다가 카메라 가까이에서는 촘촘하고 멀리서는 성긴 메시로 그려지고, 파도가 친다. 강이 바다로 흘러드는 곳은 두 물이 이어진다.
- 카메라가 물에 잠기면 수중 화면이 되고, 수면에 걸치면 화면이 수면을 따라 나뉜다.
- 물건이 물에 뜬다. 상자와 배는 파도를 타고, 강에서는 떠내려간다. 캐릭터는 물에 들어가면 헤엄친다.
- 강의 물살을 편집기에서 모의해 굽고, 게임은 구운 수면과 유속으로 그리고 계산한다.
- 캐릭터와 탈것 둘레의 얕은 물에 물결이 일고, 먼바다의 잔물결은 FFT로 만든다.

## 1.2 넣는 것과 넣지 않는 것

| 기능 | UE | Rocks |
|---|---|---|
| 물 바디: 강, 호수, 바다, 사용자 메시 | `WaterBody…Component` 넷 | 넣는다(2장) |
| 섬, 제외 볼륨 | `AWaterBodyIsland`, `AWaterBodyExclusionVolume` | 넣는다(2장) |
| Gerstner 파도, 파도 에셋 | `UGerstnerWaterWaves`, `UWaterWavesAsset` | 넣는다(3장) |
| 스펙트럼 파도 생성기 | `UGerstnerWaterWaveGeneratorSpectrum`(UE의 구현이 비어 있음) | 넣지 않는다. 옮길 동작이 없다. 잔물결은 FFT 바다(9.6절)가 맡는다 |
| 수면과 유속의 질의, EQS 시험 | `TryQueryWaterInfoClosestToWorldLocation`, `UEnvQueryTest_InsideWaterBody` | 넣는다(3장) |
| 물 구역, 물 정보 텍스처, 수면 타일 메시 | `AWaterZone`, `UWaterMeshComponent` | 넣는다(4장) |
| GPU에서 타일 고르기 | `r.Water.WaterMesh.GPUQuadTree`(기본 꺼짐) | 넣는다. CPU 길 다음 단계다(4.6절) |
| 물 머티리얼 노드와 기본 머티리얼 | 플러그인의 콘텐츠 | 노드는 넣고, 머티리얼은 새로 만든다(5장) |
| 수중 화면 | `UnderwaterPostProcessMaterial`, `EViewWaterIntersection` | 넣는다(6장) |
| 지형 파기와 weight | `AWaterBrushManager`, Landmass | 넣는다. 계산하는 곳이 다르다(7장) |
| 구(pontoon) 부력 | `UBuoyancyComponent` | 넣는다(8장) |
| 물체 모양대로 계산하는 부력 | `Buoyancy` 플러그인 | 넣는다(8장) |
| 강 얕은 물의 모의와 굽기 | `AShallowWaterRiver`, `UBakedShallowWaterSimulationComponent` | 넣는다(9장) |
| 플레이어 둘레의 얕은 물 | `UShallowWaterSubsystem` | 넣는다(9장) |
| FFT 바다 잔물결 | `UFFTOceanPatchSubsystem` | 넣는다(9장) |
| 물의 HLOD | `UWaterBodyHLODBuilder` | 넣는다(2.9절) |
| 효과에서 물 읽기 | `UNiagaraDataInterfaceWater` | 뒤로 미룬다. Plume의 데이터 포트로 넣는다(11.4절) |
| 물 그림자(caustics) 굽는 액터 | `ACausticsGeneratorActor`(편집기) | 뒤로 미룬다. UE의 본체가 Blueprint 콘텐츠라 옮길 코드가 없다 |
| 물 예제와 시험 맵 | `WaterExtras` | 넣지 않는다. 보기 장면은 새로 만든다(11.1절) |
| PCG, MeshPartition과 잇기 | `PCGWaterInterop`, `MeshPartitionWater` | 넣지 않는다. 바탕이 되는 기능이 Rocks에 없다 |
| `UWaterTerrainComponent` | 물 정보 텍스처에 바닥을 그리는 컴포넌트 | 넣는다(4.3절) |

UE의 물 플러그인 셋은 모두 실험 기능이고 기본으로 꺼져 있다. 그래서 착수할 때마다 그 시점의 UE 소스와 다시 대조한다(카탈로그 CD20).

## 1.3 이름

컴포넌트 이름은 컴포넌트 카탈로그 9.4절이 UE와 같은 이름으로 정했다. 나머지는 하는 일을 적는 이름이다.

| Rocks | UE | 뜻 |
|---|---|---|
| `WaterBodyComponent`, `WaterBodyRiverComponent`, `WaterBodyLakeComponent`, `WaterBodyOceanComponent`, `WaterBodyCustomComponent` | `UWaterBody…Component` | 물 하나 |
| `WaterBodyActor`와 종류마다의 파생 | `AWaterBody…` | 물 바디를 가진 액터 |
| `WaterSplineComponent` | `UWaterSplineComponent` | 물의 윤곽(호수, 바다)이나 가운데 선(강) |
| `WaterSplinePointData` | `UWaterSplineMetadata` | 점마다의 깊이, 폭, 유속, 소리 세기 |
| `WaterBodyIsland` | `AWaterBodyIsland` | 물에서 뺀 땅 |
| `WaterExclusionVolume` | `AWaterBodyExclusionVolume` | 물로 치지 않는 공간(배 안, 물속 굴) |
| `WaterZone` | `AWaterZone` | 함께 그리는 물의 구역 |
| `WaterMeshComponent` | `UWaterMeshComponent` | 구역의 수면 타일 |
| `WaterTerrainComponent` | `UWaterTerrainComponent` | 지형이 아닌 바닥을 물에 알리는 표시 |
| 물 정보 텍스처 | Water Info Texture | 유속, 수면 높이, 바닥 높이를 위에서 내려다본 텍스처 |
| `WaterWavesAsset`, `WaterWaves`, `GerstnerWaterWaves` | `UWaterWavesAsset`, `UWaterWavesBase`, `UGerstnerWaterWaves` | 파도의 설정 |
| `WaterWorldSubsystem` | `UWaterSubsystem`, `FWaterBodyManager` | 월드의 물 목록, 물의 시각, 질의 |
| `WaterCarvingLayer` | `AWaterBrushManager` | 지형을 파는 편집 layer |
| `BuoyancyComponent` | `UBuoyancyComponent` | 구 몇 개로 뜨는 물체 |
| `BuoyancySubsystem` | `UBuoyancySubsystem` | 모양대로 뜨는 모든 물체 |
| `BakedShallowWaterSimulationComponent` | 같음 | 구운 얕은 물 |
| `ShallowWaterRiver` | `AShallowWaterRiver` | 강의 모의와 굽기 |
| `ShallowWaterSubsystem` | `UShallowWaterSubsystem` | 플레이어 둘레의 얕은 물 |
| `OceanRippleSubsystem` | `UFFTOceanPatchSubsystem` | 먼바다의 잔물결 텍스처 |

## 1.4 플러그인과 엔진의 경계

물은 플러그인 셋이다. 셋 다 `Engine/Plugins/Runtime/` 아래에 둔다. UE와 같이 나눴고, 기대는 방향도 같다.

| 플러그인 | 모듈(종류) | 기본 | 기대는 플러그인 |
|---|---|---|---|
| `Water` | `Water`(Runtime), `WaterRender`(ClientOnly), `WaterMaterial`(UncookedOnly), `WaterTools`(Developer, 편집 자료 필요), `WaterEditor`(Editor, PostEngineInit) | 꺼짐 | — |
| `WaterBuoyancy` | `WaterBuoyancy`(Runtime) | 꺼짐 | `Water` |
| `WaterSimulation` | `WaterSimulation`(Runtime), `WaterSimulationRender`(ClientOnly), `WaterSimulationEditor`(Editor, PostEngineInit) | 꺼짐 | `Water` |

- `Water` 모듈은 전용 서버에서도 돈다. 바디, 충돌, 파도, 질의, 구 부력이 여기 있다. 셰이더와 렌더 리소스는 모두 `WaterRender`에 둔다.
- 셰이더 타입을 가진 모듈은 `PostEngineInit`에 싣지 않는다(셰이더 시스템 16.9절).
- `WaterMaterial`은 `RenderTraceMaterial`과 같은 종류(`UncookedOnly`)와 방식으로 머티리얼 노드를 등록한다. `Developer`로 두면 Release가 아닌 게임 타깃에도 들어간다. 쿠킹하는 프로그램 모두에 실려야 너겟 키가 같다.
- Program 타깃은 켤 플러그인을 이름으로 적는다. `RocksStrata`, `RocksCommandlet`(`Programs/Commandlet`), 시험, `Sandbox`, `SandboxSource`에 셋을 모두 적는다. Commandlet에서 빠지면 쿠킹이 `NotFound`로 실패한다.

### 엔진에 넣는 것

다른 기능도 쓰는 것만 엔진에 넣는다. 엔진은 물이라는 이름을 모르고 등록하는 자리만 준다. 다만 이미 엔진에 있는 물 shading model(Single Layer Water)과 머티리얼 문맥의 `Water` 비트는 그대로 엔진에 둔다.

| 번호 | 엔진에 더하는 것 | 자리 | 그 밖에 쓸 곳 | 자세히 |
|---|---|---|---|---|
| WE1 | 플러그인이 프레임 그래프에 pass를 넣는 자리(`SceneFeatureRegistry`)와 게임 lane에서 그 값을 내는 자리 | Renderer, RenderData, WorldIntegration, 호스트 프로그램 | Plume의 격자, 날씨, 사용자 플러그인의 화면 효과 | 6.1절 |
| WE2 | 수면 타일 정점 입력 `SurfaceTile` | MaterialSchema, Engine/Shaders | 눈, 모래처럼 구역을 타일로 덮는 표면 | 6.2절 |
| WE3 | 플러그인이 view에 주는 읽기 전용 자원(버퍼와 텍스처 배열) | Renderer | 머티리얼 노드를 가진 다른 플러그인 | 6.3절 |
| WE4 | 카메라가 매질 안에 있는지의 상태 | RenderData `ViewDesc` | 수중 안개, 수중 소리, 구름과 안개의 차례 | 6.5절 |
| WE5 | Single Layer Water의 빈칸(velocity, prepass, MSAA, 수중) | Renderer | 물 shading model을 쓰는 모든 메시 | 6.4절 |
| WE6 | 지형 brush 단에 CPU 계산을 등록하는 자리(지금은 GPU로 그리는 `TerrainBrush`만) | Terrain, TerrainTools | 길, 절벽처럼 규칙으로 지형을 고치는 다른 기능 | 7.2절 |
| WE7 | 컴포넌트마다의 편집 표시와 손잡이(UE `FComponentVisualizer` 대응), 일반 spline 편집 | EditorFramework | 일반 `SplineComponent`, 카메라 레일, 트리거 | 10.3절 |
| WE8 | `PhysicsVolume`이 아닌 것이 물 볼륨으로 답하는 자리 | World, Gameplay | 기체, 저중력 구역 | 8.5절 |
| WE9 | spline에 점마다의 값을 붙이는 자리 | World | 카메라 레일, 도로의 폭 | 2.3절 |
| WE10 | Bloom의 FFT를 공용 셰이더로 뺌 | Renderer, Engine/Shaders | 다른 FFT 효과 | 9.6절 |
| WE11 | 물리 step 바로 앞에서 Subsystem이 계산하는 자리와, 잠든 몸을 깨우지 않는 힘 | World, Physics | 바람, 자기장, 중력 구역 | 8.2절 |
| WE12 | 고른 지형과 primitive를 직교 view로 그려 깊이를 얻는 기능 | Renderer, WorldIntegration | 눈 쌓임, 미니맵, 비 가림 | 6.1절 |
| WE13 | 실행 중 자리로 묻는 지형 높이와, 지형 component가 들고 나는 알림 | Terrain | 식생, 발자국, 효과 | 4.3절 |
| WE14 | 이 고정 스텝의 서버 tick과, 화면이 보간해 그리는 서버 tick을 읽는 API | NetGame | 재생, 시간에 묶인 퍼즐과 문 | 3.4절 |

### 플러그인을 끄면

물이 든 레벨은 식생과 같은 규칙을 따른다(식생 FL0e): 에디터는 레벨을 읽기 전용으로 열고 플러그인 이름을 알리고, 쿠킹은 실패하고, 게임은 경고한다. `WaterCarvingLayer`는 지형의 편집 layer라서, `Water`를 끄면 지형도 그 layer를 계산하지 못한다. 지형은 저장해 둔 파기 결과를 그대로 쓰고, 입력이 바뀌면 낡은 것으로 표시해 쿠킹을 거절한다(7.2절). 파인 곳이 말없이 메워지지 않는다.

## 1.5 지금 있는 기능과 빈칸

트렁크 c450dfb0dd에서 확인했다.

| 이미 있는 것 | 물이 쓰는 곳 |
|---|---|
| Single Layer Water shading model과 물 pass(렌더러 32.13절) | 수면 셰이딩 |
| `SplineComponent`, `SplineMeshComponent`, 동적 메시 | 바디의 윤곽, 강의 충돌, 정보 메시 |
| 지형의 편집 layer와 CPU 병합, brush 단의 저장과 낡음 판정(지형 18장) | 지형 파기 |
| `ApplyBodyForce` 계열, `ReadKinematics`, `OverlapBody` | 부력 |
| 충돌 프로필 `WaterBodyCollision`(`Engine/Config/Engine.json5`) | 물의 충돌 |
| `CharacterMovementComponent`의 수영 | 물에 들어간 캐릭터 |
| `MaterialParameterCollection`, `PostProcessComponent` | 물의 시각, 수중 화면 |
| `HlodBuilder` 등록 | 물의 HLOD |
| Render graph의 compute와 간접 인자, Bloom의 FFT | 얕은 물과 바다 잔물결 |

| 빈칸 | 메우는 곳 |
|---|---|
| 물 바디, 파도, 질의, 구역, 타일 메시, 부력 | 플러그인(2–5장, 8장) |
| 플러그인이 렌더러에 pass를 넣는 길 | WE1 |
| 물의 velocity와 depth prepass, MSAA view의 물 | WE5 |
| 일반 spline을 편집하는 화면(지형 spline 전용만 있다) | WE7 |
| 격자 유체 | 플러그인(9장). Plume의 격자 포트는 아직 없다 |
