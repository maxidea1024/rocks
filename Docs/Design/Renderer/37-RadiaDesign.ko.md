# 렌더러(Renderer) 설계 — 37. Radia 설계

[목차](README.ko.md)

## 37. Radia 설계(2026-12-13, 개정 319)

Radia는 UE Lumen에 대응하는 Rocks 동적 GI·반사 방식이다(동적 축 값 `DynamicGiMethod::Radia`, 12.2절 계약). 구조는 UE 5.8 Lumen을 따르고 이름은 Rocks식이다(UE 이름은 근거·대응표에만). 이 장은 설계와 단계 나눔·완료 기준이고, 단계마다 구현 전에 세부 절(37.5a…)을 덧붙인다(VoxelConeTracing 36장과 같은 방식).

경로 약어: **L/** = `Engine/Source/Runtime/Renderer/Private/Lumen`, **LS/** = `Engine/Shaders/Private/Lumen`, **DSR** = `DeferredShadingRenderer.cpp`, **ILR** = `IndirectLightRendering.cpp`(UE 5.8 로컬 클론).

### 37.1 근거(UE 5.8 Lumen)

**프레임 순서.**

| 순 | 단계 | UE 함수 | 호출 |
|---|---|---|---|
| 0 | CPU 장면 갱신 작업·광원 모으기(InitViews 중) | `BeginUpdateLumenSceneTasks`(L/LumenSceneRendering.cpp:2016), `BeginGatherLumenLights` | DSR:1967, 1970 |
| 1 | 장면 갱신·card capture | `UpdateLumenScene`(L/LumenSceneRendering.cpp:2545) — card 버퍼, GPU 구동 갱신, capture atlas 할당, card capture draw, 물리 atlas 복사·BC 압축(`UpdateLumenSurfaceCacheAtlas`, L/LumenSurfaceCache.cpp:531) | DSR:2895 |
| 2 | surface cache 조명(직접 → radiosity → 합침) | `RenderLumenSceneLighting`(L/LumenSceneLighting.cpp:216) | DSR:3042(base pass 전) |
| 3 | final gather·반사(base pass 뒤, async compute) | `RenderLumenFinalGather`(L/LumenScreenProbeGather.cpp:2093)·`RenderLumenReflections` | ILR:1039, 1057 / 1173, 1200 |
| 4 | 합성 | `FDiffuseIndirectCompositePS` | ILR:558 |
| 5 | 반투명 GI 볼륨 | `ComputeLumenTranslucencyGIVolume`(final gather 끝) | L/LumenScreenProbeGather.cpp:2164 |
| 6 | 반투명 앞층 반사(선택) | `RenderLumenFrontLayerTranslucencyReflections` | DSR:3996 |

**장면 표현.**
- **mesh card**: 메시마다 축 방향(6) OBB card 최대 12장(`MaxLumenMeshCards`, EngineTypes.h:3059). 빌드 때 축마다 surfel을 만들고(`GenerateSurfelsForDirection`, MeshCardRepresentationUtilities.cpp:350) 군집해(`BuildSurfelClusters` :907) 개수를 줄인다(`LimitClusters` :879) — derived data. heightfield는 경계 card 하나(L/LumenMeshCards.cpp:741–765).
- **surface cache atlas**: 물리 페이지 128 texel(가상 127 + 반 texel 테두리, L/Lumen.h:45–46), card 해상도 단계 8–2048(:47–49), 페이지보다 작은 card는 sub-allocation(:50), card tile 8×8(:53). atlas 4096(`r.LumenScene.SurfaceCache.AtlasSize`, L/LumenScene.cpp:127). 층: depth G16, albedo RGBA8(BC7), normal RG8(BC5), emissive R11G11B10F(BC6H), 직접·간접·최종 조명 R11G11B10F(L/LumenSurfaceCache.cpp:103–106, L/Lumen.cpp:46–52). capture atlas depth R32F(:480). 압축 기본 켬(:27–29).
- **capture 예산**: 프레임당 card capture 300(L/LumenSceneRendering.cpp:104), texel 예산 atlas / 64(:112), 갱신 비율 0.125(:127), card 최대 해상도 512(:157), 쓰지 않는 페이지 유지 256 프레임(:165).
- **software 추적**: 화면(HZB) → mesh SDF(detail, 180 단위까지 — L/LumenDiffuseIndirect.cpp:24, 115) → global SDF(clipmap 4 + 시야 거리만큼 1–2, 최대 6, 해상도 252, 범위 2500 — L/LumenScene.cpp:69–80, GlobalDistanceField.cpp:82–86, 425–446) → radiance cache. 셰이더 `ConeTraceLumenScene`(LS/LumenSoftwareRayTracing.ush:882–889). mesh SDF는 프로젝트 설정 Generate Mesh Distance Fields가 빌드한다(DistanceFieldAtlas.cpp:55–58).
- **하드웨어 RT**: `r.Lumen.HardwareRayTracing`가 기능마다(screen probe·반사·surface cache 그림자·radiosity·radiance cache·반투명 볼륨) SDF 추적을 대체한다. hit에서 surface cache를 읽는다(LightingMode 0 기본, 1·2는 hit lighting — L/LumenHardwareRayTracingCommon.cpp:33–40).

**조명.**
- **surface cache 직접광**: card tile을 광원 tile로 나누고(tile당 광원 8, L/LumenSceneDirectLighting.cpp:89) 그림자는 기존 그림자 맵에서, 맵 밖 texel은 SDF(또는 HWRT) offscreen 그림자(:1292, :1507). 갱신 예산 = atlas / (32 / 갱신 속도)(L/LumenSceneLighting.cpp:40, 561–584).
- **radiosity**: 프레임마다 surface cache에서 한 번 더 튀긴다 — probe 간격 4 texel, 반구 해상도 4, 공간·시간 필터(최대 4 프레임), SH로 적분(L/LumenRadiosity.cpp:28–145, 431–620). 예산 atlas / 64.
- **screen probe gather**: probe 간격 16 px(`DownsampleFactor`), 8×8 octahedral 추적, adaptive probe(0.5), 중요도 표본(조명 history·BRDF PDF), 화면 trace(HZB 50회), 시간 누적(최대 10), 공간 필터(3회), 짧은 거리 AO(½ 해상도), irradiance 변환(octahedral 또는 SH3), 보간·적분, history 재투영(L/LumenScreenProbeGather.cpp:54–340, 2169–2734).
- **radiance cache**: world probe clipmap 4(최대 6), 48³ 격자, 범위 2500, 분포 밑 2, probe 해상도 32 — 쓰인다고 표시된 probe만 할당·추적(L/LumenRadianceCache.cpp:499–1188). screen probe 먼 거리·반투명 볼륨·거친 반사(선택)가 쓴다.
- **반사**: roughness 0.4까지 추적(PPV — Scene.cpp:658), 그 위는 final gather의 거친 반사(0.8까지). tile 분류 → 광선 생성 → 화면 → mesh SDF → global SDF(또는 HWRT) → resolve → 시간(최대 12) → 공간 bilateral(L/LumenReflections.cpp:565–1210).
- **반투명**: froxel GI 볼륨(격자 32 px, 끝 8000 — 36.4e절 VC7a와 같은 배치) + radiance cache, 앞층 반사는 선택.

**지원 범위.** `DoesPlatformSupportLumenGI`(RenderUtils.cpp:2602–2622): SM6(Vulkan·Metal SM5 예외), **forward shading이면 지원 안 함**, mobile 렌더러 없음. 모두 compute(async 선택).

**품질 손잡이(PPV, Scene.cpp:589–659).** Scene Lighting Quality·Scene Detail(0.125–8)·Scene View Distance(20000)·Scene Lighting Update Speed·Final Gather Quality·Final Gather Lighting Update Speed·Max Trace Distance(20000)·Surface Cache Resolution(0.5–1)·Reflection Quality, 그리고 scalability `GlobalIlluminationQuality@0..4`·`ReflectionQuality@*`(BaseScalability.ini:318–553).

### 37.2 Rocks 설계(결정 — 권장안)

- **방식 자리.** `DynamicGiMethod::Radia`와 반사 방식 `ReflectionMethod::Radia`(35장 결정 표)다. 결정은 계획 14.3절 낮춤 순서(RayTraced → Radia → VoxelConeTracing → None)이고 `IndirectLightingCaps`에 `radiaImplemented`(RD6부터 참)·`radiaDevice`를 둔다. 구현 전에는 지금처럼 `NotImplemented`로 낮춘다.
- **두 경로(계획 14.3절·01-Decisions GI 행).** UE Lumen은 forward shading에서 꺼지지만(RenderUtils.cpp:2602–2622) Rocks는 두 경로가 같은 GI를 소비한다. 확산 GI·AO(final gather)는 VoxelConeTracing처럼 Forward+는 깊이 재구성 법선(30.4절 규칙)으로 prepass 뒤·base pass 전에 돌려 base pass가 `indirectIrradiance`·화면 AO로 읽는다(prepass 끔은 Info 한 번 뒤 Radia 없이). 반사는 roughness가 base pass 전에 없어 Deferred만이다 — Forward+는 반사 capture·sky·Forward+ SSR(34.2절)로 그린다(VC6과 같은 주의, UE는 forward 자체가 없다).
- **장치.** compute·3D storage·typed UAV load·텍스처 배열이 있는 backend(D3D12·Vulkan·Metal·D3D11)다. OpenGL ES는 compute image 4개·텍스처 16개 한도 때문에 `radiaDevice` 거짓으로 낮춘다(UE도 mobile 렌더러 Lumen 없음 — 주의). async compute는 RD10 뒤 선택이다(처음은 graphics queue).
- **장면 표현은 software 먼저.** 하드웨어 RT 경로는 `RayScene`(계획 14.4절 별도 스펙) 뒤 RD11이다. software 추적은 UE와 같은 층(화면 → mesh SDF → global SDF → radiance cache)이다.
- **mesh SDF(에셋 빌드).** 정적 메시 쿠킹이 UE sparse 거리장 형식(brick 8³, 고유 7³ + 테두리 1, mip 3 — UE `FDistanceFieldVolumeData`)으로 만든다. 해상도는 `MeshBuildSettings::distanceFieldResolutionScale`, 양면은 `generateDistanceFieldAsIfTwoSided`, 대체 메시는 `StaticMesh::distanceFieldReplacementMesh`(이미 보존한 필드)다. 프로젝트 설정 `generateMeshDistanceFields`(UE `r.GenerateMeshDistanceFields`)가 켜야 빌드하고, 없으면 Radia는 사유 `NoMeshDistanceFields`로 낮춘다(조용한 대체 금지 — Info 한 번). 런타임은 장면 거리장 brick atlas(3D R8 — UE와 같은 정규화 거리)와 객체 표(경계·변환·mip 페이지)를 GPU Scene처럼 갱신한다. 이름은 Radia가 아닌 일반 이름 `MeshDistanceField`·`DistanceFieldScene`(09장 거리장 그림자·AO도 쓴다).
- **global SDF.** 카메라 중심 clipmap 4(+ 시야 거리로 최대 6), 해상도 252, 범위 2500 cm, 페이지 단위 부분 갱신(움직인 객체 경계·scroll) — UE `GlobalDistanceField`와 같은 구조, 이름 `GlobalDistanceField`(일반).
- **mesh card(에셋 빌드).** 쿠킹이 메시마다 card 최대 12장(축 6방향 OBB)을 UE 규칙(surfel → 군집 → 개수 제한)으로 만든다(`MeshCardBuild` 형식 — 경계·mostlyTwoSided·card 배열). 런타임 `RadiaScene`이 인스턴스마다 card를 올리고, heightfield는 경계 card 하나다.
- **surface cache.** `RadiaSurfaceCache` — 물리 페이지 128(가상 127), card 해상도 단계 8–2048, sub-allocation, atlas 4096. 층 형식은 처음 비압축(depth R16Unorm, albedo RGBA8, normal RG8, emissive RGBA16Float — R11G11B10이 storage로 안 되는 backend를 피함, 조명 셋 R11G11B10Float 또는 RGBA16Float — 장치 storage 능력으로 고르고 Info로 남긴다), BC 압축(albedo BC7·normal BC5·emissive BC6H)은 RD10이다. card capture는 머티리얼 pass `MeshPass::RadiaCardCapture`(VoxelMaterial처럼 공유 slot + 전용 VS·PS — albedo·normal·emissive·depth MRT)이고 예산은 UE 기본(300 card·texel atlas/64·갱신 0.125·최대 512).
- **조명.** surface cache 직접광(광원 tile·그림자 맵 + offscreen SDF 그림자), radiosity(probe 4·반구 4·SH·시간 4), 합침(직접 + 간접 × albedo + emissive). 갱신 예산·페이지 우선순위(feedback)는 UE 기본이다.
- **final gather.** screen probe gather — UE 기본(16 px, octahedral 8, adaptive 0.5, 중요도 표본, 화면 trace, mesh SDF 180, global SDF, radiance cache fallback, 시간 10·공간 3, 짧은 거리 AO ½, octahedral irradiance). 출력은 12.2절 screen-space 제품 `IndirectDiffuse`(Deferred 조명 합성 — VoxelConeTracing 화면 irradiance와 같은 자리, `ForwardLightResources::indirectIrradiance`)이고 AO는 화면 AO 자리를 대체한다(12.2절 AO 규칙).
- **radiance cache.** `RadiaRadianceCache` — clipmap 4, 48³, 범위 2500, 분포 2, probe 32, 쓰인 probe만.
- **반사.** `RadiaReflections` — roughness 0.4까지 추적, 그 위는 final gather 거친 반사(0.8까지), 화면 → SDF, resolve·시간 12·공간 bilateral. 출력은 screen-space 제품 `IndirectSpecular`(Deferred `ReflectionEnvironmentPixel`이 SSR·voxel 반사 층과 같은 자리로 얹는다 — 36.4d절).
- **반투명.** 36.4e절 VC7a froxel 배치·`ForwardVoxelTranslucencyDiffuse` 표본을 그대로 쓰고 볼륨을 global SDF + radiance cache로 채운다(UE와 같은 공간·시간 필터는 RD9). 앞층 반사는 선택(UE 프로젝트 설정)으로 RD9 뒤.
- **설정.** CVar `render.radia.*`(UE `r.Lumen.*`·`r.LumenScene.*` 기본값, 대응표 37.6절), view 손잡이는 `PostSettings`의 `radiaSceneLightingQuality`·`radiaSceneDetail`·`radiaSceneViewDistance`·`radiaSceneLightingUpdateSpeed`·`radiaFinalGatherQuality`·`radiaFinalGatherLightingUpdateSpeed`·`radiaMaxTraceDistance`·`radiaSurfaceCacheResolution`·`radiaReflectionQuality`·`radiaMaxRoughnessToTraceReflections`(UE PPV 기본), 품질 묶음은 CVarGroup `gi_quality@0..4`·`reflection_quality@*`(CVar 장 — UE scalability 값).
- **결정성·시험.** VoxelConeTracing처럼 단계마다 CPU 참조(double)와 GPU readback을 대조한다: SDF·card는 빌드 결과 golden과 불변식, 추적은 같은 표본 순열의 CPU 추적, 필터는 같은 입력의 CPU 필터, 시간 누적은 history readback으로 한 프레임 식을 대조(VC7b 방식). 장면은 Sandbox 장면 G 계열(장면 V와 같은 상자 방)에 새 장면 R2(Radia)를 둔다.

### 37.3 나눔

| 단계 | 내용 | 선행 |
|---|---|---|
| RD1 | mesh SDF 빌드(쿠킹 — sparse brick·mip, 양면·대체 메시·해상도 배율), 형식·golden, 프로젝트 설정·낮춤 사유 | — |
| RD2 | 장면 거리장(brick atlas·객체 표 GPU 갱신)과 global SDF clipmap(부분 갱신·scroll), 추적 함수(CPU 짝) | RD1 |
| RD3 | mesh card 빌드(쿠킹), `RadiaScene`·surface cache 할당(페이지·sub-allocation·해제), card capture pass(`MeshPass::RadiaCardCapture`) | RD1 |
| RD4 | surface cache 직접광(광원 tile·그림자 맵·offscreen SDF 그림자)·합침 | RD2·RD3 |
| RD5 | radiosity(probe·SH·시간)·갱신 예산·feedback 우선순위 | RD4 |
| RD6 | screen probe gather(배치·추적 — 화면·SDF·global·surface cache 표본, 필터, 적분) + 합성·방식 결정(`radiaImplemented`) | RD5 |
| RD7 | radiance cache(쓰인 probe·clipmap)와 screen probe fallback·짧은 거리 AO | RD6 |
| RD8 | 반사(추적·resolve·시간·공간)와 거친 반사 fallback | RD7 |
| RD9 | 반투명 GI 볼륨(global SDF + radiance cache·필터 — 47장 HV4 이종 볼륨 간접광도 읽는다, 개정 487), 앞층 반사(선택) | RD7 |
| RD10 | 품질 손잡이·CVarGroup·BC 압축·async compute·비용 측정 | RD8·RD9 |
| RD11 | 하드웨어 RT 경로(`RayScene` 뒤 — 기능마다 대체, hit lighting 모드) | RayScene 스펙 |

### 37.4 완료 기준

- 단계마다 형식 넷(D3D12·D3D11·Vulkan software — OpenGL ES는 낮춤 사유 확인)에서 CPU 참조 대조 어긋남 0(이산 판정 비율 상한 안)과 공허 방지 하한(빛 받은 픽셀·셀 수 등).
- RD6부터 장면 R2 두 view가 Radia로 결정되고 두 경로 확산 GI가 같은 CPU 참조와 맞는다(Forward+ 반사는 Info 한 번 뒤 없음).
- 빌드 산출물(SDF·card)은 golden byte 고정과 해시, 쿠킹 형식 버전을 올리면 TestContent 재쿠킹.
- 비용은 RD10에서 구간별(trace·filter·capture) 측정을 남긴다.

### 37.5 단계 세부

(단계마다 구현 전에 37.5a…로 덧붙인다.)

### 37.6 대응표(UE → Rocks)

| UE | Rocks |
|---|---|
| Lumen | Radia |
| Lumen Scene / `FLumenSceneData` | `RadiaScene` |
| Surface Cache | `RadiaSurfaceCache` |
| Mesh Cards / `FMeshCardsBuildData` | `MeshCardBuild`(에셋)·`RadiaMeshCards` |
| Mesh Distance Field / `FDistanceFieldVolumeData` | `MeshDistanceField` |
| Global Distance Field | `GlobalDistanceField` |
| Screen Probe Gather | `RadiaScreenProbeGather` |
| Radiance Cache | `RadiaRadianceCache` |
| Lumen Reflections | `RadiaReflections` |
| Translucency GI Volume | `RadiaTranslucencyVolume` |
| `r.Lumen.*` / `r.LumenScene.*` | `render.radia.*` |
| PPV Lumen* | `PostSettings::radia*` |
