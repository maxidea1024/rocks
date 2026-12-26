# Ignis — 1. 범위·목표·이름

[목차](README.ko.md)

## 1. 범위·목표·이름

### 1.1 목표

Ignis는 Rocks의 정적 조명 베이커다. UE 5.8의 CPU Lightmass(`UnrealLightmass` 프로그램)와 GPU Lightmass(플러그인)가 하는 일을 **한 기능 안의 두 백엔드**로 제공한다. 사용자는 프로젝트·World 설정이나 명령 인자로 CPU 또는 GPU를 고른다. 두 백엔드는 같은 입력(`BakeScene`)과 같은 추정식(7장)을 쓰므로 결과는 같은 값으로 수렴한다. 비트까지 같지는 않고, 통계 대조로 확인한다(13장).

완료는 다음 흐름이 사람 손 없이 시험으로 통과하고, Strata 화면에서도 같은 결과가 나오는 것이다.

1. Strata에서 Static 메시·광원·sky light가 있는 레벨을 열고 Build Lighting을 누른다(또는 commandlet `bake-lighting`을 돌린다).
2. Ignis가 레벨을 `BakeScene`으로 고정하고, 별도 프로세스 `IgnisWorker`가 CPU 또는 GPU로 굽는다. 진행·남은 작업이 보이고 취소할 수 있다.
3. 결과는 레벨 패키지 옆의 `LevelLightingData` 에셋으로 원자적으로 게시된다. 실패·취소·worker crash면 게시하지 않고, 이전 결과가 그대로 남는다.
4. 렌더러가 Forward+·Deferred 두 경로에서 라이트맵·정적 그림자 mask·볼륨 라이트맵을 표본한다. 이동 객체는 볼륨 라이트맵으로 간접광을 받는다.
5. 메시·광원·머티리얼·설정을 고치면 레벨이 stale로 표시된다. 다시 구우면 결과가 갱신된다.
6. 쿠킹한 게임이 같은 영상을 낸다. D3D11·D3D12·Vulkan·GLES 모두 같은 데이터를 쓴다. GPU 백엔드는 굽는 쪽에만 필요하고, 게임 실행에는 필요 없다.

### 1.2 들이는 것

- **입력 고정**: 레벨에서 정적 조명에 참여하는 메시·광원·하늘·머티리얼 값·설정을 불변 snapshot(`BakeScene`)으로 만들고, 내용 해시로 revision을 정한다(4장).
- **라이트맵 배치**: 메시 빌드의 라이트맵 UV 생성(UE `FLayoutUV`와 같은 일 — `MeshTools`), 인스턴스별 해상도, texel density, atlas packing(5장).
- **머티리얼**: Material IR을 CPU에서 평가해 굽기용 표면 데이터(albedo·emissive·opacity·법선)를 만드는 `BakeMaterialProfile`(6장).
- **계산**: texel·볼륨 표본점마다 path tracing으로 직접광·간접광·정적 그림자·하늘 가림을 구한다. CPU는 Embree, GPU는 inline ray query를 쓴다(7·8장).
- **출력**: 방향성 라이트맵(HQ·LQ), Stationary 광원 정적 그림자 mask(4채널), 하늘 가림, 볼륨 라이트맵 벽돌(이동 객체·투명용)(9장).
- **후처리**: 무효 texel 채우기·denoise·여백·인코딩·mip·dilation·압축(10장).
- **런타임 계약**: 렌더러 RS7e가 읽는 데이터·상수·GPU Scene 칸, 정책 선택, 이중 가산 금지, invalidation(11장).
- **작업 흐름**: 에디터 Build Lighting과 진행 중 미리보기(progressive — 12.7절), headless commandlet, 진행·취소·재개, 원자 게시, stale 표시, density·chart·validity 시각화(12장).

### 1.3 미루는 것

