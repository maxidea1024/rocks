# 렌더러(Renderer) 설계 — 36. VoxelConeTracing 설계(SVOTI 형태 동적 GI)

[목차로](README.ko.md)

## 36. VoxelConeTracing 설계(2026-12-13, 개정 297)

계획 14.3절 동적 GI 방식 `VoxelConeTracing`(SVOTI 형태 — 같은 voxel 구조로 간접 확산·반사, 큰 규모 AO, 하늘 차폐, 태양 bounce를 다룬다)의 설계다. UE 5.8에는 대응 방식이 없어 공개 자료를 근거로 자체 설계한다. 12절(간접광 입력 계약)·35절(RS11 방식 결정·배율)에 붙는다.

### 36.1 근거

출처: [D5] CRYENGINE 5 문서 "Voxel-Based Global Illumination (SVOGI)"(docs.cryengine.com …/pages/25535599), [D5P] CE5 Environment Editor "Total Illumination·Total Illumination Advanced"(…/pages/56658466), [D5T] CE5 "Environment Editor part 3 — SVOGI and Ambient Light"(…/pages/56660088), [D3U] CE3.8 "Voxel-Based Global Illumination Updates", [S] CRYENGINE source-available 미러(5.1 시기 `Cry3DEngine/SVO/*`, Community Edition `RenderDll/.../D3D_SVO.cpp`·셰이더 `Total_Illumination*.cfx/cfi`, `TimeOfDayConstants.cpp`, `SceneTreeCVars.inl` — **라이선스상 근거로만 읽고 코드는 옮기지 않는다**), [C11] Crassin 외, "Interactive Indirect Illumination Using Voxel Cone Tracing", Pacific Graphics 2011(research.nvidia.com GIVoxels-pg2011). "SVOTI(Sparse Voxel Octree Total Illumination)" 풀이는 80.lv 인터뷰(2015)이고 엔진 묶음 이름은 "Total Illumination"(`e_svoTI_*`)이다.

- **범위(CE).** 동적 간접 bounce, 정적 지오메트리의 큰 규모 AO·간접 그림자, bake 없음[D5]. 통합 모드[D5P, S]: 0 = AO + 태양 bounce(opacity만 voxel, 태양·projector 1 bounce — 빛은 shadow map(RSM)에서 직접 표본, 동적 물체도 bounce, 확산만), 1 = 확산 GI(albedo·normal·radiance 층 voxel, 태양·semi-static 광원 2 bounce, ambient specular는 확산 GI 세기로 변조 — 실험적), 2 = 확산 + 반사 모두 cone trace(매우 실험적). 5.6 기준 권장은 0[D5T].
- **구조(CE).** CPU sparse octree(2×2×2 노드 pool), 노드마다 16³ brick(`VOX_BRICK_TEXRES 16`), brick atlas 128³·256³ 3D 텍스처, 거리 LOD(`VoxelizationLODRatio`), 카메라 반경 70 m 갱신, 정적 메시 CPU 비동기 voxel화(+ GPU 근거리 3축 voxel화), 프레임당 brick 갱신 예산(`e_svoMaxBrickUpdates` 8)[S]. 채널: opacity(기본), 모드 1–2 albedo·normal, bounce 층 radiance(RGB0–4), 동적 광원[S].
- **조명(CE 모드 1–2).** brick 지움 → 대기 주입 → 정적 직접광(태양·RSM·정적 광원) → 전파(bounce 1→2→3, SVO에 캐시) → 카메라 근처 동적 직접광(1 bounce)[S].
- **추적(CE).** 화면 half-res(`ResScaleBase` 2) 픽셀마다 cone 1(반구 kernel 512방향을 16×16 타일·2프레임으로 회전 — half-res kernel 128), 반사 kernel 32(8), 반사 lobe 지수 exp2(10 × smoothness + 1)(≥ 0.95면 정반사 방향), 확산 cone 폭 1/`DiffuseConeWidth`(기본 24), brick 안 step = voxel 0.125–0.5배, 근거리 screen-space depth trace 혼합, demosaic·시간 필터(`TemporalFilteringBase` 0.25)·upscale[S]. 기본값: `ConeMaxLength` 12 m, `InjectionMultiplier` 1, `SkyColorMultiplier` 1, `SpecularAmplifier` 1, `DiffuseBias` 0.05, `NumberOfBounces` 1, `Saturation` 0.8, `e_svoMinNodeSize` 8 m(최소 voxel 0.5 m), `e_svoVoxelPoolResolution` 128, `MinVoxelOpacity` 0.1, `EmissiveMultiplier` 4[S].
- **한계(CE).** 모드 1–2에서 동적 물체는 GI를 받기만 한다, forward 요소(입자·물) 미적용, bounce 1–2프레임 지연, 순간이동 뒤 몇 초 안정화, ghosting·누광·noise[D5].
- **기법(C11).** 포인터 sparse octree + 3³ brick(voxel 중심을 노드 모서리에 — border 없이 trilinear), 3축 래스터 voxel화, MIP은 3³ Gaussian, 색은 opacity premultiplied, 이방성 voxel(6방향, 1.5배 메모리), light-view map 픽셀을 photon으로 leaf에 atomic splat, cone 추적은 반경에 맞는 level을 quadrilinear로 읽고 전방 누적 c ← αc + (1 − α)α₂c₂, α ← α + (1 − α)α₂, step 보정 α′ = 1 − (1 − α)^(d′/d), 확산 cone ~5개(측정은 3 확산 + 1 반사 10°), AO는 같은 추적에 1/(1 + λr) 감쇠.

### 36.2 Rocks 설계(결정 — 권장안)

- **구조: sparse brick clipmap.** CE의 CPU octree 대신 카메라 중심 clipmap 단계 L(기본 4)마다 페이지 격자 P³(기본 8³)을 두고, 페이지마다 16³ brick(CE와 같은 크기)을 brick atlas(3D 텍스처 — 기본 128³, 설정 256³)에 sparse로 할당한다(빈 페이지는 brick 없음). 단계 k의 voxel 크기는 최소 voxel(기본 50 cm — CE `MinNodeSize` 8 m ÷ 16)의 2^k배다. 이유: Rocks 렌더러에는 CPU 메시 사본이 없고(GPU 전용 — CE CPU voxel화를 옮길 수 없다), 이웃 표본·단계 사이 MIP이 octree pointer 추적보다 단순하며, 카메라 거리 LOD는 CE `VoxelizationLODRatio`와 같은 역할을 단계가 한다. 카메라가 페이지 하나 넘게 움직이면 그 단계를 페이지 단위로 scroll(toroidal)하고 새 페이지만 다시 voxel화한다.
- **voxel화: compute(opacity) + slice 래스터(재질 — 모드 1–2).** 셰이더 형식은 storage 쓰기를 compute에만 정의한다(DeviceCaps `pixelStores`는 판단용 — PS storage 쓰기 경로 없음, 셰이더 시스템은 스펙 단계). 그래서 opacity는 compute가 메시 버퍼(위치·index — `ShaderRead|Raw` 용도, RS12 GPU skinning도 쓴다)를 읽어 삼각형마다 brick voxel 상자와의 겹침(분리축 판정 — Akenine-Möller)을 보고 brick atlas(RGBA8 3D storage 텍스처 — OpenGL ES image 형식, r = opacity)에 쓴다(CE 모드 0이 opacity만 쓰는 것과 같은 범위). 모드 1–2의 albedo·normal·emissive는 머티리얼 결과라 VC4에서 brick slice마다 3축 직교 view로 render target에 래스터화하고 compute로 brick에 모은다(PS storage 쓰기 없이). 모든 인스턴스를 voxel화하고(CE 모드 1–2 "동적 물체는 받기만"보다 넓다), 인스턴스 추가·삭제·변환이 닿은 페이지를 dirty로 두어 프레임당 brick 갱신 예산(기본 8 — CE `MaxBrickUpdates`) 안에서 다시 만든다. 페이지 표는 단계별 P³ 칸(brick 번호 또는 없음 — R32Uint 3D 텍스처, CPU `VoxelClipmap`이 프레임마다 올린다).
- **조명 주입(모드 1–2).** compute로 유효 voxel마다 직접광(directional — 그림자 맵, local — light grid, 그림자 광원은 그림자 맵) × albedo + emissive × `EmissiveMultiplier`(CE 4)를 radiance brick에 쓴다(`InjectionMultiplier`). bounce(`NumberOfBounces`, 기본 1)는 radiance에서 voxel 법선 반구로 확산 cone을 추적해 다음 층에 더한다(CE 전파). 단계 사이 MIP은 아래 단계의 2³ 평균(opacity·premultiplied 색 — C11 MIP의 상자 판, 이방성 6방향은 후속 품질 단계).
- **추적: 결정적 cone 집합.** 확산은 법선 중심 1 + 60° 고리 5(C11 "typically five" — 모두 aperture 60°), 반사는 반사 방향 1(aperture = roughness에서 — CE lobe 지수 exp2(10 × smoothness + 1)를 cone 반각으로 바꾼 값), 단계는 cone 지름에 맞는 단계와 단계 안 trilinear, 전방 누적과 step 보정(C11), 최대 길이 `ConeMaxLength` 1200 cm, 시작 offset은 voxel 1개(자기 차폐 방지). 결과: 확산 radiance, 반사 radiance(모드 2), 가림(AO — 1 − α, 거리 감쇠 1/(1 + λr)), 하늘 가시도(남은 투과율). CE의 회전 kernel + half-res + demosaic·시간 필터는 비용 최적화 단계로 뒤에 둔다(결정적 집합이 CPU 참조 대조를 가능하게 한다).
- **소비(두 경로 같은 함수 — 계획 14.3절).** 공용 함수 `SampleVoxelConeTracing(P, N, V, roughness)`(world-space 제품 — 12.2절 `SampleDynamicGiCache`)를 Deferred는 조명 뒤 간접광 합성 pass(F12 — 12.2절 screen-space 제품 자리)에서, Forward+·반투명은 base pass에서 부른다. 합성: 확산 = albedo × (확산 GI × `indirectLightingColorScale` + sky 확산 × 하늘 가시도 × `SkyColorMultiplier`), 모드 0은 GI 확산 없이 sky·reflection 확산에 AO만 곱한다, 반사(모드 2) = 반사 GI × EnvBRDF × `SpecularAmplifier`이고 모드 0–1은 반사 capture·sky 반사에 확산 가림을 곱한다(CE 모드 1 "확산 GI 세기로 ambient specular 변조"). 결정 GI가 VoxelConeTracing이면 SSAO·GTAO를 voxel AO로 대체한다(12.2절 AO 규칙, CE `SSAOAmount` 0.7로 섞음).
- **방식 결정.** RS11a 결정을 계획 14.3절 낮춤 순서(RayTraced → Radia → VoxelConeTracing → None)로 바꾼다 — VoxelConeTracing이 생기면 Radia·RayTraced 요청이 그것으로 내려간다. 요구 능력: compute, 3D storage 텍스처(RGBA8 typed store).
- **설정(CVar `render.voxel_gi.*`, 단위 cm).** integration_mode(0 — CE 권장), bounces(1), cone_max_length(1200), min_voxel_size(50), levels(4), pages_per_axis(8), brick_pool(128), brick_updates_per_frame(8), injection_multiplier(1), emissive_multiplier(1 — 개정 805, CE 4), sky_color_multiplier(1), specular_amplifier(1), diffuse_bias(0.05), ssao_amount(0.7), translucency_volume(1 — 36.4e절 VC7a), half_resolution(1 — 36.7.6절).

### 36.3 나눔

| 단계 | 내용 |
|---|---|
| VC1 | 설정·방식 결정(낮춤 순서·요구 능력), clipmap 배치·scroll·페이지 dirty·갱신 예산(CPU) |
| VC2 | 메시 버퍼 `ShaderRead\|Raw`, brick atlas·페이지 표 GPU 자원, compute opacity voxel화(삼각형 × voxel 상자), CPU 참조 voxel화 |
| VC3 | 모드 0: 공용 cone 추적(가림·하늘 가시도), Deferred F12 합성·Forward+ base pass, SSAO 대체, CPU 참조 |
| VC4 | 모드 1: albedo·normal·emissive slice 래스터 voxel화, 직접광 주입·단계 MIP, 확산 GI 1 bounce |
| VC5 | bounce 전파(bounces 2–3) |
| VC6 | 모드 2: 반사 cone |
| VC7 | 반투명·회전 kernel + half-res + 시간 필터(CE 비용 최적화) |

### 36.4 완료 기준

- **VC1**: 결정 표(낮춤 순서·능력 없음 사유), clipmap 페이지 좌표·scroll(새 페이지만 dirty)·예산(가까운 단계 먼저) 단위 시험. GPU 자원 크기·형식은 쓰는 단계(VC2)에서 본다.
- **VC2**: 큐브·판 장면의 brick opacity가 CPU 참조 voxel화(같은 분리축 판정 — 경계 여유 안 판정은 제외)와 같다, 인스턴스 이동이 닿은 페이지만 다시 만든다, 메시 버퍼 용도 추가 뒤 기존 장면 A–U 그대로.
- **VC3**: 공용 cone 함수 CPU 참조 대조(readback brick으로 같은 추적 — 경계 제외 어긋남 0), 두 경로 같은 장면의 가림·하늘 가시도 결과가 같다, voxel 없는 장면은 GI None과 같다.
- **VC4–VC6**: 주입·bounce·반사 CPU 참조 대조, 이중 가산 없음(정적 배율 규칙 — 35.2절).
- **VC7**: 시간 필터 수렴(정지 장면 N프레임 뒤 결정적 결과와 허용 안).

### 36.4a VC3 세부(개정 302 — 모드 0)

- **소비 자리: 화면 AO.** 모드 0의 결과(가림·하늘 가시도)는 한 값 — voxel 가시도 V(0 가림 – 1 열림)다. 렌더러의 화면 AO 텍스처(30.4절 — Deferred 조명·반사 합성과 Forward+ base pass가 이미 같은 텍스처를 sky 확산·반사 가림에 곱한다)를 voxel AO compute pass 결과로 바꾼다. 그래서 두 경로가 같은 함수·같은 텍스처로 같은 결과를 쓰고(12.2절 계약), 머티리얼 셰이더는 바뀌지 않는다(재쿠킹 없음). 이는 12.2절 world-space 제품을 화면 AO 자리에서 표본하는 것이고, 모드 1–2의 확산·반사 radiance(VC4–VC6)는 같은 추적 함수를 조명 합성에서 부른다.
- **합성.** 화면 AO = V × lerp(1, SSAO, `ssaoAmount`)(CE `SSAOAmount` 0.7 — CE는 SVOTI AO와 SSAO를 곱해 섞는다). view의 SSAO·GTAO가 켜져 있으면 그 결과를 입력으로 받고, 꺼져 있으면 SSAO = 1이다. 결정 GI가 VoxelConeTracing인 view만이고, 정적 간접광 배율(35.2절)은 모드 0에서 None과 같다(확산 GI가 없다).
- **추적(결정적 — GPU `VoxelConeTrace.rsh`와 CPU `TraceVoxelAmbientOcclusion`이 같은 규칙).**
  - 위치 P(translated world)와 법선 N. cone 여섯: N 하나와 N에서 60° 기운 고리 다섯(방위 2πk/5 — 접선 기저는 Duff 2017 branchless ONB), 모두 aperture 60°(반각 tan 30°), 가중치 cos(기울기) — 중심 1, 고리 0.5.
  - cone마다 시작 P + N × v(v = 표면 voxel 크기 — 36.7.4절, 자기 차폐 방지), t = v부터: 지름 d = max(v, 2t·tan 30°), 단계 k = clamp(⌊log₂(d / v₀)⌋, 0, L − 1), 표본 위치가 단계 창(반 voxel 줄인 범위) 밖이면 다음 단계, 모두 밖이면 끝. α = 단계 k opacity의 trilinear(꼭짓점 여덟을 페이지 표 → brick → atlas로 각각 읽는다 — brick 경계를 넘는 보간도 정확, brick 없는 페이지는 0), 걸음 s = d / 2, 보정 α' = 1 − (1 − α)^(s / voxel 크기 k)(C11 step 보정), 가림 += (1 − a)·α'·1/(1 + λt)(λ = 1/200 cm — C11 거리 감쇠), a += (1 − a)·α', a ≥ 0.99 또는 t > `coneMaxLength` 또는 64 걸음이면 끝, t += s.
  - V = 1 − Σ 가중치 × min(가림, 1) / Σ 가중치.