| 항목 | 미루는 이유 | 단계 |
| --- | --- | --- |
| 분산 bake(UE Swarm 대응) | 단일 기계 worker 프로세스가 먼저다. 입력이 직렬화된 `BakeScene`이라 나중에 원격 worker로 보낼 수 있다 | IG-D(14장) |
| 조명 시나리오(낮·밤 등 여러 결과 중 한 벌 선택 — UE Lighting Scenario) | 계획 14.10절이 M5·M6 범위로 둔다. 여러 벌을 섞는 혼합은 하지 않는다(IGD23 — 사용자 결정) | IG-S |
| adaptive probe volume(Unity APV 같은 자동 밀도) | 볼륨 라이트맵(UE와 같은 벽돌 세분)이 먼저다 | IG-S |
| 반사 capture를 bake 때 찍어 저장 | Rocks는 반사 capture를 실행 중에 찍는다(Renderer 30.3절). 라이트맵이 화면에 나오면 capture에도 반영된다 | 하지 않음(11.7절) |
| precomputed visibility(UE `PrecomputedVisibility.cpp`) | 조명이 아닌 가시성 기능이다 | 범위 밖 |
| indirect lighting cache(UE `VLM_SparseVolumeLightingSamples`, `LMP_CACHED_*`) | UE 5.8의 옛 방식이다. 기본은 볼륨 라이트맵이다(IGD16) | 하지 않음 |
| 가상 텍스처 라이트맵(UE `r.VirtualTexturedLightmaps`, 기본 꺼짐) | 라이트맵을 가상 텍스처 page로 내보내는 선택 경로다. Rocks 가상 텍스처 시스템 스펙이 생길 때 그 스펙과 함께 단계로 더한다. 데이터 계산은 같고 담는 방식만 다르다 | 가상 텍스처 스펙 뒤 |
| GPU Lightmass `BakeWhatYouSee` 모드(보이는 가상 텍스처 tile만 굽고 Save로 저장) | 가상 텍스처 feedback이 고르는 tile·mip이 기반이다. 위 가상 텍스처 라이트맵과 같은 기반을 쓴다. 전체 굽기의 진행 중 미리보기(12.7절)는 이 기반이 필요 없어 지금 범위다 | 가상 텍스처 스펙 뒤 |
| Terrain·인스턴스 메시(ISM)·Polyte 메시 대상 | 기본 Static 메시가 먼저다. 데이터 형식은 처음부터 인스턴스별 배치를 받게 둔다(9.2절) | IG10 |

### 1.4 이름

Ignis는 기능과 모듈 이름이다. 데이터 필드·컴포넌트·명령처럼 하는 일을 서술하는 이름은 서술형으로 짓는다(사용자 결정 2026-12-16 — `bake-lighting`·`LightBakePortal`은 그대로).

| Rocks | UE 5.8 | 뜻 |
| --- | --- | --- |
| Ignis | Lightmass(CPU)·GPU Lightmass | 정적 조명 베이커 기능 |
| `Ignis` 모듈(Developer) | `UnrealEd`의 `Lightmass`·`StaticLightingSystem` 폴더 | snapshot 추출·배치·머티리얼 굽기·후처리·게시 |
| `IgnisCpu`·`IgnisGpu` 모듈(Developer) | `UnrealLightmass` 프로그램, `GPULightmass` 플러그인 | 두 백엔드 |
| `IgnisWorker` 프로그램 | `UnrealLightmass.exe` | 굽기를 실행하는 자식 프로세스 |
| `StaticLighting` 모듈(Runtime) | `Engine`의 `LightMap`·`ShadowMap`·`PrecomputedVolumetricLightmap`·`MapBuildDataRegistry` | 런타임 데이터 타입과 에셋 |
| `LevelLightingData` | `UMapBuildDataRegistry`(`_BuiltData` 패키지) | 레벨 하나의 굽기 결과 에셋 |
| `BakeScene` | Lightmass 내보내기(`FLightmassExporter`) 결과 | 굽기 입력 불변 snapshot |
| `LightmapUvLayout` | `FLayoutUV` | 라이트맵 UV 생성(메시 빌드) |
| `BakeMaterialProfile` | `FLightmassMaterialRenderer`(머티리얼을 텍스처로 렌더) | 머티리얼 → 굽기용 표면 데이터 |
| 방향성 라이트맵 | `FLightMap2D`(HQ·LQ) | 간접광(+ Static 광원 직접광) 계수 텍스처 |
| 정적 그림자 mask | `FShadowMap2D`(distance field shadow) | Stationary 광원의 미리 구운 그림자 |
| 볼륨 라이트맵 | Precomputed Volumetric Lightmap | 공간 벽돌의 SH 계수(이동 객체·투명) |
| `LightBakeSettings`(World·primitive·광원) | `FLightmassWorldInfoSettings`·`FLightmassPrimitiveSettings`·`FLightmassLightSettings` | 굽기 설정 |
| `MaterialLightBakeSettings`(있음) | `FLightmassMaterialInterfaceSettings` | 머티리얼 굽기 설정(DiffuseBoost 등) |
| `LightBakePortal`(ComponentCatalog CD6) | `ULightmassPortalComponent` | 하늘 표본을 창으로 모으는 굽기 전용 상자 |
| commandlet `bake-lighting` | `-run=ResavePackages -buildlighting` 등 | headless 굽기(계획 14.10절의 `rocks bake lighting`) |

런타임 축 `StaticLighting::Baked`(계획 14.3절)와 그리기별 바인딩 `PrecomputedLighting`(Renderer 15장)은 그대로다. 축·자리를 뜻하는 일반 이름이다.

### 1.5 용어

| 용어 | 뜻 |
| --- | --- |
| 굽기 인스턴스 | 라이트맵을 받는 primitive 하나의 LOD 하나(Static 메시 컴포넌트 하나 — LOD 규칙 4.1절). UE의 "static lighting mapping" |
| 라이트맵 할당 | 굽기 인스턴스 하나가 atlas에서 받은 사각형(크기·위치·scale·bias) |
| chart | 라이트맵 UV에서 서로 이어진 삼각형 묶음. 다른 chart와 겹치지 않고 padding으로 떨어진다 |
| texel 표본점 | 라이트맵 texel 하나가 덮는 표면 위 점(들). 위치·법선·덮음 비율을 가진다(7.2절) |
| 표면 데이터 | 머티리얼을 굽기 공간에 평가한 albedo·emissive·opacity·법선(6장) |
| 항 | 결과의 구성 요소: 직접광(Static 광원)·간접광·정적 그림자(Stationary 광원별)·하늘 가림 |
| 수렴 | texel마다 표본 수가 목표에 닿음. 진행률의 단위다 |
| stale | 현재 입력 지문(11.3.1·12.5절)이 게시된 결과의 지문과 다름 |

### 1.6 UE 경로 약어

UE 5.8.4 원본(로컬 클론 `c:\github\UnrealEngine`, commit `f45729c0b6f0`) 경로는 아래 약어로 쓴다.

| 약어 | 경로 |
| --- | --- |
| `EN/` | `Engine/Source/Runtime/Engine/` |
| `R/` | `Engine/Source/Runtime/Renderer/Private/` |
| `SH/` | `Engine/Shaders/Private/` |
| `ED/` | `Engine/Source/Editor/UnrealEd/Private/` |
| `LM/` | `Engine/Source/Programs/UnrealLightmass/Private/` |
| `GL/` | `Engine/Plugins/Experimental/GPULightmass/Source/GPULightmass/Private/` |
| `GLS/` | `Engine/Plugins/Experimental/GPULightmass/Shaders/Private/` |
| `MUC/` | `Engine/Source/Runtime/MeshUtilitiesCommon/` |

### 1.7 다른 문서와의 관계

- 요구의 근거: [전체 구현 계획](../EngineImplementationPlan.ko.md) 14.3절(GI 두 축)·14.10절(라이트맵 베이킹·프로브, LT01–LT06).
- 런타임 소비: [렌더러](../Renderer/12-GlobalIllumination.ko.md) 12.1절, [RS7 설계](../Renderer/30-RS7Design/30.06-BakedLighting.ko.md) RS7e, [엔진 셰이더](../EngineShaders/04-Areas/04.14-StaticLighting.ko.md) A14(SL9).
- 머티리얼 입력: [머티리얼 시스템](../MaterialSystem/README.ko.md) 6장 IR(CPU bake가 IR을 소비 — 결정 MD2), 19.12절 `lightBakeSettings`·`LightBakePassSwitch`.
- 메시 설정: [메시·애니메이션 에셋](../MeshAnimationAssets/README.ko.md)의 `generateLightmapUVs`·`minLightmapResolution`·`srcLightmapIndex`·`dstLightmapIndex`(보존 설정 → 5장에서 빌드), 컴포넌트 `overrideLightMapRes`·`overriddenLightMapRes`([엔진 런타임](../EngineRuntime/30-MeshComponents.ko.md) 30장).
- 저장: [레벨 패키지](../LevelPackage/README.ko.md)(레벨과 결과 에셋의 관계는 이 문서 9.6절, 레벨 패키지 쪽 개정은 14.3절), [에셋 시스템](../AssetSystem/README.ko.md)(쿠킹·bulk).
- 진행·취소·자식 프로세스: [진행 보고](../ProgressReporting/README.ko.md)(`ProgressTaskHandle`·`CancelToken`·`ChildProgressReader`).
- 하드웨어 ray tracing: 계획 14.4절 `RayScene`은 렌더러 몫이다. Ignis GPU 백엔드는 그보다 낮은 Graphics 층의 최소 API(가속 구조·compute ray query)만 요구한다(8.3절).