- **단계 사이 MIP 없음(VC3).** 단계마다 자기 voxel 크기로 따로 voxel화하므로(VC2) 거친 단계는 겹친 상자 전체를 불투명으로 본다(보수적 — 먼 가림이 조금 진하다). 아래 단계 2³ 평균 MIP은 VC4(주입과 같이)다.
- **자원·상수.** voxel AO CS(`VoxelAmbientOcclusionCompute`, 8×8 픽셀): View(공유 상수), 깊이, GBuffer A(Deferred — Forward+는 깊이 법선: 30.4절 normalFromDepth와 같은 이웃 규칙), 입력 화면 AO(없으면 흰 1×1), brick atlas(`Texture3D<float4>` — Load만), 페이지 표(`Texture3D<uint>`), 출력 화면 AO(RGBA8 R — 기존 형식). 상수 블록 `VoxelConeTracing`(그래프 상수 버퍼 — 단계마다 창 최소 모서리 translated world·voxel 크기, 창 원점 mod P, P·L·pool, 원뿔 길이·λ·ssaoAmount): 창 위치는 CPU가 double로 view 원점 기준(translated)을 만든 float이다.
- **방식 결정 연결.** `Renderer::SetIndirectLightingCaps`(BuildViews 낮춤·경고가 쓴다)와 `RendererGpu::IndirectLightingCapsFor(device)`(구현 참, 장치는 `VoxelConeTracingDeviceSupported`)다. 렌더 lane(`RendererLaneScenes::Record`)은 적용 전에 매 프레임 넣고, lane 없는 도구·시험은 Open 뒤에 넣는다. VoxelConeTracing 자원(VC2)과 voxel AO는 결정 GI가 VoxelConeTracing인 view만 만든다(요청이 아니라 결정 — 낮춤 경고와 같은 판단).
- **Forward+ prepass 끔.** base pass 앞 깊이가 없으므로(UE forward와 같이 화면 AO가 없다) voxel AO도 없다 — Info 한 번(기존 AO 규칙과 같은 문구 자리).
- **나눔.** VC3a: CPU 추적 참조·캡 연결(`Renderer`·lane)·단위 시험. VC3b: 셰이더(`VoxelConeTrace.rsh`·`VoxelAmbientOcclusion.rsf`)·pass·화면 AO 대체·self-test(장면 V — 두 경로 모두 화면 AO가 readback 깊이·법선·brick으로 같은 추적을 한 CPU 참조와 허용 안 — 같은 함수, 장면 U의 VoxelConeTracing 요청 판은 이제 None과 다르다).

### 36.4b VC4 세부(개정 305 — 모드 1)

- **재질 voxel화(slice 래스터).** 새 머티리얼 pass 타입 `VoxelMaterialVertex`·`VoxelMaterialPixel`(`/Engine/Private/VoxelConeTracing/VoxelizeMaterial.rsf` — `MeshPassCommon.rsh` 위, 그림자 depth pass와 같은 꼴: VS는 투영만 바꾸고, PS는 `MeshPassClipMask`·`EvaluateMaterialSurface`·`EvaluateMaterialOpacity`)다. 갱신 brick마다 세 축 × 16 slice를 직교 투영(slice 두께 = voxel 하나 — near·far가 slice 면)으로 그린다. slice는 2D 대상의 16 × 16 타일(축마다 한 줄 16 타일 — 그림자 atlas처럼 viewport·scissor로 나눈다, VS의 render target 층 출력이 없는 형식도 같다)이다. 투영은 공유 상수 `VoxelMaterial`(slice마다 상수 블록 — 그림자 view 상수와 같은 방식, `MeshDraw` 루트 상수는 그대로)이고 View 블록은 view 0의 것이다(화면 위치·카메라 벡터를 쓰는 머티리얼은 그림자 pass와 같은 한계 — UE도 voxel 표면 capture에서 같다). 출력 MRT 셋: RGBA16Float(기본색 × 덮음, 덮음), RGBA16Float(법선 × 덮음, 0), RGBA16Float(emissive × 덮음, 0), 블렌드 가산(한 픽셀에 겹친 조각은 평균 — 그리기 순서가 정해져 결정적), 깊이 없음, cull 없음(양면), 마스크는 clip. 항목은 그 행의 BasePass 항목(불투명·마스크 머티리얼, 투명 제외)이다. 머티리얼 묶음 필수 pass가 아니다(없으면 그 머티리얼은 기본 회색 albedo 0.5 — 렌더러마다 Warning 한 번).
- **모으기 CS `VoxelGatherMaterialCompute`.** brick voxel마다 세 축 타일 값을 더해 덮음으로 나눠 albedo(RGBA8 — rgb)·법선(RGBA8 — xyz × 0.5 + 0.5)·emissive(RGBA16Float)를 쓴다. 덮음 0이고 opacity > 0인 voxel(분리축이 잡았지만 래스터 표본이 비켜감)은 albedo 0.5·법선 0(무방향)·emissive 0이다. 자원: brick atlas 셋 더(albedo RGBA8, 법선 RGBA8, emissive RGBA16Float — 같은 pool 배치, 같은 brick 번호).
- **직접광 주입 CS `VoxelInjectLightCompute`(개정 307 바로잡음).** 매 프레임 페이지 표의 모든 brick(광원·물체 변화를 따로 추적하지 않는다 — 결정적, 비용 줄이기는 VC7)마다 opacity > 0인 voxel 중심에서 광원(directional·point·spot·rect — rect는 면 뒤 0인 점 근사, 광원 데이터 표 RGBA32Float typed: translated 위치·종류, 방향·1/반경, 색 × diffuseScale·falloff 지수, 원뿔 cos·1/차)의 Lambert 확산 E = 색 × 감쇠 × max(0, N·L)(법선 없는 voxel은 0.5)을 더해 radiance = albedo × E × `injectionMultiplier` × 가시성 + emissive × `emissiveMultiplier`를 radiance atlas(RGBA16Float, a = opacity — 그 프레임 그래프 텍스처, 시험은 export handle)에 쓴다. 감쇠: 점 근사(면적 적분 없음 — CE 주입과 같은 근사) — 역제곱은 (1 − (d²/r²)²)²₊ / (d² + 1), 지수 falloff는 (1 − d²/r²)₊^지수, spot은 ((L·dir − cos바깥) × 1/차)²₊를 곱한다(Rocks 직접광 마스크와 같은 식). 가시성은 그림자 맵이 아니라 voxel 광선이다: voxel 중심에서 광원 쪽으로 1 voxel부터 voxel 하나씩(축 방향은 이웃 voxel 중심을 표본 — 한 겹 가림도 막는다; 1.5 voxel이면 한 겹 voxel 층을 반씩 걸쳐 절반만 가린다)(같은 단계 opacity trilinear — 꼭짓점 규칙 같음, 창 밖이면 끝) 누적 a += (1 − a)·α, directional은 가장 넓은 단계의 창 끝까지(36.7.5절), local은 광원까지, 64 걸음 상한, 가시성 = 1 − a(결정적·CPU 재현 — CE 그림자 맵 주입과 다르다: 그림자 맵은 view마다·프레임마다 바뀌어 brick이 view에 묶인다).
- **단계 MIP 없음(개정 307 바로잡음).** 단계마다 자기 voxel 크기로 opacity·재질을 voxel화하므로(VC2·VC4a) 단계 k + 1 radiance도 자기 voxel에 직접 주입한다(아래 단계 2³ 평균을 내려 쓰는 MIP는 두지 않는다 — 단계 사이 결과 차는 voxel 크기 차이뿐이다).
- **확산 GI 추적(개정 309 세부).** 모드 0 cone 집합(같은 6 cone·걸음)에 radiance 누적을 더한다: 표본마다 radiance trilinear C(같은 꼭짓점 규칙 — 빈 voxel radiance는 0이라 C는 opacity 가중 합)와 opacity trilinear α > 0이면 L += (1 − a)·α'·C/α(불투명 부분 평균 색 — premultiplied 합성), 확산 irradiance = π × Σ 가중치 × L / Σ 가중치(cosine 가중 cone 근사). 같은 voxel AO CS가 모드 ≥ 1이면 화면 irradiance(RGBA16Float, 장면 extent)도 쓴다(radiance atlas가 없으면 0 — 주입 셰이더 없음). CPU 짝 `TraceVoxelIrradiance`.
- **합성(개정 309 세부).** 화면 AO와 같은 자리로 두 경로가 같은 텍스처를 읽는다: Deferred는 sky·반사 합성 PS(`ReflectionEnvironmentPixel` — 조명 뒤 가산 pass, 34.2절)가 `screenIndirectIrradiance`를, Forward+는 불투명 base pass sky 몫(`ForwardSkyLightSplit`)이 `forwardLight.indirectIrradiance`를 읽어 diffuse color × irradiance × `indirectLightingColorScale`(× preExposure)를 확산에 더한다(Unlit·지원 밖 모델 0 — sky 확산과 같은 조건, 머티리얼 AO는 곱하지 않는다: voxel 가림이 이미 들어 있다). 결정 GI가 VoxelConeTracing이 아니거나 모드 0이면 1×1 검은 텍스처다. 투명·물은 검은 자리(VC7). 엔진 셰이더 include 변경이라 머티리얼 재쿠킹. 정적 간접 확산 배율(35.2절 — 라이트맵 몫)은 모드 ≥ 1의 확산 GI를 그리는 view에서 0이고, 구운 하늘빛은 동적으로 더한다(이중 가산 금지, UE Lumen 규칙 — 개정 751, 30.6.5절). 반사 capture·sky 반사는 그대로(모드 2가 대신한다).
- **나눔.** VC4a 재질 voxel화(pass 타입·slice 래스터·모으기 — self-test: 상수 머티리얼 장면의 brick albedo·법선이 머티리얼 값·면 법선과 허용 안), VC4b 주입(CPU 참조 — readback brick·광원 표로 같은 주입), VC4c 확산 GI 추적·두 경로 합성(CPU 참조 — 화면 irradiance, 합성 전후 차 = diffuse color × irradiance).

### 36.4c VC5 세부(개정 311 — bounce 전파)

- **bounce 수.** `bounces` N(0–3)은 화면이 모으는 한 번을 뺀 voxel 사이 전파 횟수 + 1이다: N ≤ 1이면 전파 없음(직접 주입 radiance R₀를 화면이 모은다 — VC4c), N = 2·3이면 전파 pass N − 1번(R₁, R₂). CE `NumberOfBounces`와 같은 뜻(화면 한 번 포함)이다.
- **전파 CS `VoxelBounceCompute`.** 주입과 같은 brick 목록·같은 파일(`VoxelInjectLight.rsf` — 같은 루트 상수·자원 묶음에 직전 radiance 읽기 `voxelRadianceRead`를 더한다)이다. opacity > 0이고 법선이 있는 voxel마다 Rₖ₊₁ = R₀ + albedo × Eₖ × `injectionMultiplier`, Eₖ = π × 가중 평균 radiance(VC4c cone 집합·걸음 — 화면 irradiance와 같은 함수)이고 cone 원점은 voxel 중심 + 법선 × 표면 voxel 크기다(그 단계부터 찾는다 — 36.7.4절). 법선 없는 voxel은 Rₖ₊₁ = R₀(방향 없는 표면은 모으지 않는다). 출력 a = opacity. 전파는 매 프레임 직접 주입 뒤 N − 1번 돈다(ping-pong — 결정적).
- **CPU 짝** `BounceVoxelRadianceReference`(readback R₀·Rₖ·재질·opacity로 voxel 하나).
- **시험**: 장면 V bounces 2 — GPU R₁이 CPU 참조와 허용 안(이산 판정 비율 상한), R₁ ≥ R₀(전파는 더하기만), 더해진 voxel이 충분하다. 시험 readback을 위해 직접 주입 radiance(R₀)도 export한다(`VoxelConeTracingInfo::directRadianceAtlas`).

### 36.4d VC6 세부(개정 313 — 모드 2 반사)

- **반사 cone.** 모드 2 Deferred view의 voxel AO CS가 GBuffer B roughness로 반사 cone 하나를 더 추적한다: 방향 R = reflect(−V, N)(V는 translated world 원점 = 카메라 쪽), 원점 P + N × 최소 voxel, 반각은 CE lobe 지수 n = 2^(10 × (1 − roughness) + 1)의 반값 각 θ = acos(0.5^(1/n))(tan θ — 최소 voxel 지름 아래는 VC3 걸음 규칙대로 최소 voxel), 걸음·단계·누적은 VC4c와 같다(L += (1 − a)·α'·C/α, 가림 감쇠 없음). 출력 화면 반사(RGBA16Float — rgb = L × `specularAmplifier`, a = 누적 α — premultiplied).
- **합성: SSR 층과 같은 자리.** Deferred sky·반사 합성 PS가 SSR(UE CompositeReflections — rgb·a premultiplied, 반사 capture·sky 반사는 (1 − a)만큼)에 voxel 반사를 SSR 뒤 층으로 얹는다: ssr' = ssr + (1 − ssr.a) × (voxel.rgb × preExposure, voxel.a). 그래서 voxel이 맞은 만큼 capture·sky 반사가 줄고 EnvBRDF·specular occlusion은 기존 식이 곱한다(CE 모드 2 "SVO 반사가 env probe를 대신").
- **Forward+는 VC7.** Forward+ roughness는 base pass 안에서만 나온다(prepass는 깊이뿐) — 반사 cone은 base pass 안 추적(머티리얼 셰이더가 voxel 자원을 묶는다, Forward+ SSR(34.2절 RS10d)과 같은 자리)으로 VC7에서 반투명과 같이 넣는다. 그 전 Forward+ 모드 2 view는 모드 1과 같다(Info 한 번). UE Lumen은 forward를 지원하지 않는다(12.2절 — 이 한계는 UE보다 넓은 범위의 미룸이다).
- **CPU 짝** `TraceVoxelSpecular`. **시험**: 장면 V 모드 2 run — Deferred 화면 반사가 CPU 참조(readback 깊이·GBuffer A 법선·B roughness·radiance)와 허용 안, 반사가 맞은 픽셀이 충분, 모드 1 run과 Deferred 장면 색이 반사 α가 있는 픽셀에서만 다르고 Forward+ 장면 색은 같다.

### 36.4e VC7 세부(개정 315 — 반투명·Forward+ 반사·비용)

- **VC7a 반투명 GI 볼륨(UE Lumen translucency volume 구조).** 모드 ≥ 1 view마다 froxel 격자(UE `r.Lumen.TranslucencyVolume.*`: 격자 픽셀 32, 깊이 분포 slice(z) = log2(z × 0.01 + 1) × 4 — z는 view 깊이 cm, 끝 거리 8000 cm라 슬라이스 26 = ceil(slice(8000)) 고정, near와 무관)를 둔다. 셀 (x, y, s)의 중심은 화면 픽셀 viewRectMin + (x + ½, y + ½) × 32를 지나는 view 광선 위 깊이 z = (2^((s + ½) / 4) − 1) × 100 cm의 translated world 점이다(device Z 1과 0.5 두 점을 view 깊이로 보간 — 원근·직교 공용). 셀 중심에서 축 cone 여섯(+X, −X, +Y, −Y, +Z, −Z 순, VC4c와 같은 반각·걸음·누적, 시작 걸음 최소 voxel 하나 — 원점 이동 없음)의 radiance 합 × π / 6을 확산 irradiance로 쓴다. 볼륨은 슬라이스를 가로로 붙인 2D RGBA16Float(폭 격자 X × 26, 높이 격자 Y — texel (s × 격자 X + x, y))이고, voxel AO CS의 볼륨 모드(`options.z` = 격자 X, `viewRect` = (0, 0, 폭, 높이) — 같은 pipeline·자원 구조, AO·반사 대상은 1×1 자리)가 같은 프레임 AO 뒤에 쓴다. 반투명 pass(`TranslucentPass.rsf` — Thin은 확산 몫에)가 픽셀의 froxel 좌표(화면 위치, view 깊이 → 슬라이스, 셀 중심 기준 −½)를 clamp하고 정수 Load 여덟로 trilinear해 diffuse color × irradiance × `indirectLightingColorScale`를 더한다. 새 텍스처 칸을 쓰지 않고 `ForwardLightResources::indirectIrradiance`(반투명 pass는 지금 검은 1×1)에 묶는다 — GLES·D3D11 텍스처 16개 한도(7.4절), 폭 / 26 = 0이면(검은 1×1) 0. 켜기는 CVar `render.voxel_gi.translucency_volume`(1 — UE `r.Lumen.TranslucencyVolume.Enable`)이다. UE는 SH L1(방향 있음)을 저장하지만 Rocks는 방향 없는 평균만 저장한다(반투명 법선 방향성 없음 — 주의, 방향 SH는 비용 단계와 같이). 물(SingleLayerWater)은 검은 자리(UE도 물은 반사·굴절 경로가 따로다). 시험: 단위(슬라이스 깊이 왕복·슬라이스 수·격자 크기·축 cone 참조), 장면 V 반투명 판 run(볼륨 켬)의 직접광 프레임 Deferred 볼륨 readback이 CPU 셀 추적(`TraceVoxelTranslucencyIrradiance`)과 허용 안, 같은 장면 볼륨 끔 run과 비교해 바뀐 픽셀이 모두 판이 덮은 픽셀(판 없는 run과 다른 픽셀) 안이고 어두워지지 않는다.
- **Forward+ 반사(VC6에서 미룸)는 하지 않는다.** UE Lumen은 forward 경로를 지원하지 않는다(12.2절 — `RU:2622`). Rocks Forward+는 확산 GI·AO까지 같은 결과를 내고 반사는 반사 capture·sky·Forward+ SSR(34.2절)로 그린다 — 같은 한계라 주의로 남긴다(모드 2 Forward+ view는 Info 한 번, VC6 그대로).
- **VC7b 비용(CE 회전 kernel·시간 필터 — 개정 317).** 켜기는 CVar `render.voxel_gi.temporal_filter`(1 — CE e_svoTI_TemporalFilteringBase가 기본으로 켜져 있다), 끄면 VC6까지와 byte 같다. (1) **회전 kernel**: 화면 voxel AO·irradiance의 고리 cone 다섯 방위에 θₙ = n × golden angle(2.39996323 rad) mod 2π를 더한다(n = view voxel 상태가 history를 이어 쓴 프레임 수 — history가 끊기면 0). CPU가 double로 cos θ·sin θ를 구해 `shading.yz`로 넘기고 셰이더는 방위 표 (c, s)를 (c cos θ − s sin θ, s cos θ + c sin θ)로 돌린다. 법선 cone·반사 cone·반투명 볼륨 축 cone·bounce 전파는 돌리지 않는다. (2) **시간 필터**: 같은 CS가 이번 값을 쓰기 전에 history와 섞는다. history는 직전 프레임의 irradiance 대상(rgb = irradiance, **a = 섞은 V** — 이번부터 모든 모드가 V를 a에 쓴다)·반사 대상과 새 R32Float 깊이 대상(`voxelDepthTarget` — 이번 device Z)이고, view voxel 상태가 프레임마다 export해 다음 프레임에 import한다(직전 것은 retire). 이어 쓰는 조건: 설정 켬, 직전 history 있음, 같은 extent·view 사각형·모드, view가 historyReset·cut이 아님. 픽셀마다 (ndc, device Z)를 `clipToPrevClip`(단계 표 버퍼 뒤 float4 넷 — 루트 상수 128 byte 안, 다음 float4는 history 사각형)으로 옮겨 history 픽셀을 floor로 잡고(nearest), 사각형 안이고 저장 device Z > 0이며 |저장 − 재투영 device Z| ≤ 0.05 × 큰 값(원근 reversed-Z에서 선형 깊이 5% — 직교는 근사, 주의)이면 irradiance·V·반사를 lerp(history, 이번, 0.1)로 섞는다(CE `SvoTemporalFilteringBase`와 같은 지수 평균). 하늘(깊이 0)은 섞지 않는다. 반사 history도 표면 재투영이다(UE Lumen 반사처럼 hit 깊이 재투영이 아니다 — 움직임 중 번짐 주의). 반투명 볼륨은 시간 필터가 없다(UE는 볼륨 시간 재투영이 따로 있다 — 후속). 반 해상도 추적은 36.7.6절이다. **시험**: 장면 V 시간 run(모드 2, 필터 켬 — 기존 run은 끔): 첫 프레임(history 없음, θ₀ = 0)의 두 경로 irradiance·반사·깊이를 읽고, 둘째 프레임(카메라를 옆으로 옮김)에서 픽셀마다 CPU가 같은 재투영으로 history 픽셀·유효를 구해 기대 = 유효 ? 0.9 × 첫 프레임 GPU 값 + 0.1 × CPU 추적(θ₁) : CPU 추적(θ₁)과 대조한다(irradiance rgb·V 두 경로, 반사 Deferred). 재투영으로 섞인 픽셀과 화면 밖에서 들어와 섞이지 않은 픽셀이 모두 충분해야 한다.

### 36.5 구현 기록

**VC1(2026-12-13, 개정 298).**

- **설정**: `Renderer/VoxelConeTracing.h` `VoxelConeTracingSettings`·`ValidateVoxelConeTracingSettings`(단계 1–8, 페이지 2–32 짝수, pool 128·256, 크기·길이 양수, 모드 0–2, bounce 0–3), CVar `render.voxel_gi.*` 14개(`VoxelConeTracingSettingsFromCVars`), `VoxelBrickCapacity`·`VoxelSizeOfLevel`·`VoxelPageSizeOfLevel`·`VoxelPageOf`.
- **clipmap**: `VoxelClipmap` — 단계마다 카메라 페이지 중심 P³ 창(toroidal 슬롯), 점유 경계와 겹친 페이지만 점유(새 점유는 dirty, 점유가 풀리면 brick 반환), 창을 떠난 페이지는 brick 반환, `MarkDirty`(인스턴스 변경 영역), `TakeUpdates`(단계·체비셰프 거리·좌표 순, brick free list — 모자라면 순서가 가장 뒤인 페이지의 brick을 옮겨 받고, 옮길 것도 없는 페이지는 건너뛰며 `BrickOverflow`가 오른다 — 45.2.12절 TNR1d3b).
- **방식 결정**: `IndirectLightingCaps`에 `voxelConeTracingImplemented`(VC3부터 참)·`voxelConeTracingDevice`, 사유 `NoDeviceSupport`, GI 낮춤이 계획 14.3절 순서(RayTraced → Radia → VoxelConeTracing → None)를 따른다(지금은 구현 전이라 결과가 RS11a와 같다).
- **시험**: `VoxelConeTracingTests` 5(설정·크기, 점유·예산 순서·MarkDirty·점유 해제, scroll, brick 부족, 낮춤 순서), `IndirectLighting` 5·`RendererSettings` 11·`CVar` 88 그대로. GPU 변경 없음(self-test 없음).

**VC2a(2026-12-13, 개정 300).**

- **메시 버퍼 용도**: `RenderBase/RenderBufferUpload.h` `MeshBufferReadUsage`(ShaderRead·Raw)·`MeshBufferSize`(4 byte 배수). 쿠킹 메시 업로드(`StaticMeshRenderCache` — 한 버퍼에 정점·index, 끝을 0으로 채움), 내장 메시(`BuiltinResources` — 큐브·판 index는 짝수 개라 채움 없음, 아니면 InvalidArgument), Sandbox 시험 메시가 compute raw 읽기 용도를 갖는다(VC2b voxel화·RS12 GPU skinning).
- **시험**: StaticMeshRender 5·BuiltinResources 2·WorldIntegration 52, self-test D3D12·D3D11·OpenGL ES·Vulkan software PASS(기존 장면 그대로).

**VC2b(2026-12-13, 개정 301).**

- **셰이더**: `/Engine/Private/VoxelConeTracing/Voxelize.rsf` CS 둘(엔진 타입, 퍼뮤테이션 없음, 모든 형식) — `VoxelClearBrickCompute`(그룹 4³, brick 16³을 0으로), `VoxelizeOpacityCompute`(그룹 64, 스레드마다 인스턴스 하나의 삼각형 하나: raw index(16·32 bit)·위치(float3) 읽기, 인스턴스마다 local → brick voxel 행렬 세 행(raw 버퍼 `voxelInstances` — 55.5절 RSI3a), 삼각형 AABB를 brick 안으로 자른 voxel마다 13축 분리축 판정 — 닿음은 겹침, 겹치면 r = 1). 판정 함수는 `VoxelTriangle.rsh`에 있고 지형 voxel화(45.2.12절)와 같이 쓴다. 파라미터 `VoxelizePass`(루트 상수 48 byte — 위치 offset·stride·index offset·크기, 첫 index·삼각형 수·첫 인스턴스·첫 삼각형, brick 원점 texel·짝 수)·`VoxelizeResources`(위치·index·인스턴스 `ByteAddressBuffer`, brick atlas `RWTexture3D<float4>` rgba8).
- **CPU 짝**: `VoxelTriangleOverlapsBox`(같은 13축 — 축 간격이 margin × (1 + 상자 반지름) 안이면 ambiguous), `ComputeVoxelizeReference`(brick 하나 — AABB를 ±1 넓혀 경계 판정을 ambiguous로 남긴다), `ComputeVoxelLocalToVoxel`(double — world 변환을 페이지 최소 모서리 기준·voxel 크기 단위로 옮긴 세 행; GPU는 float로 반올림), `VoxelBrickOrigin`(brick 번호 → atlas texel — x 먼저), `VoxelClipmap::FillPageTable`(toroidal 칸마다 brick 또는 `VoxelNoBrick`)·`MarkPageDirty`.
- **렌더러**: `RendererGpuDesc::voxelConeTracing`(설정 — 호스트가 `VoxelConeTracingSettingsFromCVars`로 채운다). view가 요청한 GI(`post.dynamicGlobalIlluminationMethod`)가 VoxelConeTracing이고 장치가 compute·RGBA8 storage 쓰기·표본·R32Uint 표본을 갖추면(`VoxelConeTracingDeviceSupported`) 장면·view마다 상태(clipmap, brick atlas handle, 페이지 표 handle, 행마다 기억한 상자·변환·메시·voxel화 section 해시)를 두고 프레임마다:
  1. atlas가 없거나 Ready가 아니거나 배치(최소 voxel·단계·페이지·pool)가 바뀌면 atlas를 새로 만들고(RGBA8 3D pool³, Storage — 읽기 포함, voxel화할 페이지가 없으면 만들지 않는다) clipmap을 다시 설정한다(점유 페이지가 모두 dirty — 정해지지 않은 atlas 내용은 voxel화 전에 읽히지 않는다).
  2. depth pass 항목(PositionDepth·MaterialDepth — 불투명·마스크 section)이 있는 살아 있는 행의 world 상자로 `Update`(카메라 위치)한다. 인스턴스 묶음은 인스턴스마다 상자 하나이고, 닿는 페이지를 `VoxelGroupTracker`가 센다(55.5절 RSI3a). 입자와, `RenderInstanceNoDistanceField`나 `RenderInstanceNoDynamicIndirect`인 행은 넣지 않는다(MRD42).
  3. 행이 voxel화 대상에서 빠지거나 들어왔거나, 기억한 변환·메시·상자·section 해시와 다르면 옛 상자와 새 상자가 닿는 페이지를 dirty로 둔다(처음 보는 행은 새 상자만). 섹션 숨김과 머티리얼 배정은 `DirtyFrame`을 올리지 않으므로 행의 값은 프레임마다 견준다(개정 688). 변환이 같으면 다시 만들지 않는다(이동 다음 프레임의 이전 변환 맞춤도 DirtyFrame을 올린다 — 22.3절). 묶음은 바뀐 인스턴스의 페이지만 표시한다.
  4. `TakeUpdates(brickUpdatesPerFrame)` 페이지마다 brick clear CS 한 번(모두 한 pass), 페이지 상자(경계 포함)와 겹친 행의 voxel화 section마다 voxel화 CS 한 번(모두 한 pass — 같은 값만 쓰므로 순서 무관). 메시 버퍼가 Ready가 아닌 행이 겹친 페이지는 다시 dirty로 두어 다음 프레임에 다시 만든다. 묶음은 상자가 페이지에 닿는 인스턴스만 그린다. GPU 행을 아직 받지 못한 행은 적어 두었다가, 행을 받은 프레임에 그 행이 닿는 페이지를 dirty로 둔다.
  5. 페이지 표(R32Uint 3D P × P × (P × L) — 단계 k는 z [kP, (k+1)P))를 올리고 export한다(직전 handle은 retire).
  처음 만든 atlas는 export해 다음 프레임에 import해 이어 쓴다(import 자원에 쓰는 pass는 그래프가 지우지 않는다). 그 프레임에 VoxelConeTracing 요청이 없거나 view가 사라지면 상태를 버린다(handle retire). 장치가 능력이 없거나 셰이더가 없으면(옛 쿠킹) 렌더러마다 Warning·Error 한 번이고 voxel화하지 않는다.
- **범위**: 결정 GI는 VC3까지 None이다(RS11a 낮춤 경고 그대로) — voxel 자원만 미리 만들고 추적·화면 변화는 없다. 마스크 section은 마스크 없이 불투명으로, WPO는 없이 voxel화한다(재질 결과는 VC4 slice 래스터). 메시 계약: `RenderMeshDesc` 버퍼는 `MeshBufferReadUsage`를 갖는다(VC2a — 없으면 raw view 생성이 그래프 실행 오류).
- **시험 accessor**: `RendererGpu::LatestVoxelConeTracing(scene, view)` — atlas·페이지 표 handle, clipmap, 이번 프레임 update 페이지, voxel화 section 수(페이지 × section × 인스턴스).
- **시험**: `VoxelConeTracingTests` 8(새 `GpuHelpers` — 큰 world 좌표의 local → voxel 행렬, brick 원점, 배치 비교, 페이지 표·`MarkPageDirty`), `RendererShaders` 12(타입 96)·`IndirectLighting` 5·`Renderer_` 101·`RenderMaterial` 18 그대로. 렌더러 self-test 5부(단계 둘 voxel 10·20 cm, 페이지 4³, 2^30 cm 카메라): 회전·비균일 cube, 세운 Plane, 페이지 경계를 걸친 작은 cube, 단계 1에만 드는 cube — 첫 프레임 점유 페이지 21개를 모두 만들고(section 25) brick opacity가 CPU 참조와 어긋남 0(경계 여유 1e-3 voxel 안 판정 제외), 페이지 표 = clipmap, 변화 없는 프레임은 다시 만드는 페이지 0, 작은 cube 이동은 옛·새 경계에 닿은 점유 페이지 3개만 다시 만들고 다시 어긋남 0. D3D12·D3D11·OpenGL ES·Vulkan software PASS(장면 U의 VoxelConeTracing 요청 판은 voxel화가 돌아도 화면이 None과 같다).

**VC3a(2026-12-13, 개정 303).**

- **CPU 추적**: `VoxelConeDirections`(Duff ONB, 중심 1·고리 0.5), `VoxelOpacitySource`(페이지 표·atlas byte·창 원점 — GPU readback과 같은 자료), `SampleVoxelOpacity`(꼭짓점별 페이지 표 → brick trilinear, 창 밖 −1), `TraceVoxelCone`·`TraceVoxelAmbientOcclusion`(36.4a절 걸음 규칙), 상수 `VoxelCone*`.
- **방식 결정**: `Renderer::SetIndirectLightingCaps`·`GetIndirectLightingCaps`(BuildViews 낮춤·경고), `RendererGpu::IndirectLightingCapsFor(device)`, 렌더 lane `RendererLaneScenes::Record`가 적용 전에 매 프레임 넣는다. VC2b voxel 자원은 이제 결정 GI가 VoxelConeTracing인 view만 만든다(lane 없는 시험은 Open 뒤에 넣는다 — 렌더러 self-test 5부). 정적 간접광 배율은 모드 0에서 None과 같아 `RenderView` 상수 계산은 그대로다(모드 1부터 결정 능력이 필요하다).
- **시험**: `VoxelConeTracingTests` 11(새 `ConeDirections`·`OpacitySampling` — brick 경계 trilinear·toroidal 칸·창 밖, `AmbientOcclusionTrace` — 바닥 위·안·옆), `IndirectLighting` 5·`Renderer_` 101 그대로, 렌더러 self-test D3D12 PASS(5부 그대로, 장면 U의 VoxelConeTracing 요청은 캡을 넣지 않은 시험이라 아직 낮춰진다 — VC3b에서 바꾼다).

**VC3b(2026-12-13, 개정 304).**

- **셰이더**: `/Engine/Private/VoxelConeTracing/VoxelConeTrace.rsh`(CPU `TraceVoxelAmbientOcclusion`과 같은 규칙 — 고리 방위 cos·sin 상수표, `[loop]` 걸음), `VoxelAmbientOcclusion.rsf`의 `VoxelAmbientOcclusionCompute`(8×8 — 깊이 0은 V = 1, 법선은 GBuffer A 또는 깊이 재구성, 출력 V × lerp(1, 입력, ssaoAmount)). 파라미터 `VoxelAmbientOcclusionPass`(루트 상수 48 byte — `grid`(단계·P·pool·법선 출처: GLSL 예약어 `layout`은 GLES 상수 버퍼 emulation의 멤버 경로를 깨므로 피한다), `trace`, `viewRect`)·`VoxelAmbientOcclusionResources`(깊이·GBuffer A·입력 AO·atlas `Texture3D`·페이지 표 `Texture3D<uint>`·단계 표 RGBA32Float typed·출력 RGBA8). 엔진 셰이더 타입 97.
- **렌더러**: `OpenVoxelAmbientOcclusion`·`AddVoxelAmbientOcclusionPass`·`FillVoxelLevelTable`(창 최소 모서리 = 창 원점 × 페이지 크기 − 카메라 위치 — translated world는 world − 카메라). `RendererGpu::AddVoxelAmbientOcclusion`이 두 경로의 화면 AO 자리(Deferred 조명 앞, Forward+ base pass 앞)를 바꾼다. view 상태의 `frameAtlas`·`framePageTable`(이번 그래프 값 — 프레임 시작에 지운다), 점유가 없으면 atlas 자리에 1×1×1 빈 텍스처.
- **시험**: `RendererShaders` 12(타입 97), self-test 장면 V(장면 T 불투명 배경, voxel 10 cm·단계 셋·페이지 8³): 두 경로 모두 65536 픽셀 CPU 참조와 어긋남 0(최대 0.0022–0.0072), 가려진 픽셀 11288. 경로 사이 값은 진단만(같은 법선 픽셀 중 D3D 461 — GBuffer A 10 bit와 깊이 재구성 법선 차로 모서리를 스치는 cone이 갈린다, Vulkan 0). 장면 U의 GI 요청 셋은 이 장치들에서 모두 VoxelConeTracing으로 결정되어 간접광 프레임이 바뀐다(결정 방식을 readback에 남겨 기대를 정한다). 렌더러 self-test 5부 그대로. D3D12·D3D11·OpenGL ES·Vulkan software PASS.

**VC4a(2026-12-13, 개정 306).**

- **셰이더**: 머티리얼 타입 `VoxelMaterialVertex`·`VoxelMaterialPixel`(`VoxelizeMaterial.rsf` — 불투명·마스크 Surface와 엔진 기본 머티리얼, 경로 무관, 파라미터 메시 pass 넷 + 공유 slot `VoxelMaterial`(여덟째 — 투영 행렬 하나)), 엔진 CS `VoxelGatherMaterialCompute`(`VoxelGatherMaterial.rsf` — 4³, 루트 상수 `VoxelGatherPass`). 엔진·머티리얼 타입 100(불투명 머티리얼 하나가 컴파일하는 타입이 둘 늘었다 — `RenderPathsSelectBasePassTypes` 기대 4·4·6 / 12·12·14).
- **렌더러**: `MeshPass::VoxelMaterial`(항목 없는 그리기 전용 — `MeshPassCount` 10), `MaterialGpu::voxel`·`hasVoxel`(PrepareMaterial — 셰이더가 없으면 거짓, 그 머티리얼은 그리지 않아 회색 대체), `recordMaterialDraws`의 voxel 갈래(RGBA16Float 셋 가산, 깊이 없음, 양면, 표본 1, View 표본 수 검사 제외). AddScenePasses가 그림자 pass 뒤 view 상태마다 갱신 brick과 겹친 행의 BasePass 묶음(`BuildVoxelMaterialBatches` — 따로 올린 인스턴스 목록)을 slice마다 그리고(`VoxelSliceTranslatedWorldToClip` — view 0 카메라 기준, slice마다 `VoxelMaterial` 블록·타일 viewport), `AddVoxelGatherMaterialPass`가 재질 atlas 셋(albedo·법선 RGBA8, emissive RGBA16Float — opacity atlas와 같이 만들고 import·export)에 쓴다. 한 프레임 갱신 수는 slice 대상 높이(갱신마다 48 행)가 장치 2D 한도 안이 되게 줄인다. 장치 요구에 RGBA16Float storage 쓰기·렌더 타깃이 더해졌다.
- **시험**: `VoxelConeTracingTests` 12(새 `MaterialSliceMatrix`), `RendererShaders` 12, `Renderer_` 101(공유 slot 여덟). self-test 장면 V 재질: 페이지 표가 가리키는 brick의 불투명 voxel 5210 가운데 albedo가 머티리얼 기본색(또는 두 머티리얼 사이) 4794·회색 대체 416·틀림 0, 방향 있는 법선 4794 중 축 정렬 4742–4774, emissive 범위 안. 할당하지 않은 brick의 atlas 내용은 정해지지 않았다(Vulkan은 0이 아니다 — 시험은 페이지 표 brick만 본다). D3D12·D3D11·OpenGL ES·Vulkan software PASS.

**VC4b(2026-12-13, 개정 308).**

- **셰이더**: `VoxelInjectLight.rsf`의 `VoxelInjectLightCompute`(4³ — 루트 상수 `VoxelInjectPass` 64 byte, 자원 opacity·albedo·법선·emissive 읽기, 페이지 표, 단계 표, 광원 표, radiance 쓰기 RGBA16Float). `VoxelConeTrace.rsh`는 상수를 매크로(`VOXEL_TRACE_LEVELS`·`PAGES`·`POOL`·`MIN_VOXEL`·`CONE_MAX`·`FALLOFF`)로 받아 voxel AO와 주입이 같이 쓰고, `VoxelLightVisibility`가 더해졌다(1 voxel 시작 — 1.5면 한 겹 voxel 층을 반씩 걸쳐 절반만 가린다, 단위 시험이 잡았다). 엔진 타입 101.
- **CPU**: `VoxelInjectLight`·`VoxelInjectLightFrom`(광원 기술 + `LightingColor` × diffuseScale), `VoxelLightVisibility`, `VoxelMaterialSource`, `InjectVoxelRadianceReference`.
- **렌더러**: `AddVoxelInjection`이 재질 모으기 뒤 view 상태마다 페이지 표의 모든 brick에 장면 광원(살아 있는 행)을 주입하고 radiance atlas를 export한다(직전 것 retire, view 상태에 카메라 위치 — translated world 원점). `VoxelConeTracingInfo::radianceAtlas`.
- **시험**: `VoxelConeTracingTests` 13(새 `InjectionReference` — 열린 바닥 albedo × 색, 한 겹 지붕 아래 0, 빈 voxel 0, 가시성). self-test 장면 V는 직접광 프레임(간접광 프레임은 광원을 뺀다)의 radiance를 그 프레임 광원 표로 만든 CPU 참조와 대조: voxel 5210, 빛 받음 4155, 어긋남 0(최대 0.0010). D3D12·D3D11·OpenGL ES·Vulkan software PASS.

**VC4c(2026-12-13, 개정 310).**

- **셰이더**: `VoxelConeTrace.rsh`에 radiance 누적(`VoxelTraceOpacityColor`·`VoxelTraceConeLight`·`VoxelTraceAmbientOcclusionLight` — `VOXEL_TRACE_RADIANCE`), voxel AO CS가 `options.x`(모드 ≥ 1이고 radiance가 있으면 1)로 화면 irradiance(`voxelIrradianceTarget` RGBA16Float)도 쓴다. 합성 함수 `ForwardVoxelIndirectDiffuse`(`Lighting/VoxelIndirectDiffuse.rsh` — forwardLight 자원을 가진 셰이더만 include: Forward+ 조명·Deferred 조명; SkyLighting.rsh는 자원이 없는 셰이더도 include해 두지 않았다)를 Forward+ 불투명 base pass와 Deferred `ReflectionEnvironmentPixel`이 sky 확산과 같은 조건으로 더한다. `ForwardLightResources::indirectIrradiance`(두 경로 같은 칸 — Deferred 조명·물 합성은 `DeferredLightingInputs::screenIndirectIrradiance`), 물·투명은 검은 1×1.
- **CPU**: `SampleVoxelOpacityColor`·`TraceVoxelConeLight`·`TraceVoxelIrradiance`(radiance atlas byte — RGBA16Float).
- **렌더러**: `AddVoxelAmbientOcclusionPass`가 `VoxelAmbientOcclusionOutputs`(AO·irradiance)를 돌려주고, view 루프가 `viewIrradiance`(기본 `CreateVoxelIrradianceBlack`)를 base pass·Deferred 조명에 묶는다. `RendererSceneOutput::screenIndirectIrradiance`(시험 readback).
- **시험**: self-test 장면 V(모드 1): 직접광 프레임 화면 irradiance가 두 경로 모두 CPU 추적(readback 깊이·법선·radiance)과 65536 픽셀 어긋남 0(최대 0.0020, 가장 밝은 값 약 2.01), 빛 받은 픽셀 11290. 합성: 같은 장면 모드 0 run과 비교해 irradiance가 있는 픽셀만 밝아진다(Forward+ 11290, Deferred 11290 — OpenGL ES Deferred는 GBuffer D 모델 Subsurface 바닥을 그리지 않아 6473, 어두워진 채널 0, irradiance 없이 바뀐 픽셀 0). 합성 값을 diffuse color × irradiance와 픽셀마다 수치 대조하지는 않는다(readback에 픽셀 diffuse color가 없다 — 이 기록이 완료 기준의 축소다). 모드 0 run은 두 view irradiance가 같은 검은 1×1이라 export하지 않는다. D3D12·D3D11·OpenGL ES·Vulkan software PASS.

**VC5(2026-12-13, 개정 312).**

- **셰이더**: `VoxelInjectLight.rsf`에 `VoxelBounceCompute`(같은 루트 상수·자원 — 자원에 직전 radiance `voxelRadianceRead`·직접 주입 `voxelDirectRadianceRead`, 주입 entry는 그 자리에 opacity를 묶는다; 원문이 `VOXEL_TRACE_RADIANCE`를 켠다). 엔진 타입 102.
- **CPU**: `BounceVoxelRadianceReference`(원점 = voxel 중심 + 법선 × 그 단계 voxel 크기 — 모으기 함수의 최소 voxel 이동을 빼서 맞춘다).
- **렌더러**: `AddVoxelInjection`이 주입 뒤 `bounces − 1`번 전파(ping-pong — `VoxelInjectInputs::directRadiance`·`previousRadiance`), 마지막 radiance를 화면이 모으고 직접 주입 R₀도 export한다(`directRadianceAtlas`). 전파 셰이더가 없으면 Error 한 번 뒤 전파 없이 그린다.
- **시험**: 장면 V(모드 1, bounces 2): 주입 대조는 R₀ readback으로(어긋남 0), 전파 R₁은 CPU 참조와 5210 voxel 어긋남 0(최대 0.0019), 더해진 voxel 4061(Vulkan 4062), 어두워진 채널 0. 화면 irradiance(R₁을 모음 — 가장 밝은 값 약 3.99)·합성 대조 그대로 어긋남 0. D3D12·D3D11·OpenGL ES·Vulkan software PASS.

**VC6(2026-12-13, 개정 314).**

- **셰이더**: `VoxelConeTrace.rsh`에 반각을 받는 `VoxelTraceConeApertureLight`(누적 α도 돌려준다)·`VoxelSpecularHalfAngleTan`, voxel AO CS가 `options.y`(모드 2 Deferred)면 GBuffer B roughness로 반사 cone을 추적해 `voxelSpecularTarget`(RGBA16Float premultiplied — rgb × `shading.x` specularAmplifier, a = 누적 α)을 쓴다(루트 상수 80 byte). Deferred `ReflectionEnvironmentPixel`이 SSR 뒤 층으로 얹는다(`DeferredLightingParameters::screenVoxelSpecular`).
- **CPU**: `TraceVoxelConeApertureLight`·`VoxelSpecularHalfAngleTan`·`TraceVoxelSpecular`.
- **렌더러**: `VoxelAmbientOcclusionOutputs::specular`, `AddVoxelAmbientOcclusion`이 Deferred 모드 2면 GBuffer B로 반사를 추적하고 view 루프가 `DeferredLightingInputs::screenVoxelSpecular`에 묶는다(기본 α 0 검은 1×1). Forward+ 모드 2는 Info 한 번 뒤 모드 1과 같다(VC7). `RendererSceneOutput::screenVoxelSpecular`.
- **시험**: 장면 V 모드 2 run(셋째): Deferred 화면 반사가 CPU 반사 cone과 65536 픽셀 어긋남 0(최대 0.0009–0.0046), 반사가 맞은 픽셀 6070(OpenGL ES 8115 — Subsurface 바닥을 GBuffer D 제약으로 그리지 않아 그 자리가 다른 면, Vulkan 6016), 모드 1 run과 Deferred 장면 색은 반사 α가 있는 픽셀만 다르고(5095, OpenGL ES 2913, Vulkan 5008 — 반사 없이 바뀐 픽셀 0) Forward+ 장면 색은 byte 같다. D3D12·D3D11·OpenGL ES·Vulkan software PASS.

**VC7a(2026-12-13, 개정 316).**

- **셰이더**: `VoxelConeTracing/VoxelTranslucencyVolume.rsh`(격자 상수·슬라이스 함수), `VoxelConeTrace.rsh` `VoxelTraceTranslucencyIrradiance`(축 cone 여섯), voxel AO CS 볼륨 모드(`options.z` = 격자 X — 셀 중심을 device Z 1·0.5 두 점의 view 깊이 보간으로 얻어 irradiance 대상에 쓴다), `VoxelIndirectDiffuse.rsh` `ForwardVoxelTranslucencyDiffuse`(정수 Load 여덟 trilinear — 폭 / 26 = 0이면 0), `TranslucentPass.rsf`가 확산 몫에 더한다(Thin은 확산 lighting에).
- **CPU**: `VoxelTranslucency*` 상수, `VoxelTranslucencySliceOf`·`VoxelTranslucencySliceDepth`·`VoxelTranslucencyGridSize`·`TraceVoxelTranslucencyIrradiance`, 설정 `translucencyVolume`(CVar `render.voxel_gi.translucency_volume`).
- **렌더러**: `VoxelAmbientOcclusionInputs::translucencyVolume`·`VoxelAmbientOcclusionOutputs::translucencyVolume` — 같은 pipeline의 둘째 dispatch(`Renderer.VoxelTranslucencyVolume`, AO·반사 대상은 1×1 자리), view 루프가 반투명 pass `forwardLight.indirectIrradiance`에 묶는다(없으면 검은 1×1). `RendererSceneOutput::voxelTranslucencyVolume`.
- **시험**: 단위 `VoxelConeTracing_TranslucencyVolume`(슬라이스 왕복·26·격자·−Z cone 몫). 장면 V 반투명 판 run 둘(장면 T Additive 세로 판 — 볼륨 켬·끔): 볼륨 끔 run은 볼륨이 없고, 켬 run 직접광 프레임 Deferred 볼륨 8 × 8 × 26 셀이 CPU 셀 추적과 어긋남 0(최대 0.0017, Vulkan 0.0030), 빛을 받은 셀 570, 두 경로 장면 색은 판 픽셀 950에서만 밝아지고(판 밖 변화 0, 어두워진 채널 0). D3D12·D3D11·OpenGL ES·Vulkan software PASS.

**VC7b(2026-12-13, 개정 318).**

- **셰이더**: `VoxelConeTrace.rsh` `VoxelTraceAmbientOcclusionLightRotated`·`VoxelTraceAmbientOcclusionRotated`(고리 방위 (cos θ, sin θ) 회전 — 옛 함수는 (1, 0)), voxel AO CS가 `shading.yz` 회전, `options.w`면 `VoxelTemporalHistoryTexel`(단계 표 뒤 clipToPrevClip·history 사각형, nearest, device Z 5%)로 irradiance·V·반사를 `shading.w`(0.1) 가중으로 섞고, irradiance a에 V, 새 `voxelDepthTarget`(R32Float)에 device Z를 쓴다.
- **CPU**: `VoxelConeDirections`·`TraceVoxelIrradiance`의 rotation 인자, `VoxelTemporalRotation`, 상수 `VoxelTemporalGoldenAngle`·`VoxelTemporalBlend`·`VoxelTemporalDepthTolerance`, 설정 `temporalFilter`(CVar `render.voxel_gi.temporal_filter`).
- **렌더러**: `VoxelConeTracingViewState`가 history(irradiance·반사·device Z export handle)와 extent·사각형·모드·장면 프레임(`seenSceneFrame` — 바로 다음 프레임만, `RenderView::frameIndex`는 호출자 값이라 쓰지 않는다)·n을 갖고 `AddVoxelAmbientOcclusion`이 import·export·retire한다(`retired` 인자). `VoxelAmbientOcclusionInputs` rotation·temporal·clipToPrevClip·history, `VoxelAmbientOcclusionOutputs::depth`, `VoxelConeTracingInfo` history·temporalFrame.
- **시험**: 단위 `VoxelConeTracing_TemporalRotation`(n × golden angle mod 2π, 한 칸 회전이 고리를 한 칸 민다). 장면 V 기존 run은 필터 끔(byte 같음), 시간 run(모드 2·켬, 직접광 프레임부터 카메라 +Y 40 cm): 둘째 프레임 n = 1, 두 경로 irradiance·V(Deferred는 반사까지) 65536 픽셀이 재투영 CPU 기대와 어긋남 0(최대 0.0020–0.0025), 섞인 픽셀 11000·새로 들어온 픽셀 75. D3D12·D3D11·OpenGL ES·Vulkan software PASS. VC7 끝(half-res·반투명 볼륨 시간 재투영·방향 SH는 36.4e절 후속).

### 36.6 BW5 개정(2026-12-15, 개정 380 — breakwater VCT 변경 반입)

데모 브랜치가 VoxelConeTracing을 크게 바꿨다(43장 A4 — BW/a9e474219·653e20bb1·3db5aab1c·19de157bd·b8c4ac4a3·ee66a9ccd·a88d99e78·cdb7d43ce). 각 커밋을 부모와 비교해 범용 기법과 데모 전용·근사를 나눴다. 범용 기법은 C11·CE 근거로 다시 설계해 단계마다 들인다. BW 구현은 대부분 고정 볼륨(`fixedVolume`)에 묶여 있어 그대로 옮기지 않는다.

- **들이는 것(근거).**
  - **창 밖 가시성 계속(BW/ee66a9ccd).** 직접광 가시성 광선이 그 단계 창을 벗어나면 더 넓은 단계로 올라가 같은 점부터 이어 걷는다(지금은 같은 단계 안에서 멈춘다). 바뀐 단계보다 세밀한 단계의 radiance도 무효화한다. CE 3.8 "Improved AO outside of voxelized area"와 같은 취지다.
  - **반사 대상 1×1(BW/cdb7d43ce).** 반사를 추적하지 않는 view(모드 0·1)는 반사 대상을 1×1로 두고 history 반사 읽기를 건너뛴다(비용만 — 결과 같음).
  - **시간 분할 재조명(BW/653e20bb1).** 바뀐 단계(BW1 `validRadianceLevels`)의 brick을 한꺼번에 다시 주입하지 않는다.
    - 새로 voxel화한 brick은 그 프레임에 주입한다(옛 빛을 읽지 않게).
    - 나머지는 brick 대기 목록에 넣고 순환 cursor로 프레임마다 예산만큼 다시 주입한다.
    - `VoxelClipmap::TakeUpdates`는 오래 갱신하지 않은 페이지부터 고른다(계속 바뀌는 물체가 같은 페이지를 독점하지 않게).
    - CVar `render.voxel_gi.relight_budget`(기본 0 = 지금처럼 바뀐 단계 전체). CE "Update Lighting"·brick 갱신 예산(`e_svoMaxBrickUpdates`)과 같은 취지다. 순환 예산의 직접 근거는 미확인이라 기본은 끔이다.
  - **정적·동적 층(BW/a9e474219, C11 4.2.2).** C11은 동적 물체를 매 프레임 voxel화해 정적 노드·brick을 덮지 않도록 버퍼 끝에 두고 time-stamp로 구분한다.
    - Rocks는 `RenderInstanceMovable` 행을 동적 층 clipmap에 넣는다. 동적 brick은 brick pool 끝 구간을 쓰고, 페이지 표는 칸마다 정적·동적 slot 둘(RG32Uint)이다. 추적은 두 층을 합친다(opacity max, radiance는 정적 + 동적 몫).
    - 동적 물체가 움직여도 정적 brick은 다시 voxel화하지 않는다(지금은 겹친 페이지를 다시 만든다).
    - 동적 층 갱신 예산을 따로 둔다(정적 갱신이 많아도 동적이 굶지 않게). Movable이 없으면 결과가 지금과 byte가 같다.
  - **6방향 radiance와 단계 축소(BW/a9e474219·b8c4ac4a3, C11 9절).** C11은 최세밀 단계는 무방향으로 두고, 위 단계는 6 주방향 값을 아래 단계에서 축소해 만든다. 축소는 축마다 2개를 앞→뒤로 적분한 뒤 그 방향 4개를 평균하고, 표본은 가까운 세 방향을 방향 성분으로 보간한다(메모리 1.5배).
    - 이 개정은 36.4b절 "단계 MIP 없음"(개정 307)을 바꾼다. 세밀한 창이 덮는 곳의 거친 단계는 축소값을 쓰고, 창 밖은 그 단계 자체 주입을 유지한다(BW 방식 — 카메라 clipmap에서도 결정적이다).
    - 세밀한 단계가 바뀌면 부모 범위를 다시 축소한다.
    - BW의 "진행 방향 우세 면 하나만 읽기"는 근사라 들이지 않는다(C11 세 방향 보간).
    - 방향별 bounce 전파(BW/3db5aab1c — 법선을 향한 면에만 더함)를 VC5 전파에 함께 들인다.
  - **voxel 전용 태양 그림자 주입(BW/19de157bd, C11 8.2 light-view map, CE "Sun RSM Inject").** 36.4b절은 그림자 맵을 "view마다 바뀌어 brick이 view에 묶인다"는 이유로 거부했다.
    - 이 개정은 view 그림자 맵 대신 voxel 전용 태양 직교 그림자 맵을 둔다. 창은 clipmap 단계 창에 맞추고 texel snap한다(view와 무관). directional 직접광 가시성을 voxel 광선 대신 이 맵으로 본다.
    - voxel 안 표면 평면 위 4×4 점을 비교해 평균하고, 맵 밖이면 voxel 광선으로 돌아간다.
    - 표면 깊이는 재질 voxel화의 법선 대상 a·albedo a에 둔다(형식 그대로).
    - CVar `render.voxel_gi.sun_shadow_map`(기본 0 — CE 옵션). BW처럼 고정 영역 CSM(`fixedRadius`)을 빌리지 않는다.
- **들이지 않는 것.**
  - 데모 전용: 고정 볼륨(`fixedVolume`·`volumeCenter` — clipmap 중심은 카메라다), 고정 볼륨일 때만 하는 전체 전파·첫 주입 미룸.
  - 근거 없는 근사(주의 — 후속 품질 후보): à trous 간격 4·2와 1:2:1 kernel(BW/3db5aab1c), 고정 반구 표본·같은 표면 공유·4×4 표본 분산(BW/a88d99e78·cdb7d43ce), history bilinear 4탭(BW/ee66a9ccd — VC7b nearest 유지).
- **나눔(각 단계는 구현 전에 세부 절을 덧붙인다).**

| 단계 | 내용 | 시험 |
|---|---|---|
| BW5a | 창 밖 가시성 계속, 반사 대상 1×1 | 단위: 창 밖 가시성(CPU)이 넓은 단계로 이어 걷는다. 장면 V: 창 밖 벽 그림자 CPU 대조, 모드 0·1 run byte 그대로 |
| BW5b | 시간 분할 재조명 | 단위: cursor 모형(프레임별 재주입 brick 집합, ⌈N/B⌉ 프레임 뒤 전체 주입과 같음, 새 brick은 같은 프레임), age 순 TakeUpdates. 장면 V: 예산 0은 byte 그대로, 예산 run의 프레임별 radiance CPU 대조 |
| BW5c | 정적·동적 층 | 장면 V movable 상자: 층별 CPU voxel화와 brick 일치, 페이지 표 flag, 동적 이동 때 정적 brick byte 그대로 |
| BW5d | 6방향 radiance·단계 축소·방향별 bounce | 단위: 축소 식(앞→뒤 4광선 평균)·세 방향 보간. 장면 V: 단계 k − 1 readback에서 CPU 축소 → 단계 k 면 대조(fp16), 면별 주입 참조 |
| BW5e | voxel 전용 태양 그림자 주입 | 장면 V: 그림자 깊이 readback으로 CPU가 16점 비교 → radiance 대조, 열린 바닥은 voxel 광선 결과와 같음 |

#### 36.6a BW5a 세부(개정 381)

- **창 밖 가시성.** `VoxelLightVisibility`(CPU·셰이더 같은 규칙)는 표본이 그 단계 창 밖(−1)이면 더 넓은 단계로 올라가 같은 점을 다시 표본하고, 그 뒤로는 그 단계 voxel 크기로 걷는다. 가장 넓은 단계의 창 밖이면 끝난다. 걸음 상한(64)·불투명 0.99·distance는 그대로다.
- **무효화.** 직접광 radiance 무효화 단계는 바뀐 단계(창 이동·brick 갱신)와 그보다 세밀한 모든 단계다. 세밀한 단계의 가시성 광선이 넓은 단계를 읽기 때문이다.
- **반사 대상.** 반사를 추적하지 않으면(모드 0·1, Forward+) `VoxelSpecular`는 1×1이다.
  - 셰이더는 반사를 추적할 때만 픽셀마다 쓰고, 아니면 (0, 0)에 0을 한 번 쓴다.
  - history 반사도 반사를 추적할 때만 읽는다.
  - Deferred 조명은 이미 크기로 잘라 읽으므로 결과가 같다.
- **시험.** 단위 `VoxelConeTracing_VisibilityContinuesOutsideFineWindow`: 단계 0이 비고 단계 1 창 안 x 320–640 페이지가 꽉 찬 표에서, +X 광선은 막히고(< 0.01), 벽 앞에서 끝나거나 반대 방향이면 1이다. 장면 V는 같은 규칙의 CPU 참조와 기존 대조가 그대로 맞아야 한다.
- **BW5a 구현 기록(개정 382).** 설계대로다. 장면 V는 형식 넷에서 voxel radiance가 CPU 참조와 어긋남 0이다. lit voxel은 4155에서 4154로 하나 줄었다(창 밖 벽에 막힌 광선 — 새 규칙). 반사를 추적하지 않는 Forward+ 경로의 반사 history는 1×1 0이고, Sandbox는 그 값을 읽어 0인지 본 뒤 대조에 화면 크기 0으로 쓴다.

#### 36.6b BW5b 세부(개정 383 — 시간 분할 재조명)

- **설정.** `VoxelConeTracingSettings::relightBudget`(uint32, 기본 0)과 CVar `render.voxel_gi.relight_budget`(0–4096)이다. 0이면 지금처럼 바뀐 단계 전체를 그 프레임에 다시 주입한다. 값이 바뀌면 radiance를 모두 무효화한다(주입 문맥 변경 — BW1 조건에 더한다).
- **페이지 나이.** 갱신 순서는 36.7.3절 VC8c가 정한다(재조명 예산과 무관하게 기다린 시간으로 고른다). 처음 규칙이던 `lastUpdate` 순번은 없앴다.
  - 예산이 0이 아니면 후보 사이에 순번이 다를 때 오래된 쪽을 먼저 고르고, 같으면 지금 순서(가까운 단계·거리·좌표)다. 계속 바뀌는 물체가 같은 페이지만 독점하지 않게 한다.
  - 예산 0은 순서가 지금과 같다.
- **대기 표 `VoxelRelightQueue`(Renderer/VoxelRelightQueue.h — 순수 CPU).** brick 번호로 색인한 표(brick 수만큼, 항목 = 단계·페이지·brick)와 순환 cursor다.
  - `Enqueue`는 넣거나 덮는다. `Remove`는 뺀다.
  - `Take(budget, live, out)`는 cursor부터 한 바퀴 이하를 돌며 항목을 꺼낸다. `live`(그 페이지가 아직 그 brick을 가진 점유 페이지인가)면 `out`에 넣고 예산 하나를 쓰고, 아니면 그냥 버린다.
  - 표가 비면 cursor는 0이다.
- **렌더러.** 직전 radiance를 이어 쓸 수 있고(BW1 조건) 예산이 0이 아니면 나눠 주입한다.
  - 바뀐 단계(BW5a 규칙 — 그 단계와 더 세밀한 단계)의 점유 brick을 대기 표에 넣는다.
  - 이번 프레임에 voxel화한 brick(`updates`)은 표에서 빼고 그 프레임에 주입한다(옛 빛을 읽지 않게).
  - 그 뒤 표에서 예산만큼 꺼내 함께 주입한다.
  - 표가 비면 모든 단계가 다시 유효다. 표에 남은 brick은 직전 radiance를 그대로 쓴다(지연 — 주의).
  - 이어 쓸 수 없으면(광원 변경, 다중 반사, 첫 프레임) 표를 비우고 지금처럼 단계 전체를 주입한다.
- **진단.** `RendererGpu::VoxelConeTracingInfo`에 `relightPending`(표 항목 수)과 `injectedBricks`(그 프레임 주입 brick 수)를 둔다.
- **시험.**
  - 단위: `VoxelRelightQueue` — 순환, 예산, 죽은 항목 버림, N개를 예산 B로 ⌈N/B⌉ 번에 비움, 덮어 넣기. 페이지 순서는 36.7.3절 시험이 본다.
  - Sandbox 장면 VR(voxel 재조명 — 장면 id 21, 형식 넷):
    - 바닥·상자 둘·directional 하나, 모드 1, bounces 1, 예산 4다.
    - 프레임 0에 모두 주입한다. 프레임 1에 상자 하나를 옮긴다.
    - 프레임마다 대기 수와 주입 brick 수를 읽는다. 프레임 1은 대기 > 예산이고, 그 뒤 프레임마다 주입은 (새 brick +) 예산 이하이며 대기가 줄어든다. 대기가 0이 된 프레임의 radiance는 CPU 주입 참조와 맞는다(기존 장면 V 대조 규칙).
    - 예산 0 기본은 장면 V 대조가 그대로다.
- **BW5b 구현 기록(개정 384).** 설계대로다. 셰이더는 바뀌지 않았다(C++만 — 형식 하나로 확인).
  - 단위 `VoxelRelightQueue_TakesInCursorOrderWithinBudget`·`_DropsDeadEntriesAndOverwrites`·`_ClipmapPrefersOlderPagesWithBudget`, `RendererSettings_` 13개가 통과한다.
  - 장면 VR(D3D12): 프레임별 주입/대기 28/0 → 16/14 → 4/10 → 4/6 → 4/2 → 2/0이다. 상자를 옮긴 프레임에 14 brick이 대기하고(그 프레임 주입 16은 새로 voxel화한 brick + 예산), 프레임 5에 비었다. 그 프레임 radiance는 3316 voxel이 CPU 주입 참조와 어긋남 0(최대 0.0066)이다. 장면 V(예산 0)는 그대로다.
  - 호스트 주의: 장면이 VoxelConeTracing을 쓰려면 호스트가 `Renderer::SetIndirectLightingCaps(RendererGpu::IndirectLightingCapsFor(device))`를 불러야 한다(없으면 요청이 None으로 낮아진다 — 장면 VR 첫 실행이 이것을 빠뜨렸다).

#### 36.6c BW5c 세부(개정 385 — 정적·동적 층)

- **층.** `RenderInstanceMovable` 행은 동적 층, 나머지는 정적 층이다. `VoxelClipmap` 하나가 두 층(`VoxelLayer`)을 갖는다. 창·페이지 좌표는 같고 점유·dirty·brick은 층마다 따로다(36.7.3절 VC8c에서 clipmap 둘을 하나로 합쳤다).
  - 행이 층을 바꾸면(플래그 변경) 옛 층의 옛 상자와 새 층의 새 상자를 dirty로 둔다.
  - 동적 물체가 움직여도 정적 층 페이지는 dirty가 되지 않는다. 지금은 겹친 페이지를 통째로 다시 voxel화한다.
- **brick 배분.** 두 층이 brick pool 하나를 나눠 쓴다(36.7.3절 VC8c). 처음의 고정 구간(동적 층이 마지막 ¼)은 한 층이 비어도 다른 층이 쓰지 못해 없앴다.
  - 주의: 정적 층 brick이 ¾로 준다. 큰 장면은 brick 부족(BrickOverflow)이 더 일찍 온다.
- **페이지 표(형식 그대로 R32Uint).** 칸 값 v는 다음과 같다.
  - `VoxelNoBrick`(0xFFFFFFFF)이면 두 층 모두 없다.
  - 그 밖은 하위 16비트가 정적 brick(0xFFFF는 없음), 상위 16비트가 동적 brick + 1(0은 없음)이다.
  - 동적 층이 없는 칸은 지금과 값이 같다(시험·CPU 참조 호환). brick 수 상한은 pool 256의 4096이라 16비트 안이다.
  - `VoxelPageTableEntry`·`VoxelStaticBrickOf`·`VoxelDynamicBrickOf`(CPU)와 셰이더 같은 이름 함수가 풀고 짠다.
- **표본.** 표본마다 두 층 brick의 opacity와 radiance를 더한다(삼선형 가중 합 — 선형이라 GPU의 brick 안 하드웨어 보간과 CPU의 모서리별 합이 같다). 동적 층 brick을 읽은 표본만 합한 opacity가 1을 넘으면 opacity는 1, radiance는 ÷ 합으로 정규화한다(겹친 칸이 두 배가 되지 않는다). 동적 층이 없으면 지금과 byte가 같다. CPU `SampleVoxelOpacityColor`와 셰이더 `VoxelTraceOpacityColor`가 같은 규칙이다.
  - 주의: "큰 opacity 층" 같은 비선형 선택은 GPU가 brick 안을 하드웨어로 보간한 뒤에 고르므로 CPU 모서리별 선택과 어긋나 쓰지 않는다.
- **갱신.** 한 프레임 voxel화 예산(`brickUpdatesPerFrame`·재질 한도)을 두 층이 함께 쓴다. 순서는 36.7.3절 VC8c의 점수라 어느 층도 굶지 않는다.
  - voxel화 pass는 갱신 페이지의 층 행만 그린다(정적 페이지는 정적 행, 동적 페이지는 동적 행).
  - 무효화·재조명(BW5a·BW5b)은 두 층의 바뀐 단계를 합친다. 동적 물체가 움직이면 정적 brick의 그림자도 바뀌기 때문이다.
- **주입·전파.** brick 목록은 두 층의 점유 brick이다. 주입 셰이더는 brick 단위라 바뀌지 않는다. 가시성 광선은 합친 표본을 읽는다.
- **시험.**
  - 단위: 페이지 표 칸 짜기·풀기(두 층·한 층·없음, 지금 값 호환). `SampleVoxelOpacityColor` 두 층 규칙(합, 동적 층이 있을 때만 1 넘으면 정규화, 정적만이면 지금과 같음). 두 층이 pool을 나눠 쓰고 서로를 dirty로 만들지 않음.
  - 장면 VR(동적 run — 상자 B Movable):
    - 상자를 옮긴 프레임의 voxel화 갱신이 모두 동적 층이다. 정적 brick의 opacity atlas byte가 옮기기 전과 같다.
    - 대기가 빈 프레임의 radiance가 CPU 주입 참조와 맞는다(두 층 표본).
  - 장면 V는 Movable이 없어 그대로다.
- **BW5c 구현 기록(개정 386).** 설계대로다(표본 규칙은 합·동적이 있을 때 정규화로 바로잡았다).
  - 단위 `VoxelConeTracing_LayeredPageTableEntry`·`_ClipmapBrickRange`·`_LayeredOpacitySampling`이 통과한다(VCT 19개).
  - 장면 VR 형식 넷: 정적 run은 옮긴 프레임 갱신 12개가 모두 정적 층이고 radiance 3316 voxel 어긋남 0이다. 동적 run은 갱신 12개가 모두 동적 층이고, 정적 opacity texel 변화 0이며, 대기 20 → 프레임 6에 0, radiance 3473 voxel 가운데 6개가 허용을 넘는다(최대 0.0088 — 1% 상한 안, Vulkan software 0). 장면 V는 그대로다.

#### 36.6d BW5d 세부(개정 387 — 6방향 radiance·단계 축소)

C11 9절은 최세밀 단계를 무방향으로 두고, 위 단계는 6 주방향 값을 아래 단계에서 축소해 만든다. 표본은 가까운 세 방향을 보간한다. C11의 메모리 1.5배는 sparse octree 전제다. Rocks clipmap은 단계마다 페이지 수가 같아 그 비율이 맞지 않는다. 그래서 축소 영역만 따로 둔다.

- **설정.** `VoxelConeTracingSettings::directional`(기본 거짓)과 CVar `render.voxel_gi.directional`(0)이다. 끄면 지금과 byte가 같다. 켜면 메모리가 늘고 축소 pass가 더 돈다. breakwater 비교실이 켠다.
- **축소 영역.** 단계 k(1 ≤ k < 단계 수)의 voxel 가운데, 단계 k − 1 창(world)이 덮는 것이다.
  - 단계 k voxel은 단계 k − 1 voxel 2³과 경계가 맞는다(voxel 크기 두 배). 창 원점은 단계마다 카메라 페이지 기준이라 단계 k 페이지 경계와는 반 페이지 어긋날 수 있다. 그래서 영역은 voxel 단위다.
  - 영역 크기는 축마다 8P voxel이다(단계 k − 1 창 16P voxel의 절반).
  - 영역 원점은 단계 k − 1 창 최소 voxel ÷ 2다.
- **저장.** 3D 텍스처 `VoxelDirectionalAtlas`(RGBA16Float, 8P × 8P × (8P × 6 × (단계 수 − 1)))다. slab 하나는 (단계, 면)마다 8P³이고, 면 순서는 +X, −X, +Y, −Y, +Z, −Z다.
  - texel = (rgb 미리 곱한 radiance, a 방향 opacity)다. 토로이달이 아니라 영역 원점 기준이다.
  - L4·P8이면 64 × 64 × 1152 × 8 byte(약 38 MB)다.
- **축소 CS `VoxelReduceDirectionalCompute`.**
  - 단계 k 영역 voxel마다, 면마다 자식 2³을 그 축으로 앞→뒤 합성한다: c = c앞 + (1 − a앞)·c뒤, a = a앞 + (1 − a앞)·a뒤. 그 뒤 축에 수직인 2 × 2 광선 넷을 평균한다(C11 9절).
  - 면 +X는 +X로 나아가는 cone이 보는 값이라 앞이 작은 x다.
  - 자식 값은 단계 k − 1 texel을 그대로 읽는다(필터 없음 — 두 층 합·정규화는 BW5c와 같다). k − 1 ≥ 1이고 자식이 그 단계 축소 영역 안이면 자식은 무방향 값 대신 그 단계의 방향 값(같은 면)이다(C11 재귀).
  - 낮은 단계부터 돈다(단계 1 → 마지막).
  - 다시 하는 때: 그 프레임에 radiance를 주입했거나 창이 움직였을 때, 영역 전체를 다시 축소한다(결정적).
- **표본.** 화면 voxel pass의 cone 추적(AO·irradiance·반사·반투명 볼륨)은 단계 k ≥ 1의 표본 점이 축소 영역 안이면 방향 값을 쓴다. 영역 안은 연속 voxel 좌표(중심이 정수)가 축마다 [0, 8P − 1]이라 삼선형 모서리 여덟이 모두 영역 안이다.
  - 진행 방향 d에 대해 면 셋(축마다 d 부호 쪽)의 삼선형 값을 |d 성분| ÷ Σ|d 성분|로 섞는다(C11 "three closest directions").
  - 영역 밖이나 단계 0은 지금처럼 무방향 표본이다.
  - 직접광 가시성 광선(주입)은 무방향 그대로다(주의 — 거친 단계 주입은 영역 밖에서만 쓰인다).
- **bounce.** 전파와 전파의 cone 모으기는 무방향 그대로다(주의 — 반사 단계마다 축소를 다시 하지 않는다). 단계 0과 영역 밖 단계에 전파되고, 영역 안 위 단계는 축소가 전파 결과를 다시 모은다.
  - BW의 "법선을 향한 면에만 더하는 방향별 bounce"는 들이지 않는다(36.6절 개정 — 축소가 방향을 만든다).
- **CPU.**
  - `ReduceVoxelDirectionalReference(source, radiance, level, voxel, face)`: 같은 식을 재귀로 계산한다(단계 k − 1이 영역 안이면 그 단계 방향 값을 재귀로).
  - `SampleVoxelDirectionalColor`.
  - cone 추적 참조(`TraceVoxelIrradiance` 등)는 `settings.directional`이면 같은 규칙을 쓴다. GPU 방향 atlas를 읽지 않고 아래 단계 readback에서 직접 계산한다(독립 참조).
- **시험.**
  - 단위: 축소 식(면 ± 대칭, 꽉 찬 앞 voxel은 뒤를 가림, 빈 voxel은 통과), 세 방향 가중, 영역 판정, 끄면 지금 표본.
  - 장면 V 방향 run(모드 2, `directional` 켬, bounces 2):
    - 방향 atlas readback을 CPU 축소 참조와 대조한다(fp16 허용).
    - irradiance·반사·AO를 방향 규칙 CPU 추적과 대조한다.
    - 기존 run(끔)은 byte 그대로다.
- **나눔.** BW5d1(CPU — 설정·CVar, 축소·방향 표본 참조, cone 추적 참조의 방향 규칙, 단위 시험 — GPU 동작 그대로)과 BW5d2(GPU — 방향 atlas·축소 CS·추적 셰이더·장면 V 방향 run)로 나눈다.
- **BW5d1 구현 기록(개정 388).** 설계대로다. `VoxelConeTracingSettings::directional`·CVar `render.voxel_gi.directional`(0), 방향 atlas 배치(`VoxelDirectionalRegionSize`·`TexelCount`·`RegionOrigin`·`Index`), `BuildVoxelDirectionalReference`·`SampleVoxelDirectionalColor`, `VoxelOpacitySource::directional`을 두었다. CPU cone 추적은 설정이 켜지고 방향 자료가 있으면 단계 ≥ 1 축소 영역에서 방향 표본을 쓴다(끄면 그대로). 단위 `VoxelConeTracing_DirectionalReduction`(앞 판 가림·빈 앞 판 통과·세 방향 가중·영역 밖)이 통과한다. GPU는 BW5d2까지 그대로다.

- **BW5d2 GPU 세부(개정 389).**
  - **텍스처 둘(홀짝).** 축소 CS가 단계 k − 1의 방향 값을 읽으며 단계 k를 쓰려면 typed UAV load(RGBA16F)가 필요한데, D3D11·GLES는 보장하지 않는다. 그래서 단계 홀짝으로 나눈다.
    - `VoxelDirectionalOdd`는 단계 1·3·5·7(slab 번호 (k − 1) ÷ 2), `VoxelDirectionalEven`은 단계 2·4·6(slab 번호 k ÷ 2 − 1)이다. 각각 S × S × (S × 6 × slab 수, 최소 1)이고 RGBA16Float이다.
    - 단계 k는 자기 홀짝 텍스처에 UAV로 쓰고, 단계 k − 1(≥ 1)은 다른 텍스처를 SRV로 읽는다.
    - CPU 배치(36.6d절 칸 번호)와는 Sandbox readback이 칸을 옮겨 대조한다.
  - **축소 CS `VoxelReduceDirectionalCompute`.** 단계마다 dispatch 하나다(S × S × (S × 6) 스레드, 4³ 그룹). 루트 상수는 (단계 수, P, pool, S), (단계 k, 아래 단계 방향 여부, 읽을 slab z, 쓸 slab z), 자식 영역 이동(단계 k − 1 축소 영역 원점과 단계 k − 1 창 최소 voxel의 차 — 창 원점 페이지 × 16 − 단계 k − 2 창 원점 페이지 × 8)이다. 자식 voxel 위치는 축 성분을 고르는 식으로 만든다(FXC는 벡터 성분에 변수 색인으로 쓰지 못한다). 자원은 opacity atlas·페이지 표·단계 표·radiance atlas(읽기), 아래 단계 방향 텍스처(읽기 — 단계 1은 1×1×1 자리), 쓰기 방향 텍스처다.
  - **다시 하는 때.** 그 프레임에 주입 pass가 돌았거나(`injectedBricks` > 0 또는 전체 주입) 바뀐 단계가 있으면 축소한다. 아니면 export해 둔 두 텍스처를 import해 이어 쓴다.
  - **표본 셰이더.** voxel AO CS만 방향 텍스처 둘을 읽는다. 켬 표지는 루트 상수 `grid.w`의 비트 1이고, 비트 0은 법선 출처다(상수 크기 그대로). 주입·전파 CS는 그대로다.
  - **CPU 참조 쓰임.** Sandbox는 화면 pass 대조(irradiance·반사·AO·반투명 볼륨)에만 방향 자료를 준다. 전파 대조(`BounceVoxelRadianceReference`)는 무방향이다.
- **BW5d2 구현 기록(개정 390).** 설계대로다.
  - **엔진.** `VoxelReduceDirectionalCompute`(`VoxelReduceConstants`·`VoxelReduceParameters`), `VoxelDirectionalDesc`, `AddVoxelReduceDirectionalPasses`(단계 1부터 위로 dispatch 하나씩), 렌더러 `AddVoxelDirectional`(축소 또는 import·export·옛 텍스처 은퇴)을 두었다. voxel AO CS는 `VOXEL_TRACE_DIRECTIONAL`로 방향 표본 경로를 컴파일하고 `grid.w` 비트 1로 켠다. 끄면 방향 텍스처 자리에 radiance atlas를 묶고 표본을 건너뛴다(HLSL `?:`는 양쪽을 다 계산하므로 `if`로 가른다).
  - **FXC 제약.** 벡터 성분에 변수 색인으로 쓰지 못하고(X3500), 값을 돌려주는 함수의 중간 return은 미초기화 경고(X4000)가 된다. 자식 위치는 축마다 성분을 고르는 식으로, 자식 값은 결과 하나로 모아 끝에서 돌려준다.
  - **장면 V 방향 run.** 반사 run 설정에 `directional`을 켠 run이다. 방향 atlas readback을 CPU 축소와 칸마다 대조하고(네 형식 모두 3,145,728칸, 덮인 칸 7,590, 불일치 0, 최대 0.0022 — Vulkan 0.0015), 화면 AO·irradiance·반사를 방향 규칙 CPU 추적과 대조한다(AO·irradiance 불일치 0, 반사 D3D12·D3D11 1/65,536 — 허용 1% 안, GLES·Vulkan 0). 반사 합성 대조(모드 1 run과의 장면 색 차)는 무방향 run만 본다. 방향 run은 확산 GI도 방향 표본으로 달라져 무방향 모드 1 run과 비교할 수 없고, 합성 규칙은 방향과 무관하다.

#### 36.6e BW5e 세부(개정 391 — voxel 전용 태양 그림자 주입)

- **설정.** `VoxelConeTracingSettings::sunShadowMap`·CVar `render.voxel_gi.sun_shadow_map`(기본 0 — CE "Sun RSM Inject"처럼 선택)이다. 켜면 장면 그림자 directional(26.2절 — CSM과 같은 선택, `castShadows`·우선순위·밝기·행)의 directional 주입 가시성을 voxel 전용 태양 그림자 맵으로 본다. 다른 directional·local 광원은 voxel 광선 그대로다.
- **그림자 view.** 그림자 view 종류 `ShadowViewKind::VoxelSun`을 더한다. 장면 그림자 frame(26.3절)에 붙여 같은 atlas·같은 depth pass(`MeshPass::ShadowDepth`·`ShadowMaterial`)로 그린다(새 그리기 경로를 만들지 않는다).
  - VCT를 쓰는 view(36.4a절 결정)마다, clipmap 단계 k마다 하나다(`viewIndex` = view 번호, `index` = 단계). 단계마다 voxel 크기가 두 배라 맵도 단계마다 둔다(voxel당 texel 수를 같게).
  - 직교 투영이다(cascade와 같은 식 — 투영·caster 판정·깊이 pass 상수는 "직교 그림자" 판정으로 cascade와 함께 쓴다). 중심은 단계 k 창(`VoxelPageOf(camera) − P/2` 페이지부터 P 페이지) 중심이고, 반폭 R은 창 외접구 반지름(창 한 변 × √3 ÷ 2)이다. 깊이 범위는 ±max(R, `ShadowMinDepthRange`)다(cascade와 같다 — 광원 쪽 범위 밖 caster는 깊이 pass가 깊이 0으로 눌러 그대로 가린다).
  - 타일은 2R ÷ voxel 크기 × `VoxelSunTexelsPerVoxel`(2) + 2·border를 2의 거듭제곱으로 올린 값이고 안쪽은 타일 − 2·border다(기본 설정 P 8 → 타일 512, 안쪽 504). 광원 공간 x·y는 그 texel 크기로 snap한다(view 방향과 무관 — 창은 페이지 단위로만 움직인다).
  - 저장 깊이 bias는 0이다(수신 쪽 법선 offset이 맡는다). 캐시는 쓰지 않는다(정적·움직임 몫으로 나누지 않는 cascade와 같다 — 매 프레임 그린다).
  - atlas 배치는 기존 `PackShadowAtlas`가 한다(VoxelSun view는 목록 끝). 강등·생략도 기존 규칙과 Warning을 따른다. 배치 안 된 단계는 voxel 광선으로 돌아간다.
  - 광원 데이터의 그림자 칸(26.7절)에는 넣지 않는다(화면 조명은 VoxelSun view를 읽지 않는다).
  - Renderer는 VCT 설정을 `Renderer::SetVoxelConeTracingSettings`로 받는다(RendererGpu가 생성 때 넣는다 — 창 계산과 켬 여부).
- **표면 깊이.** 재질 voxel화가 voxel 안 표면 위치를 남긴다.
  - `VoxelMaterialPixel`은 법선 MRT a에 slice 안 깊이(clip z — voxel 최소 면부터 그 축 + 방향으로 0–1)를 더한다(가산 블렌드 — 덮음으로 나누면 평균).
  - 모으기 CS는 평균 법선의 절댓값이 가장 큰 축(같으면 x → y → z)을 깊이 축으로 고르고, 그 축 투영 타일의 덮음이 있으면 그 평균 깊이를 albedo atlas a(RGBA8)에, 축 번호를 emissive atlas a(0·1·2, 없으면 3)에 쓴다. 덮음이 없거나 방향 없는 voxel은 깊이 0.5·축 3이다.
  - albedo a는 지금까지 opacity 사본이었다(읽는 곳은 Sandbox 대조뿐 — 대조를 바꾼다). 형식은 그대로다.
- **주입 가시성.** 주입 CS는 그 광원이 태양이고 voxel에 방향 법선과 깊이 축(< 3)이 있으면, 표면 평면 위 4 × 4 점을 태양 맵과 비교한 평균을 가시성으로 쓴다.
  - 점: 깊이 축 a의 두 수직 축 (u, v) = ((i − 1.5) ÷ 4, (j − 1.5) ÷ 4) voxel, a 성분은 평면 식 d − 0.5 − (n_u·u + n_v·v) ÷ n_a(voxel 중심 기준)다. |a 성분| > 0.5인 점(voxel 밖)은 뺀다. 각 점을 법선으로 `VoxelSunNormalOffsetTexels`(1.5) texel만큼 옮긴다.
  - 비교: 그 단계 VoxelSun 행렬(voxel view 카메라 기준 translated world)로 clip을 구해 타일 안쪽(border 제외) texel을 `Load`하고 clip z ≤ 저장 깊이면 보인다. 한 점이라도 안쪽 밖이거나 clip z가 [0, 1] 밖이면 맵을 쓰지 않는다(−1 → voxel 광선). 남은 점이 없어도 voxel 광선이다.
  - 자료: 광원 표 버퍼(`voxelLights`) 뒤에 머리 float4(태양 광원 번호, 단계 마스크, atlas 크기, 0)와 단계마다 float4 넷(안쪽 clip x·y·z 식 — voxel view 카메라 기준 translated world → 안쪽 영역 ±1 행렬 `MakeVoxelSunLevel`의 열, 타일 (안쪽 x, 안쪽 y, 안쪽 해상도, texel 한 변 cm))을 붙인다. 태양이 없거나 꺼지면 머리의 단계 마스크가 0이다. 그림자 atlas는 `voxelSunDepth`(SRV)로 묶는다(없으면 1×1 대체 atlas).
- **무효화.** 켬일 때 단계 k의 VoxelSun 투영(행렬·해상도·배치 여부)이 바뀌거나 `PathTracingInvalidation`(장면 변경)이 바뀌면 단계 k와 그보다 세밀한 단계를 바뀐 단계로 둔다(36.6a절 규칙 — 창 밖 caster도 그림자를 바꾼다). 시간 분할 재조명이면 대기 표로 간다(36.6b절). 설정 켬·끔이 바뀌면 전 단계다.
- **CPU 참조.** `VoxelSunShadowSource`(atlas 깊이 float 배열·크기, 단계별 행렬·타일, 태양 광원 번호)를 `InjectVoxelRadianceReference`가 선택 인자로 받아 같은 식으로 가시성을 구한다(없거나 −1이면 voxel 광선). `VoxelSunVisibilityReference`를 공개해 단위 시험이 직접 부른다.
- **나눔.**
  - BW5e1(CPU·자료 — 설정·CVar, `ShadowViewKind::VoxelSun`·`MakeVoxelSunShadow`·직교 판정 정리, 표면 깊이 MRT·모으기, `VoxelSunVisibilityReference`·CPU 주입 선택 인자, 단위 시험, Sandbox albedo a 대조 바꿈 — 주입 GPU는 그대로).
  - BW5e2(GPU·장면 — Renderer VoxelSun view 생성·광원 칸 제외, 주입 CS·자료·무효화, 장면 V 태양 맵 run).
- **시험.**
  - 단위: `MakeVoxelSunShadow`(중심·반폭·깊이 범위·해상도·snap), `VoxelSunVisibilityReference`(평평한 바닥 위 열린 하늘 1, 가리개 아래 0, 반쯤 걸친 가리개는 점 비율, 타일 밖 −1, voxel 밖 점 제외), 그림자 frame이 VoxelSun view를 광원 칸에 넣지 않음.
  - 장면 V 태양 맵 run(모드 1, `sunShadowMap` 켬): radiance atlas를 readback 그림자 atlas·재질 atlas로 만든 CPU 주입과 대조하고, 맵을 쓴 voxel 수가 0보다 크며, 두 방식 모두 가시성 1인 열린 바닥 voxel은 voxel 광선 run과 radiance가 같다(허용 안). 재질 대조는 albedo a를 깊이(0–1)·emissive a를 축(0–3)으로 본다.
- **BW5e1 구현 기록(개정 392).** 설계대로다.
  - `VoxelConeTracingSettings::sunShadowMap`·CVar `render.voxel_gi.sun_shadow_map`(0), `ShadowViewKind::VoxelSun`·`IsOrthographicShadow`(투영·caster 판정·linear 깊이·전이 배율·수신 bias·깊이 pass 광원 쪽 clamp), `MakeVoxelSunShadow`·`MakeVoxelSunLevel`, VoxelSun은 캐시·정적 몫 나눔·광원 그림자 칸에서 뺀다.
  - 재질 voxel화가 slice 깊이를 법선 MRT a에, 모으기 CS가 표면 깊이를 albedo a·깊이 축을 emissive a에 쓴다. `VoxelSunVisibilityReference`와 `InjectVoxelRadianceReference`의 선택 인자 `VoxelSunShadowSource`를 두었다(주입 GPU는 BW5e2까지 그대로 — 결과 byte 그대로).
  - 단위 `ShadowSetup_VoxelSunProjection`·`VoxelConeTracing_SunShadowVisibility`가 통과한다. 장면 V 재질 대조는 깊이 축(0–3 정수, 축이 있으면 방향 법선·축 정렬 법선의 주축)을 보고 형식 넷 모두 방향 voxel 4,794개 전부 축이 있고 어긋남 0이다.
- **BW5e2 구현 기록(개정 393).** 설계대로다.
  - `Renderer::SetVoxelConeTracingSettings`(RendererGpu 생성 때), `BuildShadows`가 VCT view마다 단계마다 VoxelSun view를 목록 끝에 붙인다. 주입 CS는 `voxelSunDepth`(장면 그림자 atlas — 없으면 1×1 대체)와 광원 표 뒤 태양 자료를 읽는다. `AddVoxelInjection`이 단계별 world 자료·`PathTracingInvalidation`·켬 여부로 바뀐 단계를 고른다.
  - `VoxelMaxLevels`를 공개 상수로 옮겼다(view 상태 단계 배열).
  - 단위 `RendererShadows_VoxelSunViews`(VCT view만 단계마다, CSM 뒤, 광원 칸 단 넷 그대로, 끄면 없음)가 통과한다.
  - 장면 V 태양 맵 run(모드 1, `sunShadowMap` 켬 — directional이 처음부터 그림자를 드리운다)은 직접광 프레임 그림자 atlas(D16)·VoxelSun 자료를 읽어 CPU 주입과 대조한다(D3D12 5,210 voxel 어긋남 0). 맵을 쓴 voxel 2,401개 가운데 voxel 광선과 다른 값이 1,956개이고, 두 방식 CPU 가시성이 같은 빛 받은 voxel 2,198개는 voxel 광선 run과 radiance가 같다(어긋남 0).
- **BW5 끝.** BW5a–BW5e를 모두 들였다(36.6절 표).

### 36.7 VC8 갱신 비용 개정(2026-12-25, 개정 728)

공중 항모 데모에서 SVOTI를 켜면 RTX 3070 Ti(3440×1440)가 60 fps에서 10 fps로 떨어졌다. 이 절은 잰 원인과 고치는 방법이다.

**잰 값**(GTX 1060, 1280×720, pass별 중앙값 ms, 모드 1):

| pass | 항모 옆 | 터널 안 |
|---|---|---|
| `Renderer.VoxelMaterial` | 112.0 | 3.8 |
| `Renderer.VoxelAmbientOcclusion` | 2.4(모드 2는 4.3) | 1.2(2.1) |
| `Renderer.VoxelizeOpacity` | 0.6 | 0.1 미만 |
| 주입·시간 필터·반투명 볼륨 | 0.3 미만 | 0.3 미만 |

`brick_updates_per_frame`을 1로 줄이면(동적 갱신 2 → 1) `VoxelMaterial`이 56.0 ms로 정확히 반이 된다. 원인은 화면 추적이 아니라 재질 voxel화다.

**원인.**

1. 갱신 brick 하나에 3축 × 16 slice = 48번을 그리는데, 삼각형을 고르지 않고 메시 전체를 그린다. 항모는 1,259,085 삼각형이라 brick 둘에 1억 2천만 삼각형이다.
2. 항모가 조금씩 흔들려 모든 페이지가 프레임마다 dirty가 된다.
3. 재조명 예산이 0이면 `TakeUpdates`가 (단계, 거리) 순으로만 고른다. 계속 dirty인 장면에서는 늘 같은 페이지 둘이 이겨 나머지 페이지와 먼 단계는 한 번도 만들어지지 않는다. 비용은 크고 간접광은 거의 없다.
4. 점유를 메시 상자로 정해 빈 하늘 페이지까지 brick을 받는다. 항모의 상자는 단계 0 페이지 3,248개와 겹치지만 삼각형이 있는 페이지는 약 900개다.
5. 모드 0은 opacity만 쓰는데도 재질 voxel화와 주입을 한다.

#### 36.7.1 VC8a — 쓰지 않는 일을 하지 않는다

- 모드 0이면 재질 atlas를 만들지 않고 재질 voxel화·주입을 하지 않는다. 모드를 바꾸면 clipmap을 다시 만든다(지금 "재질 집합이 붙거나 떨어짐"과 같은 길이다).
- skinned 메시 행은 voxel화하지 않는다. opacity CS는 skinning 전 위치를 읽어 bind pose를 voxel로 만들고, 재질 pass는 이미 거른다.
- `affectDynamicIndirectLighting`이 꺼진 행도 voxel화하지 않는다. 숨은 행은 `affectIndirectLightingWhileHidden`이 켜졌을 때만 넣는다(`IsVoxelizedFlags` — Radia의 장면과 같은 규칙, 개정 806).
- `bounces` 0은 1과 같은 결과이므로 주입 결과를 1처럼 이어 쓴다.

#### 36.7.2 VC8b — 삼각형 묶음

메시를 공간으로 모인 128 삼각형 묶음으로 나누고, 페이지와 겹치는 묶음만 voxel화한다.

- **쿠킹.** 정적 메시 쿠킹이 section마다 삼각형을 공간 순서로 다시 놓는다(`OrderStaticMeshClusters`). 삼각형 중심의 가장 긴 축으로 되풀이해 나누고, 나누는 자리는 묶음 크기의 배수다. 같은 입력이면 같은 순서다(같은 값은 원래 순번으로 가른다). 묶음 하나 이하인 section은 원래 순서 그대로다. `OptimizeStaticMeshOrder`(MeshAnimationAssets 5.7.3절)가 정점 cache 순서를 정한 뒤, 정점을 처음 쓰이는 순서로 놓기 전에 부른다. 그래서 묶음 안에는 cache 순서가 남고 정점은 마지막 삼각형 순서를 따른다.
  - 원본 순서로 자르면 안 된다. 항모에서 묶음 상자의 가장 긴 변(p90)이 143 m라 거의 모든 페이지에 걸린다. 공간으로 나누면 7.1 m다.
  - 삼각형을 그리는 순서가 바뀐다. UE도 정점 cache 최적화로 순서를 바꾸므로 반투명 메시의 안쪽 순서는 약속하지 않는다.
- **자료.** 묶음마다 local 상자(최소·최대, Float3 둘 = 24 byte)를 LOD 덩어리의 stream `clusters`로 둔다. section 순으로 잇고 section의 묶음 수는 ⌈삼각형 수 ÷ 128⌉이다. `StaticMeshBuildVersion`을 올려 다시 쿠킹한다. 묶음이 없는 메시(skinned, 절차 메시, 에디터 소스)는 section 전체가 묶음 하나다. 그런 메시는 페이지마다 전체를 그리므로 큰 메시는 쿠킹해서 쓴다.
- **렌더 메시.** `RenderMeshDesc::clusters`가 상자를 넘기고 `RenderMeshTable`이 복사한다.
- **그리기.** CPU가 페이지 상자를 메시 공간으로 옮겨 묶음과 겹침을 본다. 이어진 묶음은 index 구간 하나로 합친다. 묶음 32개씩 합친 상자를 먼저 보아 검사 수를 줄인다. opacity CS는 그 구간만 dispatch하고, 재질 slice는 slice 두께와 겹치는 구간만 그린다. 빈 slice는 그리지 않는다.
  - 결과는 지금과 같다. 빼는 삼각형은 그 slice에서 잘려 나가던 것이다.
  - 수를 CPU가 알므로 GPU 압축과 간접 그리기는 쓰지 않는다. D3D11·OpenGL ES도 같은 길이다.
  - 인스턴스를 묶어 그리던 것은 묶음 하나인 메시에만 남긴다. 행마다 겹치는 구간이 다르다.
  - 위치를 바꾸는 머티리얼(WPO)은 재질 slice의 묶음 상자를 최대 변위만큼 넓혀 고른다. 최대 변위를 정하지 않은 머티리얼(0)이면 전체를 그린다. opacity는 옮기기 전 위치로 만들므로 넓히지 않고, 그 위치가 겹치지 않는 페이지는 비어 있는 것으로 본다.

#### 36.7.3 VC8c — 갱신할 페이지 고르기

- **움직임 문턱.** 행은 단계마다 마지막으로 dirty로 둔 자세를 기억한다. 상자 꼭짓점이 그 자세에서 그 단계 voxel의 ¼ 넘게 움직였을 때만 그 단계의 옛·새 상자를 dirty로 둔다. 메시·정점(`hasDynamicVertices`)·머티리얼 배정·층이 바뀌면 바로 dirty다. 컴파일을 기다리던 머티리얼이 준비된 것도 배정이 바뀐 것으로 본다.
- **머티리얼 값.** 색·텍스처처럼 값만 바뀌면(`RenderMaterial::revision`) 16프레임에 한 번까지 다시 만든다. 미룬 변경은 간격이 차면 반영한다.
- **순서.** 페이지가 dirty가 된 순번(`dirtySince`)을 기억한다. 이미 dirty인 페이지를 다시 dirty로 두어도 바뀌지 않는다.
  1. 아직 만들지 않은 페이지가 예산의 절반까지 먼저다. 먼 단계부터, 같은 단계는 카메라와 가까운 순이다.
  2. 나머지는 점수 `(지금 − dirtySince + 1) × 2^(단계 수 − 단계) ÷ (1 + 거리)`가 큰 순이다. 같으면 단계, 거리, z, y, x 순이다.
  3. 한쪽이 남긴 예산은 다른 쪽이 쓴다.
  - 가까운 페이지가 더 자주 갱신되고, 점수는 기다릴수록 계속 커지므로 어떤 페이지도 굶지 않는다. 재조명 예산에 따라 순서가 달라지던 규칙(36.6b절)은 없앤다.
- **비용.** 페이지마다 재질 slice에 그릴 삼각형 수(겹친 묶음 × 걸친 slice 수 × 128)를 재고, 한 프레임 합이 상한(2²⁰)을 넘기 전까지만 고른다. 첫 페이지는 상한보다 커도 고른다.
- **빈 페이지.** 고른 페이지와 겹치는 묶음이 없으면 brick을 주지 않고 "비어 있음"으로 적는다. 다시 dirty가 될 때까지 검사하지 않으며 예산도 쓰지 않는다. 한 프레임의 검사 수에는 상한이 있다.
  - "아직 만들지 않음"에서 "비어 있음"이 된 것도 표가 바뀐 것이므로 그 단계를 다시 비춘다.
  - 표면이 있는 페이지가 없어 atlas를 만들지 않은 프레임에도 검사 결과를 잊지 않는다. 잊으면 같은 페이지만 되풀이해 재고 끝내 시작하지 못한다.
- **brick이 모자랄 때.** 우선순위(먼 단계 먼저, 같은 단계는 가까운 페이지 먼저)가 더 낮은 페이지의 brick을 빼앗는다. 그런 페이지가 없으면 그 후보만 건너뛰고 다음 후보를 본다.
- **층.** 두 층이 brick pool 하나와 갱신 예산 하나를 함께 쓴다. 한 층에 행이 없으면 다른 층이 모두 쓴다.
- **아직 만들지 않은 페이지의 표본.** 페이지 표가 "비어 있음"과 "아직 만들지 않음"을 가른다(두 층 모두 칸의 16비트 값 0xFFFE). 표본이 아직 만들지 않은 페이지에 걸리면 한 단계 넓은 표본을 쓴다. 가장 넓은 단계면 비어 있는 것으로 본다. CPU 참조도 같은 규칙이다.

#### 36.7.4 표면에서 cone을 시작하는 거리

처음 규칙은 표면에서 최소 voxel(50 cm)만 떨어져 시작했다. 카메라에서 먼 표면은 2–4 m voxel로만 남아 있어 cone이 자기 표면에 바로 막혔다. 항모 바닥이 검게 나온 원인이다.

- 표면 voxel 크기 v = 표면 위치를 담은 가장 가는 단계의 voxel 크기다. 창 가장자리에서 4 voxel 넘게 안쪽이고 그 페이지가 만들어진 단계만 센다. 그런 단계가 없으면 가장 넓은 단계다.
- cone은 P + N × v에서 시작하고 t는 v부터다. 지름은 max(v, 2t·tan)이다. 끝 거리는 max(`coneMaxLength`, 4v)다(먼 표면의 voxel이 `coneMaxLength`보다 커도 몇 걸음은 걷는다).
- **반사 cone은 `coneMaxLength`에서 멈추지 않고 가장 넓은 단계의 창 끝까지 걷는다**(64걸음 상한은 그대로다). `coneMaxLength`는 확산·가림이 모으는 거리다. 반사에도 걸면 그보다 먼 벽이 "맞은 것 없음"이 되어 반사 capture·sky 반사로 바뀐다. 지름이 12 m보다 큰 터널에서 금속 벽이 회색 하늘을 비추고 그 경계가 톱니로 보인 원인이다. 걸음은 cone 지름의 반이라 거칠수록 적은 걸음으로 멀리 간다.
- bounce는 brick의 단계부터 같은 규칙으로 찾는다.
- 반투명 볼륨은 표면이 없으므로 최소 voxel에서 시작한다.
- 카메라 가까이(단계 0)는 처음 규칙과 같은 값이다.

#### 36.7.5 directional 광선의 거리

처음 규칙은 directional 가시성 광선을 `coneMaxLength`(12 m)에서 끝냈다. 폭 34 m 터널의 안쪽 벽은 반대쪽 벽에 닿기 전에 광선이 끝나 햇빛을 받는 것으로 계산됐다.

- directional 광선은 가장 넓은 단계의 창 끝까지 걷는다. 16걸음마다 한 단계 넓은 voxel로 옮긴다. 걸음 상한은 16 × (단계 수 − 1) + 16 × 페이지 수라 창 끝에 먼저 닿는다. 64였을 때는 25 cm voxel에서 60 m만 보아 긴 터널에 햇빛이 샜다.
- point·spot·rect는 처음처럼 광원까지 그 단계로 걷는다.

#### 36.7.6 VC8d — 반 해상도 추적

VC8a–c 뒤에는 화면 추적이 가장 큰 비용이다(GTX 1060, 1280×720에서 3.9–7.3 ms, 다른 작업이 GPU를 함께 쓰던 값). 결과는 voxel 크기만큼 부드러우므로 가로·세로 반으로 추적하고 키운다.

- **설정.** `render.voxel_gi.half_resolution`(기본 1 — CE `e_svoTI_ResScaleBase` 2). 0이면 화면 해상도로 추적한다.
- **추적.** ⌈크기 / 2⌉ 격자의 texel마다 2×2 픽셀 가운데 하나를 추적한다. 시간 필터를 켜면 그 자리를 프레임마다 (0,0)·(1,1)·(1,0)·(0,1)로 옮긴다. history도 반 크기로 둔다. 화면 사각형은 (0, 0)부터 담는다.
  - 물체 가장자리의 texel은 프레임마다 앞뒤 표면을 오간다. 재투영한 자리의 깊이가 맞지 않으면 둘레 3×3에서 같은 표면(깊이 차 5% 안에서 가장 가까운 것)의 history를 쓴다.
- **키우기.** `VoxelAmbientOcclusionUpsampleCompute`가 픽셀마다 둘레 texel 넷을 bilinear × 접평면 거리 × 법선 가중으로 섞는다.
  - 접평면 거리 가중은 1 − |(P_texel − P)·N| ÷ (0.02 × 카메라 거리)다. 법선 가중은 (N·N_texel)⁴이고 GBuffer가 있을 때만 쓴다.
  - 맞는 texel이 없으면 접평면에 가장 가까운 texel을 쓴다. 넷 모두 하늘이면 V = 1, 빛은 0이다.
  - 화면 AO와 섞는 일은 이 pass가 화면 해상도로 한다.
- 키우는 CS가 없는 옛 쿠킹은 화면 해상도로 추적한다.
- **시험.** 시간 필터를 끄면 texel 값은 화면 해상도 추적의 짝수 픽셀 값과 같다. 장면 V가 그 값을 CPU로 키운 기대와 두 경로를 대조한다. 나머지 장면 V run은 화면 해상도다.

#### 36.7.7 광원이 바뀌었을 때 다시 주입하는 범위

처음에는 광원 하나만 바뀌어도 모든 brick을 다시 주입했다. 엔진 불꽃처럼 움직이는 광원이 있으면 프레임마다 전부였다(GTX 1060 터널에서 4.7 ms). 재조명 예산도 이 경우에는 쓰이지 않았다.

- 지난 주입의 광원 목록과 이번 목록을 광원 표의 행 번호로 짝짓는다(`VoxelLightChanges`).
- 바뀐 local 광원은 옛 반경과 새 반경이 닿는 페이지의 brick만 다시 주입한다. 반경 밖에서는 감쇠가 0이므로 결과는 전부 다시 주입한 것과 같다.
- directional이나 반경이 없는 광원이 바뀌면 전부 다시 주입한다. 색이 0인 광원은 세지 않는다.
- 재조명 예산(`relight_budget`)이 0이면 그 프레임에 모두, 아니면 대기 표에 넣고 예산만큼 나눠 다시 주입한다. 깜박이는 광원이나 천천히 도는 해도 예산을 넘지 않는다. 이번 프레임에 voxel화한 brick만 예산과 따로 그 프레임에 주입한다.
- brick마다 닿는 광원 번호 목록을 CPU가 만들어 광원 표 뒤에 붙인다. 주입 CS는 그 광원만 본다. 결과는 같다.
- **전파(bounce 2·3).** 전파 단계마다 atlas를 하나씩 두고 이어 쓴다(처음에는 프레임마다 모든 brick을 다시 주입하고 전파했다). brick 하나를 다시 비출 때 직접광부터 마지막 전파까지 차례로 다시 쓴다. 전파는 이웃 brick의 앞 단계 값을 읽으므로 무엇이든 바뀌면 모든 brick이 대상이다.
  - 예산이 0이면 바뀐 프레임에 모두 다시 만들고, 바뀐 것이 없으면 아무것도 하지 않는다.
  - 예산이 있으면 모든 brick을 대기 표에 넣고, 표가 빈 뒤 전파 수만큼 한 번씩 더 돈다. 변화가 멈추면 모두 다시 만든 것과 같은 값으로 모인다.
- 공중 항모 데모는 `relight_budget`을 64로 둔다.

#### 36.7.8 완료 기준

- 항모 옆과 터널 안에서 `VoxelMaterial` + `VoxelizeOpacity`가 GTX 1060에서 2 ms 안이다.
- 항모가 흔들리는 장면에서 모든 점유 페이지가 정해진 프레임 안에 만들어진다.
- 묶음을 골라 만든 brick이 메시 전체로 만든 brick과 같다(장면 V의 CPU 참조 voxel화 비교가 그대로 통과한다).
- 장면 VR: 상자와 point 광원을 함께 옮긴 뒤 나눠 비춘 결과가 CPU 주입 참조와 같다. bounce 2 run은 전파도 CPU 참조와 같다.
- 단위 시험: 묶음 순서의 결정성·section 경계·상자가 모든 삼각형을 담음, 문턱 앞뒤, 굶지 않음(계속 dirty인 페이지가 많아도 모두 한 번 이상 뽑힘), 만들지 않은 페이지의 단계 넘김, brick 빼앗기, 빈 페이지가 예산을 쓰지 않음.
- 데모 터널과 갑판에서 SVOTI 켬·끔 화면을 비교하고, 3440×1440에서 pass 시간을 다시 잰다.

### 36.8 빠르게 움직이는 물체(2026-12-25, 개정 730·804)

한 프레임에 다시 만드는 페이지 수는 정해져 있다(`brick_updates_per_frame`). 전투기처럼 빠른 물체는 페이지를 모두 다시 만들기 전에 다음 자리로 간다. 지난 자리의 voxel이 남고, 어느 페이지가 남는지는 갱신 차례에 따라 프레임마다 달라진다. 물체를 따라가는 카메라에서는 자기 기체의 지난 voxel이 cone을 막았다 풀었다 해서 기체 뒤에 굵은 띠가 깜박인다. 조종석 안에서는 화면 대부분이 자기 기체라 더 심하다.

- **규칙.** 자기 페이지를 모두 다시 만드는 동안 가장 가는 voxel 두 개보다 멀리 움직이는 행은 voxel로 만들지 않는다(`VoxelRowMotion`). 그 물체는 간접광을 받지만 막거나 반사하지는 않는다. 어긋난 자리에서 막는 것보다 없는 편이 낫다.
  - 다시 만드는 프레임 수 = ⌈행이 걸친 페이지 수 ÷ 프레임당 페이지 수⌉이고, 4–128로 자른다. 페이지 수는 clipmap 모든 단계의 합이다.
  - 움직인 거리는 local 상자의 점이 두 자세 사이에서 움직인 거리의 축별 최댓값이다. 돌기만 하는 물체도 센다.
  - 쉬지 않고 네 번 움직인 행만 뺀다. 한 번 옮긴 물체는 다시 만들면 되기 때문이다. 자세가 네 프레임 이어서 그대로면 쉰 것이다. 그보다 짧게 멈춘 것은 움직이는 중이다(게임이 그리는 것보다 드물게 자세를 바꾸는 물체).
  - 쉬다가 처음 움직인 거리는 세지 않는다. 멀리 옮긴 뒤 천천히 움직이는 물체는 빠른 물체가 아니다.
  - 처음 보는 행은 재지 않고, 행을 다른 인스턴스가 물려받으면(generation이 다르면) 처음부터 잰다.
- **돌아오기.** 뺀 행은 위 프레임 수의 두 배(16 이상) 동안 한계 안에 머물면 다시 voxel이 된다. 한계 근처에서 들어왔다 나갔다 하지 않게 한다.
- 뺀 행이 걸쳤던 페이지는 행이 없어진 것과 똑같이 다시 만든다. 층(정적·동적)은 가리지 않는다.
- **잰 값.** 데모, 960×540, 60 fps로 이어진 40장에서 앞뒤 프레임 평균과 밝기가 12(0–255)보다 크게 다른 픽셀의 비율이다.

| 장면 | SVOTI 끔 | 확산 + 반사, 고치기 전 | 고친 뒤 |
| --- | --- | --- | --- |
| 조종석(150초) | 1.22 % | 11.44 % | 1.21 % |

  터널(175초)은 끔 29.9 %, 켬 50.2 %로 고친 뒤에도 그대로다. 등 옆을 지나가며 원래 번쩍이는 장면이고, 켜면 벽이 밝아져 같은 비율의 변화가 큰 값으로 재진다. 밝기에 견준 변화(log 휘도, 등 자체는 뺌)는 0.309에서 0.237로 준다.
- **시간 필터(개정 804).** 시간 필터는 이번 픽셀의 history 자리를 카메라 이동(`clipToPrevClip`)만으로 찾았다. 카메라와 함께 나는 기체는 화면에서 거의 멈춰 있는데 카메라 이동만큼 떨어진 자리의 빛을 섞어, 터널에서 기체가 얼룩졌다. 이제 장면 velocity가 적힌 픽셀은 그 값으로 이전 자리와 이전 device Z를 구한다. 적히지 않은 픽셀(`x ≥ VelocityNotWrittenMarker`)은 전처럼 카메라 이동을 쓴다.
  - `voxelSceneVelocity`를 `grid.w` 비트 5(`VoxelSceneVelocityFlag`)와 함께 묶는다. velocity가 없는 프레임과 이 값을 읽지 않는 두 pass(확대, 반투명 조명 볼륨)는 그 pass가 이미 선언한 GBufferA를 그 자리에 둔다. 선언하지 않은 자원을 묶으면 그래프가 pass를 실패시킨다.
- **시험.** 단위: 멈춘 행·느린 행은 남음, 빠른 행은 네 프레임 뒤 빠짐, 한 번 옮긴 행과 옮긴 뒤 천천히 가는 행은 남음, 두 프레임마다 움직이는 행과 도는 행은 빠짐, 물려받은 행, 돌아오는 구간, Reset·Forget.

### 36.9 빛의 양과 광원 둘레(2026-12-26, 개정 805)

조명 확인용 방(`Docs/Design/LightingRoom.ko.md`)을 경로 추적 그림과 견주니 천장과 먼 벽 위쪽은 검고 빛나는 띠 옆은 하얗게 떴다. 직접광 주입을 0으로 꺼도 화면이 거의 그대로였다. 원인은 둘이다.

- **광원이 자기 등기구에 막혔다.** local 광원의 가시성 광선은 광원 자리까지 걸었다. 광원은 대개 등기구 메시에 붙어 있고, 그 메시가 광원이 든 voxel을 채운다. 그래서 광선의 마지막 표본이 언제나 막혔다. 이제 local 광원의 광선은 `t + 1.5 × 지금 단계의 voxel 크기`가 광원 거리를 넘으면 끝난다(`VoxelVisibilityLightClearVoxels`). 1.5는 trilinear 표본이 광원이 든 voxel에 닿지 않는 거리다: 표본이 닿는 폭 1 voxel에 광원이 voxel 중심에서 벗어나는 반 voxel을 더했다. directional은 바뀌지 않는다.
  - 대가: 광선은 1 voxel에서 시작하므로 광원이 2.5 voxel 안에 있으면 가림을 보지 않는다. 가장 넓은 단계(기본값에서 voxel 4 m)에서는 10 m라 옆방의 빛이 샐 수 있다. 그 단계의 voxel은 벽과 등기구를 가르지 못해 막아도 틀린다. `directional`을 켜면 겹치는 자리의 넓은 단계를 세밀한 단계에서 만들어 이 값을 쓰지 않는다.
  - 대가: 광원에서 1.5 voxel 안에 있는 얇은 가림은 빛을 막지 못한다. 벽 바로 앞의 광원이 벽 뒤의 voxel에 닿을 수 있지만, 벽 뒤쪽 면은 법선이 광원을 등져 N·L이 0이다.
- **1/π가 빠져 있었다.** voxel에 넣은 빛은 `albedo × E`, 화면 결과는 `π × 평균 radiance`였고 합성은 여기에 diffuse color를 그대로 곱했다. 발광은 π배, 직접광의 첫 반사는 π²배, 그 뒤 전파는 한 번마다 π배 더 밝았다. 반사율이 1/π보다 큰 방에서는 전파를 늘릴수록 빛이 불어난다. 이제 단위를 하나로 둔다.
  - radiance atlas는 휘도다: `albedo × E ÷ π × injectionMultiplier + emissive × emissiveMultiplier`.
  - cone 모으기의 결과(화면, 반투명 볼륨, 전파)는 irradiance ÷ π, 곧 cosine 가중 평균 radiance다. 받는 쪽은 diffuse color를 곱하기만 한다(sky 확산과 같은 약속이라 합성 셰이더와 머티리얼은 바뀌지 않는다).
  - 전파는 `R₀ + albedo × 평균 radiance × injectionMultiplier`다.
- **`emissive_multiplier` 기본은 1이다.** CE의 4는 단위가 다른 빛을 눈으로 맞춘 값이다. 단위가 맞으면 발광 재질은 화면에 보이는 휘도 그대로 둘레를 비춘다. 이 절은 36.4b절·36.4c절·36.4e절의 식을 바꾼다.
- **시험.** 단위: 광원이 든 voxel이 막혀 있어도 아래 바닥의 가시성은 1이고, 그 사이(1.5 voxel보다 먼 곳)의 지붕은 여전히 막는다. 주입값은 `albedo × E ÷ π`다. 사방이 같은 휘도 L로 빛나는 닫힌 상자에서 확산 결과는 L이다(π배가 아니다). 화면: 조명 확인용 방의 네 시점을 기준 그림과 견준다.

### 36.10 면 광원의 단위와 칸 안의 표본(2026-12-27, 개정 806)

36.9절을 고친 뒤에도 조명 확인용 방에서 발광 재질을 끄면 GI를 끈 화면과 같았다. 직접광의 반사가 0이라는 뜻이다. 주입 셰이더에 항마다 색을 두어 보니 광원 목록, 감쇠, 가시성은 모두 맞고 광원 색만 약 8,000배 작았다.

- **rect의 색은 휘도다.** 장면 연결은 UE처럼 rect의 색을 `0.5 × 너비 × 높이`로 나눠 싣는다(LTC 적분이 입체각을 곱한다). 주입은 점 근사라 그 색을 광도로 읽었다. 이제 `VoxelInjectLightFrom`이 면적 A(= 4 × `sourceRadius` × `sourceLength`)를 곱해 광도로 바꾼다.
  - 감쇠는 `window² ÷ (d² + A ÷ π) × max(0, 축·L)`이다. 멀리서는 휘도 × 입체각이고, 면에 붙으면 반구 전체를 덮은 면의 조도 `π × 휘도`에서 멈춘다. 직접 조명의 LTC 결과와 같은 양이다. 다른 광원의 분모 덧셈은 지금처럼 1이다(`VoxelInjectLight::distanceBias`).
- **칸마다 4 × 4 표본.** 재질 slice의 타일은 voxel마다 한 픽셀이었다. voxel보다 가는 발광 띠는 표본 자리에 걸리면 voxel 전체가 그 휘도로 빛나고, 빗나가면 사라졌다. 이제 voxel마다 축별로 4 × 4 픽셀이고(`VoxelSliceSampleSide`), 모으기가 그 합을 덮음으로 나눈다. 평균 휘도가 띠의 면적 비율을 따른다. 덮음이 voxel 한 면(16 픽셀)보다 작으면 emissive는 16으로 나눈다: opacity가 1이라, 허공에 뜬 가는 띠가 voxel 하나만 한 발광면이 되지 않게 한다. albedo와 slice 두께 방향은 그대로다.
  - 근거: Lumberyard의 SVOGI(CE 계열, 36.1절과 같은 까닭으로 읽기만 한다)도 voxel마다 4³ 표본을 모은다.
  - 비용: 갱신 페이지마다 slice 픽셀이 16배다. 삼각형 수와 그리기 수는 그대로다. 프레임당 갱신 수 상한은 텍스처 한 변 ÷ (64 × 3)이다(16384면 85).
  - 메모리: 대상 셋이 갱신마다 4.5 MB다(기본 8개에 36 MB, 85개면 약 380 MB). 프레임 안에서만 사는 텍스처이고, 높이를 2의 거듭제곱 개로 올려 갱신 수가 달라져도 다시 쓴다.
- **시험.** 단위: rect의 색과 분모, 위에서 비춘 면의 조도와 등을 돌린 면의 0, 다른 광원은 그대로. 자체 시험: 장면 VR의 동적 run이 rect를 쓰고 주입 결과를 CPU 참조와 견준다. 화면: 방에서 발광을 꺼도 직접광의 반사가 보이고, 네 시점을 기준 그림과 견준다.
