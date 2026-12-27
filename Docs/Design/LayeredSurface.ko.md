# 다층 표면(UE Substrate 전체 대응) 후속 계획

상태: LS0·LS1 끝, LS2는 타일 분류(LS2d)만 남기고 구현(개정 26, 2026-12-27 — 단계는 8.1절), LS3([10장](LayeredSurface/10-Forward.ko.md)), LS4([11장](LayeredSurface/11-Scatter.ko.md)), LS5([12장](LayeredSurface/12-Features.ko.md)), LS6([13장](LayeredSurface/13-Visualization.ko.md)), LS7([14장](LayeredSurface/14-Radia.ko.md))은 구현이다. 레이 트레이싱과 패스 트레이싱의 closure는 Radia RD11에서 만든다. 담당은 렌더 세션(셰이더·렌더러)과 머티리얼 세션(그래프·번역기)이다.

## 1. 목적과 지금 범위

UE 5.8 Substrate의 기능 전부를 Rocks가 지원한다. 2026-11-27 사용자 지시는 "후속으로 계획은 잡아둬. 나중에라도 지원해야함"이다. 그래서 이 문서는 지금 범위를 넘어서는 부분을 **확정된 후속 범위**로 적는다. 연구 결과에 따라 넣을지 말지를 정하는 선택 항목으로 두지 않는다.

지금 범위는 머티리얼 시스템 결정 MD1의 권장안 (나)다(2026-11-18).

| 항목 | 지금(MD1 (나)) | 이 문서가 더하는 것(MD1 (다)) |
|---|---|---|
| 머티리얼 그래프 | Substrate식 BSDF 그래프(`SurfaceSlab`, shading preset 노드) | 같음. 모든 BSDF 노드와 연산을 연다 |
| 렌더러에 넘기는 값 | closure 하나로 접어 `SurfaceAttributes`(고전 GBuffer 칸 + shading model 번호). UE Blendable GBuffer와 같은 방식 | 화소마다 closure 여럿, 연산 트리 그대로 평가 |
| GBuffer 저장 | 고전 배치(Renderer 14.1절) | Adaptive 저장(top layer + material 배열)을 고를 수 있음 |
| 셰이더 BRDF | Substrate 단일 slab 평가(EngineShaders SLD3) | closure 여럿 평가, 층 사이 투과·감쇠 |

이에 따라 다음 문구를 "연구 gate"에서 "필수 후속"으로 읽는다.
- 머티리얼 시스템 SF4: 여러 closure 저장, glint, rough refraction.
- 계획 14.4절: Substrate 유사 임의 closure/layer 체계.

## 2. UE 5.8 조사 요약

근거 경로는 UE 5.8.4 로컬 클론 기준이다. 약자는 `SH` = `Engine/Shaders`, `RR` = `Engine/Source/Runtime/Renderer`, `RC` = `Engine/Source/Runtime/RenderCore`, `EN` = `Engine/Source/Runtime/Engine`이다.

**기본값.**
- 엔진 CVar `r.Substrate`는 기본 0이고 ReadOnly다(`RC/Private/RenderUtils.cpp:2069`).
- 새 프로젝트는 Substrate를 켜고 Blendable GBuffer(`r.Substrate.ProjectGBufferFormat=0`)를 쓴다. 고급 템플릿은 Adaptive다(머티리얼 시스템 10.2절).

**머티리얼 그래프.**
- BSDF 노드는 Slab, Hair, Eye, Single Layer Water, Unlit, Volumetric Fog Cloud, Light Function, PostProcess, UI, Toon(Experimental)이다.
- 연산은 Horizontal Blend, Vertical Layer, Add, Coverage Weight, Select다.
- 한도는 closure 8, 연산 15, 트리 깊이 48이다.
- 예산을 넘으면 연산을 깊이 순으로 parameter blending하고 slab을 단순화한다.
- 고전 shading model → Substrate 변환 노드가 있다.
- 출처는 머티리얼 시스템 10.2절에 있다.

**저장.**
- `r.Substrate.BytesPerPixel`(기본 80), `r.Substrate.ClosuresPerPixel`(기본 1, 플랫폼마다 설정, 상한 `SUBSTRATE_MAX_CLOSURE_COUNT`)을 쓴다. 그 밖에 `r.Substrate.ProjectClosuresPerPixel`, `r.Substrate.MaterialQualityLevelsClosuresPerPixel`, `r.Substrate.ProjectClosuresPerPixelOverride`가 있다(`RC/Private/RenderUtils.cpp:2093–2117`).
- Adaptive 저장은 top layer(노멀 22·거칠기 8·종류 2비트)와 material 배열이다(`RC/Private/GBufferInfo.cpp:265–328`, `SH/Private/Substrate/Substrate.ush`).

**타일 분류.**
- 타일 종류는 Simple, Single, Complex, ComplexSpecial, OpaqueRoughRefraction, OpaqueRoughRefractionSSSWithout, DecalSimple, DecalSingle, DecalComplex다(`EN/Public/Rendering/SubstrateMaterialShared.h:68–80`).
- 분류 셰이더는 `SH/Private/Substrate/SubstrateMaterialClassification.usf`·`SubstrateTile.usf`이고, 렌더러 쪽은 `RR/Private/Substrate/Substrate.cpp`다. 비동기 분류(`r.Substrate.AsyncClassification`), 타일 좌표 8비트, stencil 단계 같은 CVar가 있다(같은 파일 25–96행).

**조명.**
- 셰이더는 `SubstrateDeferredLighting.ush`, `SubstrateForwardLighting.ush`, `SubstrateMobileForwardLighting.ush`, `SubstrateLightingCommon.ush`, `SubstrateEvaluation.ush`다.
- 확률적 조명 CVar는 `r.Substrate.StochasticLighting`이고, 단순 타일 조명 pass는 `r.Substrate.SimpleTiledLightingPasses`다(`RC/Private/RenderUtils.cpp:2196–2202`).

**부가 기능.**
- DBuffer 데칼(`SubstrateDBuffer.usf`, `r.Substrate.DBufferPass`)
- 불투명 rough refraction(`SubstrateRoughRefraction.usf`, `RR/Private/Substrate/SubstrateRoughRefraction.cpp`, `r.Substrate.OpaqueMaterialRoughRefraction`)
- 표면 산란(`SubstrateSubsurface.ush`)
- glint(`SH/Private/Substrate/Glint/`, `r.Substrate.Glints*`). `GlintThirdParty.ush`는 제3자 코드다(`real-time_geometric_glint.tps`).
- specular profile(`EN/Classes/Engine/SpecularProfile.h`, `r.Substrate.SpecularProfile`)
- rough diffuse(`r.Substrate.RoughDiffuse`)
- 층 지원 스위치(`r.Substrate.EnableLayerSupport`)
- 셰이딩 품질(`r.Substrate.ShadingQuality`)
- 통계 연산(`SubstrateStatisticalOperators.ush`)
- Toon BSDF(`SubstrateToonBSDF.ush`)
- 시각화(`SubstrateVisualize.usf`, `RR/Private/Substrate/SubstrateVisualize.cpp`)

**다른 기능과의 연결.**
- Lumen: `RR/Private/Lumen/Lumen.cpp`, `LumenHardwareRayTracingCommon.cpp`, `LumenRadianceCache.cpp`, `LumenReSTIRGather.cpp`
- 레이 트레이싱: `SH/Private/RayTracing/RayTracingCommon.ush`, `RayTracingLightingCommon.ush`
- 패스 트레이싱
- 위 셋 모두 Substrate 데이터를 읽는다.

## 3. 목표 범위(전부 필수)

| ID | 영역 | 내용 | UE 대응 |
|---|---|---|---|
| LS-G1 | 그래프 | 모든 BSDF 노드. Slab 전체 입력(SSS MFP, SecondRoughness, Fuzz, Glint, Specular Profile, Haziness 포함), Hair, Eye, Single Layer Water, Unlit, Volumetric Fog Cloud, Light Function, PostProcess, UI | `MaterialExpressionSubstrate.h` BSDF 노드 |
| LS-G2 | 그래프 | 연산 다섯(Horizontal Blend, Vertical Layer, Add, Coverage Weight, Select)과 한도(closure 8, 연산 15, 깊이 48) | 같음 |
| LS-G3 | 번역기 | 예산을 넘었을 때 parameter blending 단순화. 화소당 closure 상한을 플랫폼·품질별로 적용 | `SubstrateTranslatorCommon.cpp` |
| LS-S1 | 저장 | Adaptive GBuffer: top layer와 가변 material 배열. Blendable은 지금 경로가 맡음 | `GBufferInfo.cpp`, `Substrate.ush` |
| LS-S2 | 저장 | 화소당 byte·closure 설정을 프로젝트·플랫폼·품질 등급별로. Rocks CVar와 기기 프로필로 연결 | `r.Substrate.BytesPerPixel`·`ClosuresPerPixel` 계열 |
| LS-R1 | 렌더러 | 타일 분류(Simple, Single, Complex, ComplexSpecial)와 타일별 조명 dispatch. 비동기 분류는 RG4 async compute 위에서 | `SubstrateMaterialClassification.usf`, `SubstrateTile.usf` |
| LS-R2 | 렌더러 | closure별 deferred 조명, Forward+ 조명, 모바일 forward 조명 | `SubstrateDeferredLighting.ush` 등 |
| LS-R3 | 렌더러 | 확률적 조명(closure 표본)과 단순 타일 조명 pass | `r.Substrate.StochasticLighting` |
| LS-R4 | 렌더러 | DBuffer 데칼 타일과 데칼 pass | `SubstrateDBuffer.usf` |
| LS-R5 | 렌더러 | 불투명 rough refraction과 표면 산란 연결 | `SubstrateRoughRefraction.*`, `SubstrateSubsurface.ush` |
| LS-F1 | 기능 | glint. 제3자 코드를 쓰지 않는 Rocks 구현(LSD39) | `Glint/`, `r.Substrate.Glints*` |
| LS-F2 | 기능 | specular profile 에셋과 표본 | `SpecularProfile.h` |
| LS-F3 | 기능 | rough diffuse, haziness, fuzz, 셰이딩 품질 단계 | 해당 CVar |
| LS-F4 | 기능 | Toon BSDF(UE에서 Experimental) | `SubstrateToonBSDF.ush`. 설계와 단계는 [ToonShading](ToonShading.ko.md) |
| LS-V1 | 도구 | 시각화(closure 수, 타일 종류, byte 사용량, 층 분리 debug peel) | `SubstrateVisualize.*` |
| LS-X1 | 연결 | Radia(Lumen 대응)와 레이 트레이싱, 패스 트레이싱이 closure 데이터를 읽기 | Lumen·RT 파일 |
| LS-X2 | 연결 | 반투명의 closure 여럿(forward 평가), TranslucentColoredTransmittance(dual source blending) | `EngineTypes.h:254` |

빼는 것은 UE가 deprecated나 제거 예정으로 표시한 경로뿐이다(Rocks 원칙 — UE 레거시 제외). 조사 시점에 Substrate 안에서 그런 표시가 있는 기능은 없다. 구현을 시작할 때 다시 확인한다.

## 4. 단계(제안)

| 단계 | 범위 | 선행 |
|---|---|---|
| LS0 | 설계 확정: 저장 형식(Adaptive byte 배치), 타일 종류, closure 상한 기본값, Rocks 이름(UE 이름은 대응표에만). **Adaptive 화소당 byte 배치 = UE 5.8 그대로**(렌더 결정 2026-12-04 — 머리 1 uint, slab 2 uint + 기능별 uint, 공유 기저 stride 4, simple·single·complex·complexSpecial 분류, byte 예산 20–256 4 정렬, 플랫폼 closure 상한 8·프로젝트·품질별). 번역기 결과 계약은 MaterialSystem 6.11절 LS-G3(`MaterialSurfaceLayout` — traits.surface) | 6절 선행, 머티리얼 SF3 |
| LS1 | 그래프·번역기: LS-G1–G3. 출력은 아직 closure 하나로 접는 경로. LS-G1(BSDF 노드·입력)은 MS2d·MS8에서 그래프·번역에 있고(subsurface profile 입력은 MaterialSystem 개정 94에서 번역된다, specular profile은 LS-F2를 기다린다), LS-G2 한도는 LS1a(MaterialSystem 6.11절 개정 82 — 연산 수 15·깊이 48 V9)에서 끝났다. LS-G3은 Blendable에서 끝났다(closure 상한 1·byte 20 — UE도 완전 단순화, MaterialSystem 6.11절 개정 83). **LS1 끝** | MS SF3 |
| LS2 | Adaptive 저장 + 타일 분류 + closure별 deferred 조명(LS-S1·S2·R1·R2 deferred). 번역기의 Adaptive 예산 단순화(깊이 순 점진 parameter blending·BSDF 기능 끄기·실패 판정 — UE STC:624–1430)는 끝났다(MaterialSystem 6.11절 개정 84 — 예산 입력 `MaterialTranslationTarget.surfaceStorage`·`surfaceBytesPerPixel`·`surfaceClosuresPerPixel`, 결과 traits.surface). 여기서 남는 것은 렌더 저장·조명과, 부르는 쪽이 플랫폼·품질별 closure 수를 골라 넣는 것, 번역기의 closure 여럿 내보내기다 | Renderer RS2(Deferred)·RS9 |
| LS3 | Forward+·모바일 forward, 반투명 closure 여럿(LS-R2 나머지·X2) — [10장](LayeredSurface/10-Forward.ko.md) | Renderer RS1·RS5 |
| LS4 | 표면 산란, rough refraction(LS-R5) — [11장](LayeredSurface/11-Scatter.ko.md). DBuffer(LS-R4)는 LS2g3에서 끝났고 확률적 조명(LS-R3)은 최적화 단계로 미뤘다 | Renderer 데칼·SSS 단계 |
| LS5 | glint, specular profile, rough diffuse·haziness·fuzz, Toon(LS-F1–F4) — [12장](LayeredSurface/12-Features.ko.md) | LS2 |
| LS6 | 시각화(LS-V1) — [13장](LayeredSurface/13-Visualization.ko.md) | LS2 |
| LS7 | Radia 연결(LS-X1) — [14장](LayeredSurface/14-Radia.ko.md). RT·패스 트레이싱은 Radia RD11이 맡는다 | 그 기능들의 단계(큰 기능 후속) |

순서는 계획 고정 순서를 따른다. 화면 마일스톤 뒤 렌더러 RS 단계와 머티리얼 SF1–SF3가 먼저다. 이 문서는 그 뒤에 이어지는 후속 단계를 확보해 두는 것이다.

## 5. 결정(미확정, 착수 때 정함 — 권장안)

| ID | 질문 | 권장안 |
|---|---|---|
| LSD1 | 지금 경로(Blendable 대응)를 유지할지 | 유지한다. UE처럼 프로젝트 설정으로 Blendable과 Adaptive를 고른다. 모바일과 낮은 등급은 Blendable이다(UE 모바일도 Blendable) |
| LSD2 | 화소당 closure 기본값 | UE와 같이 1. 플랫폼·품질 등급별로 덮어쓸 수 있게 한다 |
| LSD3 | Adaptive 저장 기능 등급 | UE가 요구하는 등급을 따른다. 머티리얼 SF4의 "SM6 형식만" 문구는 착수 때 UE 5.8 플랫폼 요구로 다시 확인한다 |
| LSD4 | glint 제3자 코드 | 원문을 복사하지 않는다. 논문을 근거로 Rocks 구현을 만든다. 근거 논문은 Deliot·Belcour, *Real-Time Rendering of Glinty Appearances using Distributed Binomial Laws on Anisotropic Grids*(HPG 2023)이고, 층 연산은 Belcour, *Efficient Rendering of Layered Materials using an Atomic Decomposition with Statistical Operators*(SIGGRAPH 2018)이다(EngineShaders 4.24절 A29). 라이선스는 착수 전에 확인한다 |
| LSD5 | Toon(Experimental) | 들인다. UE에서 Experimental이지 deprecated가 아니다. 표시만 실험 기능으로 둔다 |

## 6. 선행

- 머티리얼: SF1–SF3(그래프·번역기·표면 연산 parameter blending), MS 번역기 IR.
- 렌더러: RS0(공유 slot·View 상수), RS1(Forward+), RS2(Deferred·GBuffer), RS5(반투명), RS9(고급 shading model), 데칼·SSS 단계.
- 셰이더 시스템·엔진 셰이더: SL3(BRDF LUT·에너지 보존), A04 단일 slab 평가(완료), A29 Substrate 영역(EngineShaders 4.24절).
- RenderGraph: RG4 async compute(비동기 분류).
- 큰 기능 후속: Radia·RT·패스 트레이싱(LS7만).

## 7. 다른 문서 개정 요청

- **머티리얼 시스템(머티리얼 세션 담당):** 결정 MD1 행과 SF4 행에 이 문서를 잇는다. SF4의 "계획 14.4절 연구 gate"를 "필수 후속 — LayeredSurface.ko.md"로 바꾼다.
- **계획 14.4절:** "별도 연구 gate에서 검증한다"를 "필수 후속으로 지원한다(LayeredSurface.ko.md). 비용 측정은 LS0에서 한다"로 바꿨다(이번 개정).
- **EngineShaders 4.24절 A29 행:** 이 문서를 잇는다(이번 개정).
- **Renderer:** GBuffer 절(14.1절)에 Adaptive 저장 후속을 잇는다. RS 단계가 진행될 때 렌더 세션이 함께 고친다.

## 8. LS2 세부(개정 5–13)

근거는 UE 5.8 `SH/Private/Substrate/Substrate.ush`(머리·상태 비트 325–620행, 색·법선 묶기 4100–4380행, 풀기 4455–5145행), `SubstrateExport.ush`(묶기 100–1010행), `SH/Shared/SubstrateDefinitions.h`, `Substrate.cpp`, `RenderCore/Private/RenderUtils.cpp:2085–2390`이다.

### 8.1 LS2 하위 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| LS2a(구현, 빌드·시험 전) | 바이트 배치: 공용 상수(`LayeredSurfaceLayout.h`), 묶기·풀기 셰이더(`Layered/LayeredSurfaceData.rsh`), 최상층 데이터, 산란 데이터 2 uint | Sandbox `--self-test`의 엔진 셰이더 probe `LayeredSurface.*`: 11,264 사례가 모든 화소 종류와 전용 배치를 거치고, 종류·단어 수·머리·상태가 CPU 계산과 같고, 값마다 왕복 오차가 bit 수로 정한 한도 안. 칸이 겹치지 않음은 공용 헤더의 static_assert |
| LS2b(구현, 빌드·시험 전) | 연산 트리(8.5절): closure마다 coverage·위층 투과·시선 무게를 셰이더에서 계산(UE `SubstrateTree.ush`) | GPU 시험: 연산 다섯의 손 계산 값 |
| LS2c0(끝남) | 픽셀 단계 storage image 쓰기. 반투명 조명 볼륨의 표지 pass가 이미 넣었다([렌더러](Renderer/52-TranslucencyLightingVolumeDesign.ko.md) 52.11절 TLV5b1 — 형식 기능 `pixelStorage`, 그래프 접근 `UavGraphics`, 배열 텍스처의 장마다 상태 추적). 더할 것이 없다 | Sandbox self-test `pixel storage` |
| LS2c1(구현, 빌드·시험 전) | 쿠킹과 셰이더(8.4·8.6절): 렌더 경로 `DeferredLayered`, 형식 기능 `adaptiveSurface`, 표면 → 화소 데이터 변환, base pass 셰이더 타입 | 형식·쿠킹 설정·타입 거르기 단위 시험, 변환 GPU 시험(셰이딩 모델마다 — Sandbox `LayeredSurface.Conversion`) |
| LS2c2(구현, 빌드·시험 전) | 렌더러(8.6절): 화소 데이터 배열 텍스처, 렌더 타깃과 저장 이미지 묶기, 저장 방식 고르기 | 단위 시험 `LayeredSurface_*`. 화면은 LS2e의 비교 시험이 함께 본다 |
| LS2e(구현, 빌드·시험 전) | 해독 pass(8.7절): 한 겹 화소의 단어를 GBuffer A–D로 푼다. 조명·AO·SSR·산란·물·decal·장면 텍스처는 그대로 쓴다 | GPU 시험: 모델마다 표면 → 단어 → GBuffer 값이 직접 묶은 값과 같음(`LayeredSurface.Conversion`). 화면 시험: 셰이딩 모델마다 두 저장 방식의 화면 비교(LS2g4) |
| LS2f(구현, 빌드·시험 전) | 여러 겹 화소의 조명: closure마다 단어에서 평가하는 직접광·간접광 pass(8.7절) | GPU 시험 `LayeredSurface.Closure`: GBuffer 근사와 표지, fuzz 알베도(수치 적분), 부피 반사율(Monte Carlo). 화면 비교와 층 재질 화면은 여러 겹 화소를 내는 LS2g4가 본다 |
| LS2g1(구현, 빌드·시험 전) | 번역기의 closure 여럿 내보내기(8.9절)와 그것을 묶는 base pass, 렌더러의 저장 크기·조명 pass 켜기 | 번역 시험(closure 수·연산·기저·예산으로 접힌 트리), 생성 원문의 dxc·fxc 컴파일, GPU 시험 `LayeredSurface.Export` |
| LS2g2(구현, 빌드·시험 전) | 프로필 설정(`layeredBytesPerPixel`·`layeredClosuresPerPixel`)과 번역 대상 값(8.4절) | 프로필 설정 시험, 쿠킹 대상과 키 시험 |
| LS2g3(구현, 빌드·시험 전) | base pass의 DBuffer decal(8.10절). 다층 저장 view는 decal을 모두 DBuffer로 받는다 | GPU 시험 `LayeredSurface.Decal`: 덮지 않은 decal은 값이 그대로, 전부 덮은 decal은 decal 값, 부분 덮기는 GBuffer 재질의 식. 타입 거르기 단위 시험. 화면 비교는 LS2g4 |
| LS2g4(구현, 빌드·시험 전) | 시험 프로젝트 `Programs/Sandbox/TestContentLayered`와 화면 시험(8.11절). LS2e·LS2f의 화면 비교도 여기서 한다 | Sandbox self-test 장면 LS |
| LS2d(마지막) | 타일 분류(8×8)와 간접 인자(UE `SubstrateMaterialClassification.usf`). 화면은 같고 비용만 준다. 렌더러 최적화 단계에서 한다(개정 14) | CPU 대조 |

glint(2 bit 경로와 4 uint)는 LS-F1, specular profile(1 uint)은 LS-F2, Toon은 LS-F4에서 채운다. 상태 비트와 순서는 지금 자리를 잡아 둔다.

### 8.2 화소 데이터

**머리(첫 uint).**

| bit | 뜻 |
|---|---|
| 0–2 | 종류: 없음 0, 단순 1, 단일 2, 복합 3, SingleLayerWater 4, Hair 5, Eye 6, Toon 7 |
| 3–4 | 정적 조명 상태: 없음 0, 라이트맵 1, 볼륨 라이트맵 2, 볼륨과 한 점 그림자 3(Renderer 30.7.6절) |
| 5 | 접촉 그림자를 드리운다 |
| 6 | 동적 간접 그림자를 드리운다 |
| 7 | 표면 산란이 있다 |
| 8–15 | GBuffer C 알파와 같은 부호의 값: 구운 조명이 있는 view면 간접 조도 × 머티리얼 AO, 아니면 머티리얼 AO |
| 16–31 | 종류마다 다르다(아래) |

**복합의 머리 나머지.** closure 수 4 bit(16), 공유 기저 수 3 bit(20), 기저 종류 4 bit(23, 1 = 접선 있음), 복합 경로 2 bit(27 — slab 0, 특수 slab 1, Toon 2).

**closure 상태.** 이방성 0, 최상층 1, 산란 종류 2–4, 회색 무게 5, 흐린 광택 6, F90 7, MFP 8, fuzz 9, 얇음 10, BSDF 종류 11–13, 기저 번호 14–15, 위층 투과 16, glint 17, specular profile 18, 회색 무게 값(10 bit float) 22–31.

**종류별 배치.** `|`는 uint 경계다.

| 종류 | uint | 내용 |
|---|---|---|
| 단순 | 2 | 머리16 · 거칠기8 · F0 상위8 `|` 확산20 · F0 하위12 |
| 단일(일반) | 3 이상 | 머리16 · 전용 배치 0(3 bit) · 상태 11 bit `|` slab 두 단어 `|` 기능 단어 |
| 단일(전용 배치 1–5) | 3 | 머리16 · 전용 배치 번호 3 bit · 5 bit · F0 상위8 `|` 확산20 · F0 하위12 `|` 전용 단어. 거칠기는 최상층 데이터에서 읽는다 |
| 복합 | 2 이상 | 머리 `|` 기저마다 1 uint `|` closure마다 상태(색 무게면 RG11B10 1 uint 더) · slab 두 단어 · 기능 단어 |
| Eye | 3 | 머리16 · 홍채 mask8 · 홍채 거리8 `|` 확산24 · 거칠기8 `|` 홍채 법선16 · 홍채 평면 법선16 |
| Hair | 3 | 머리16 `|` 색24 · 거칠기8 `|` 산란8 · specular8 · backlit8 · 복합 투과8 |
| Toon | 3 | 머리16 · 거칠기8 · specular8 `|` 색24 · metallic8 `|` 패턴 UV 12+12 · profile 번호8([ToonShading](ToonShading.ko.md) 6.4절) |
| SingleLayerWater | 2 | 머리16 · 분리 주광 1 bit · 거칠기7 · 색 상위8 `|` 색 하위12 · 불투명도7 · metallic7 · specular6 |

- slab 두 단어: 확산20 · F0 하위12 `|` F0 상위8 · 거칠기8 · 이방성8 · 위상 이방성8.
- 색 20 bit는 7:7:6이고 감마 2로 부호화한 뒤 화면 노이즈를 더한다.
- 기능 단어 순서: F90(YCoCg의 Co·Cg 8+8 · 흐린 광택 하위16) 또는 흐린 광택32 → 산란(profile: 번호8 · 반경8 · 두께 10 bit float, 그 밖: MFP RG11B10) → fuzz(색20 · 양6 · 거칠기6) → 위층 투과(색24 · coverage8) → glint 4 → specular profile 1.
- 흐린 광택 단어: 거칠기8 · 무게7 · 단순 clear coat 1 · clear coat 아래 법선 8+8.
- 공유 기저: 법선만이면 octahedral 16+16, 접선이 있으면 법선 11+11 · 접선 각 8 · 부호 2.
- 전용 단어: clear coat = 흐린 광택 단어(거칠기 자리에 아래층 거칠기), cloth = fuzz 색24 · 양8, wrap·양면 wrap = MFP 10 bit float 셋 · 불투명도 상위2(하위5는 머리), profile = 번호8 · 반경8 · 흐린 광택16. cloth와 wrap은 흐린 광택과 F90을, clear coat와 profile은 F90을 담지 않는다(UE와 같다). clear coat 배치로 가는 화소는 묶기 전에 산란, fuzz, F90, 얇은 면을 뺀다. base pass의 구운 조명이 저장한 것과 같은 표면을 보게 하려는 것이다.

**최상층 데이터(1 uint).** 종류 2 bit(없음 0, 있음 1, 물 2) · 거칠기8(2) · 법선 octahedral 11+11(10). 법선 품질을 높이면 2 uint(법선 16+16)이다.

**산란 데이터(2 uint).** 종류 3 bit와 종류별 값(profile: 반경8@16 · 번호8@24, wrap: 불투명도8@8, 확산: MFP 10·10·9 bit float) `|` 기본색(감마 2, 8:8:8).

### 8.3 단어 수

번역기(`SurfaceBudget.cpp`)는 화소가 쓸 수 있는 가장 많은 수를 센다(위층 아래 closure는 늘 색 무게와 위층 투과가 있고 기저는 closure마다 하나라고 본다). 셰이더가 실제로 쓰는 수는 그 이하다. 셰이더의 수: 단순 2, Eye·Hair 3, 물 2, 단일 3 + 기능, 복합 1 + 기저 수 + closure마다 (3 + 색 무게 1 + 기능). 기능은 F90이나 흐린 광택 1, 산란 1, fuzz 1, 위층 투과 1, glint 4, specular profile 1이다.

### 8.4 저장 설정

저장 방식은 base pass 셰이더를 바꾸므로 쿠킹이 정한다(LSD13). 프로젝트 쿠킹 설정 `CookSettings.json5`의 `renderPaths`에 이름 하나를 더한다.

| `renderPaths` 이름 | 뜻 | UE |
|---|---|---|
| `Deferred` | Blendable GBuffer | `r.Substrate.ProjectGBufferFormat` 0 |
| `DeferredLayered` | Adaptive 화소 데이터 | `r.Substrate.ProjectGBufferFormat` 1 |

- 둘 다 적으면 두 base pass를 모두 쿠킹한다. 이때 CVar `render.layered.storage`(기본 adaptive, 시작할 때 읽음)가 고른다. 하나만 적었으면 그것을 쓴다.
- Adaptive는 셰이더 형식 정의가 기능 `adaptiveSurface`를 켠 플랫폼에서만 쓴다(UE `bSupportsAdaptiveGBuffer`). 켜는 곳은 D3D12·D3D11·Vulkan이다. Metal 데스크톱은 PS 저장 이미지 묶기(SH5)와 함께 켠다. GLES와 모바일은 늘 Blendable이다(LSD3).
- 그 기능이 없는 형식을 쿠킹할 때 `DeferredLayered`는 `Deferred`로 바뀐다(UE도 Blendable로 간다). 쿠킹 로그에 적는다.
- 기능이 있는 형식인데 장치가 PS 저장 이미지를 못 쓰면(Vulkan `fragmentStoresAndAtomics` 없음) 함께 쿠킹한 Blendable을 쓰고, 없으면 Deferred view를 오류로 보고한다.

단어 예산은 번역기가 closure 여럿을 낼 때 쓴다(LS2g2). 플랫폼마다 다르게 둘 수 있도록 대상 프로필의 `shaderSettings`(`Config/TargetProfiles/<이름>.json5`)에 둔다. 범위 밖 값은 프로필 읽기가 거부한다.

| 프로필 설정 | 기본 | UE |
|---|---|---|
| `layeredBytesPerPixel` | 80(20–256, 4의 배수로 올림) | `r.Substrate.BytesPerPixel` |
| `layeredClosuresPerPixel` | 4(1–8) | `r.Substrate.ProjectClosuresPerPixel` |

UE는 플랫폼 상한(`MaxSubstrateClosuresPerPixel`)과 프로젝트 값의 작은 쪽을 쓴다. Rocks 프로필은 플랫폼마다 있으므로 값 하나로 충분하다. 품질 등급별 상한은 품질별 쿠킹이 생길 때 더한다.

머티리얼 쿠킹은 형식마다 저장 방식을 정한다. `renderPaths`에 `DeferredLayered`가 있고 형식에 `adaptiveSurface`가 있으면 Adaptive다. 처리기는 등록할 때 쿠킹 규칙(`CookProcessorTable::Settings`)에서 렌더 경로를 읽고 설정 키에 넣는다. 에디터 원천은 프로젝트가 `DeferredLayered`를 쓸 때만 그 경로를 더한다.

### 8.5 연산 트리

UE는 화소마다 트리 구조체를 채우고 돈다(`SubstrateTree.ush`). Rocks 번역기는 트리 모양을 알고 있으므로 마디마다 `LayeredOperators.rsh`의 함수를 부르는 코드를 낸다. 반복문과 구조체 배열이 없다.

마디(closure나 연산의 결과)의 값은 coverage, 시선 방향 투과 T, 법선 방향 투과, 아래에서 올라오는 lobe의 분산이다. T는 덮인 부분의 값이다.

| 연산 | coverage | 투과 | 분산 |
|---|---|---|---|
| slab | 머티리얼 coverage c | 부피 slab만: exp(−두께 1 m ÷ MFP ÷ 굴절된 NoV) × 정반사가 남긴 빛 × fuzz가 남긴 빛. 그 밖은 0 | Var(거칠기) · c |
| 무게 w | c · w | 그대로 | · w |
| 세로(위 t, 아래 b) | t + b(1 − t) | (t(1 − b)·T위 + b(1 − t)·T아래 + tb·T위·T아래) ÷ coverage | 위 + 아래 |
| 가로(비율 m) | (1 − m)a + mb | coverage 몫으로 가중 평균 | m으로 섞음 |
| 더하기 | min(1, a + b) | coverage 몫으로 가중 평균 | 평균 |

closure의 자리는 잎에서 뿌리로 올라가며 고친다.

- 최상층 무게는 접힌 closure의 coverage에서 시작한다. UE는 1에서 시작해, 반만 덮는 겉층의 법선과 거칠기가 다 덮는 겉층만큼 섞인다(LSD24).
- 무게·가로: 몫을 시선 무게·coverage·최상층 무게에 곱한다.
- 세로의 아래쪽: 시선 무게에 (1 − t) + t·T위, 최상층 무게에 1 − t를 곱한다. 위층 coverage와 법선 방향 투과는 세로 연산과 같은 식으로 쌓는다. 거칠기 추적이 켜져 있으면 위층의 분산이 위층을 통과한 빛의 몫만큼 더해진다.
- 세로의 위쪽·더하기: 바뀌지 않는다.

Var(r) = a ÷ (1 − a), a = r^1.1이다(Belcour 2018 식 6). 바닥이 아닌 slab은 MFP가 있으면 부피가 된다. MFP 4 cm까지는 불투명한 확산 표면으로 보고 그 위로 1/3 m 동안 부피로 넘어간다. 거친 굴절의 lobe와 두께는 LS4에서 더한다.

### 8.6 base pass 출력

**자원.** `LayeredSurface`는 R32Uint 2D 배열 텍스처다. 화면 크기는 SceneColor와 같다.

| 장 | 내용 | 쓰는 방법 |
|---|---|---|
| 0–2 | 단어 0–2 | 렌더 타깃 |
| 3–4 | 산란 데이터 두 단어 | PS 저장 이미지 |
| 5부터 | 단어 3부터 | PS 저장 이미지 |
| 마지막 | 정적 그림자 mask 넷(RGBA8). 구운 mask를 읽는 view에만 있다 | 렌더 타깃 |

`LayeredTopLayer`는 R32Uint 2D 텍스처다(최상층 데이터).

- base pass의 렌더 타깃은 SceneColor, 단어 0–2, 최상층 데이터 다섯이고, 구운 mask를 읽는 view면 mask 장까지 여섯이다. 단어 0과 최상층 데이터만 0으로 지운다. 종류 0이면 나머지를 읽지 않으므로 단어 1·2는 지우지 않는다. mask 장도 정적 조명 상태가 있는 화소에서만 읽으므로 지우지 않는다.
- 장 수는 5 + (그 렌더러가 만난 머티리얼의 가장 많은 단어 수 − 3)이고 최소 5다. mask 장이 있으면 하나 더한다. 줄이지 않는다(UE `r.Substrate.AllocationMode` 1).
- 저장 이미지에 쓰는 것은 단어가 넷 이상이거나 산란 데이터를 내는 머티리얼뿐이다. 지금 모델 가운데 Cloth(4단어)와 Eye(산란 데이터)다. 나머지는 저장 이미지 묶기가 없다.
- 같은 화소의 저장 이미지 쓰기는 그리기 순서를 지키지 않으므로 앞 화소만 써야 한다. 그래서 `DeferredLayered`는 depth prepass를 요구하고, 저장 이미지에 쓰는 PS는 `earlydepthstencil`이다. PDO 머티리얼은 PS가 깊이를 내서 앞당길 수 없으므로 깊이 사본과 직접 비교하고 다르면 쓰지 않는다(UE `ManualDepthTestEqual`).

**표면 → 화소 데이터.** 셰이딩 모델 머티리얼은 표면 값을 slab 하나로 바꾼다(`LayeredSurfaceFromAttributes.rsh`, UE `SubstrateLegacyConversion.ush`).

| 모델 | slab | 배치 |
|---|---|---|
| Unlit | 없음. 단어와 최상층 데이터가 모두 0 | 없음 |
| DefaultLit | 확산·F0·거칠기 | 단순 2 |
| Subsurface | wrap 산란. MFP = −1 m ÷ ln(subsurface 색), 위상 이방성 = 1 − opacity | 전용 wrap 3 |
| TwoSidedFoliage | 양면 wrap. 나머지는 위와 같음 | 전용 양면 wrap 3 |
| SubsurfaceProfile | profile 번호, 반경 = opacity | 전용 profile 3 |
| ClearCoat | 흐린 광택 = (clear coat 거칠기, clear coat 양), 아래 법선 | 전용 clear coat 3. clear coat가 0이고 아래 법선이 없으면 단순 |
| Cloth | F0 · (1 − cloth), fuzz = (색, cloth, 0.5 + 0.5 · 거칠기) | 단일 4. cloth가 0이면 단순 |
| Hair | 색·거칠기·산란(metallic)·specular·backlit | Hair 3 |
| Eye | 색·거칠기·홍채 mask·거리·홍채 법선·홍채 평면 법선 | Eye 3 + 산란 데이터 |

최상층 데이터의 법선은 픽셀 법선이다. 거칠기는 slab 거칠기이고, clear coat면 clear coat 거칠기와 양만큼 섞는다. 전용 clear coat 배치는 clear coat 거칠기를 이 값에서 되읽으므로, 양이 1보다 작으면 두 거칠기가 섞인 값이 된다(UE와 같다). SingleLayerWater는 자기 pass가 해독한 GBuffer에 쓴다(8.7절).

### 8.7 해독과 조명

UE는 GBuffer를 읽는 pass마다 Substrate 갈래를 두고(`SUBSTRATE_ENABLED`) 단어를 직접 읽는다. Rocks는 base pass 바로 뒤에서 한 번 풀어 GBuffer A–D를 만든다(LSD17). 뒤의 pass는 저장 방식을 모른다.

**해독 pass.** `LayeredGBufferResolvePixel`이 view 사각형을 전체 화면 삼각형으로 그린다. 입력은 `LayeredSurface`와 `LayeredTopLayer`, 출력은 GBuffer A·B·C다. GBuffer D를 쓰는 모델이 view에 있으면(view shading model mask) D도 쓴다. 정적 그림자 mask가 있으면 D와 E를 쓴다. 화소 종류마다 다음과 같이 푼다(`LayeredGBufferFromPixel.rsh`).

| 화소 | GBuffer |
|---|---|
| 없음 | Unlit. 나머지 값 0 |
| 단순, 특성 없는 단일 | DefaultLit |
| 산란 profile | SubsurfaceProfile: 번호, opacity = 반경 |
| wrap, 양면 wrap | Subsurface, TwoSidedFoliage: MFP를 subsurface 색으로, 위상 이방성을 opacity로 되돌린다 |
| 단순 clear coat 흐린 광택 | ClearCoat: 양 = 무게, 거칠기는 최상층 데이터 |
| fuzz | Cloth: 색·양. F0를 (1 − 양)으로 나눠 되돌린다 |
| Hair, Eye | 같은 모델. Eye의 산란 profile 번호는 산란 데이터에서 읽는다 |

- 확산색 D와 F0 F는 base color·metallic·specular로 바꾼다. F가 0.08 이하면 metallic 0, specular = F ÷ 0.08이다. 넘으면 specular를 0.5로 두고 가장 밝은 성분으로 0.04m² + (D + F − 0.08)m + (0.04 − F) = 0을 풀어 metallic m을 얻는다. 되풀어 얻은 확산색과 F0는 묶은 값과 같다.
- C 알파는 머리의 bit 8–15를 그대로 옮긴다. 접촉 그림자 표지는 머리 bit 5, 구운 조명의 세 표지(B 알파)는 bit 3–4에서 얻는다.
- 물 pass와 조도계 표지는 해독한 GBuffer에 쓴다. decal은 base pass가 이미 적용했다(8.10절). 저장 이미지는 base pass 뒤에 바뀌지 않는다.

**여러 겹 화소(LS2f).** closure가 둘 이상이거나 한 겹이어도 위 표에 없는 특성(F90, 이방성, fuzz와 산란을 함께 가짐)이 있으면 GBuffer로 옮길 수 없다. 해독 pass는 그런 화소의 GBuffer B shading model 칸 위 bit(`GBufferLayeredPixelBit`, 0x10)를 켜고, closure를 시선 무게로 합친 DefaultLit 근사를 쓴다. AO·SSR·장면 텍스처는 그 근사를 읽는다. 조명 pass는 표지 화소를 건너뛰고, 따로 도는 pass가 단어에서 closure마다 평가해 더한다.

한 겹이어도 표지를 켜는 특성은 F90, 이방성, clear coat가 아닌 흐린 광택, 얇은 부피, fuzz와 산란·clear coat의 겹침, Cloth 식(0.5 + 0.5 × 거칠기)과 다른 fuzz 거칠기다. 산란 profile closure가 있으면 근사는 SubsurfaceProfile이고, base color에 산란 profile closure 전부의 "무게 × 확산색"을 더한 값을 둔다(profile 번호와 반경은 마지막 것이다). 화면 공간 산란의 재합성이 이 색을 곱하므로 조명 pass는 그 closure의 확산광을 이 색으로 나눠 내고 알파에 휘도를 쓴다. 그래서 가로로 섞은 산란 slab 둘도 합이 맞다.

**조명 pass.** `Layered/LayeredClosureLighting.rsf`의 PS 둘이 GBuffer 조명 바로 뒤에서 같은 자원·퍼뮤테이션으로 돈다. `LayeredClosureLightingPixel`은 직접광, `LayeredClosureReflectionPixel`은 sky light·반사 capture·SSR·voxel 확산이다. closure를 순서대로 읽어 GBuffer 조명과 같은 광원 반복(그림자·접촉 그림자·구름·이종 볼륨 포함)에 넣고 closure 무게로 더한다. D3D11 SRV 16장에 맞추려고 GBuffer D 자리에 단어 배열을 둔다. 정적 그림자 mask도 이 배열의 마지막 장에서 읽는다. 구운 확산은 base pass가 closure마다 더하므로(`Layered/LayeredStaticLighting.rsh`), 구운 표지가 있는 화소에서는 하늘 확산을 더하지 않는다(Renderer 30.7.6절).

| 항 | 직접광 | 간접광 |
|---|---|---|
| clear coat, wrap, 양면 wrap, 산란 profile | GBuffer 모델의 식 | 같음 |
| 확산 | Lambert | SH 확산 |
| 정반사 | GGX. F90 = slab F90 × saturate(50 × 가장 큰 F0 성분) | off-specular 방향, PreintegratedGF |
| 이방성 | 축마다 α(1 ± a), 이방성 Smith. rect는 등방 | 반사 방향의 법선을 늘어나는 쪽으로 꺾음 |
| 흐린 광택 | 둘째 GGX를 무게로 섞음 | 둘째 반사. 무게 0.1까지 서서히 켜며 SSR을 그만큼 줄임 |
| 얇은 부피 | 두께 1 m 등방 slab의 반사율 맞춤식 × Henyey-Greenstein. MFP 4 cm부터 확산에서 넘어감 | 환경 반사율 맞춤식. 확산보다 밝으면 확산 밝기로 자름 |
| fuzz | Charlie × Neubelt × 색 × 양. 아래는 1 − 양 × 알베도 | 색 × 알베도 × 양을 SH 확산으로 받음 |
| 위층 투과 | T^(1 ÷ 굴절한 NoL), 굴절률 1.5, 위층 coverage만큼 | closure 무게(시선 쪽)만 |

SSR은 맨 위 closure만 받는다. 흐린 광택 둘째 lobe는 받지 않는다.

### 8.8 결정

| ID | 결정 |
|---|---|
| LSD6 | 비트 자리는 UE와 같고, 값의 반올림은 Rocks 공용 함수를 쓴다. UE `PackR8`은 버림이고 Rocks `EncodeUnorm`은 반올림이다. 저장 데이터는 프레임 안에서만 쓰므로 UE와 숫자가 같을 필요가 없다 |
| LSD7 | RG11B10은 Rocks 형식 순서(R이 하위)를 쓴다. UE `PackR11G11B10F`는 R이 상위다 |
| LSD8 | 물의 거칠기는 7 bit로 묶고 분리 주광 bit를 따로 쓴다. UE는 거칠기 8 bit를 그대로 쓰면서 풀 때 최하위 bit를 분리 주광으로 읽어(`SubstrateExport.ush`의 Roughness8Bits, `Substrate.ush`의 UnpackFastWaterPath) 거칠기에 따라 bit가 켜진다 |
| LSD9 | AO 칸에는 GBuffer C 알파와 같은 부호의 값을 둔다(개정 24). 부호화는 base pass가 한 번만 하고 해독 pass는 byte를 옮기기만 한다. 두 번 부호화하면 반올림과 dither가 겹친다 |
| LSD10 | 단어를 화소마다 지역 배열에 모은 뒤 렌더 타깃 3개와 배열 텍스처에 나눠 쓴다. UE는 매크로로 자리마다 바로 쓴다. 배열 길이는 머티리얼의 단어 수라 컴파일할 때 정해진다 |
| LSD11 | 세로 연산의 투과를 합친 coverage로 나눈다. UE는 마디를 만들 때는 나누지 않고 위층 투과를 쌓을 때만 나눈다. 그래서 세로 결과를 다시 위층으로 쓰면 coverage가 두 번 곱해져 아래층이 어두워진다. 위층이 늘 slab 하나인 머티리얼은 UE와 같은 값이다 |
| LSD12 | 경계면 굴절률로 분산을 줄이는 항은 넣지 않는다. UE 코드에는 있으나 물과 공기의 굴절률을 모두 1로 정의해(`SubstrateTree.ush` 13–14행) 값이 바뀌지 않는다 |
| LSD13 | 저장 방식을 CVar가 아니라 쿠킹 렌더 경로로 정한다. 어떤 base pass를 쿠킹했는지와 실행 설정이 어긋날 수 없고, 형식 사실·라이브러리·개발 셰이더 공급자의 통로를 그대로 쓴다 |
| LSD14 | 산란 데이터를 배열의 정해진 장(3–4)에 둔다. UE는 배열 끝에 두고 자리를 상수로 넘긴다 |
| LSD15 | SubsurfaceProfile의 이중 반사 lobe는 base pass가 흐린 광택으로 굽지 않고 조명이 profile에서 읽는다. Blendable 경로와 같은 식을 쓴다 |
| LSD16 | Eye의 F0는 0.028로 고정하고 해독할 때 specular 0.35로 되돌린다. 머티리얼의 specular 입력은 Blendable 경로만 쓴다(UE도 `SUBSTRATE_EYE_DEFAULT_F0`로 고정한다) |
| LSD17 | GBuffer를 읽는 pass를 저장 방식마다 나누지 않고 해독 pass 하나로 GBuffer A–D를 만든다. 셰이더 퍼뮤테이션이 늘지 않고 한 겹 화소의 화면이 Blendable 경로와 같은 식을 거친다. 대신 색과 F0가 두 번 양자화되고(20 bit 색 → 8 bit sRGB) 화면당 화소 24 byte 안팎의 GBuffer 메모리와 pass 하나가 더 든다. UE와 이름 붙인 차이다 |
| LSD18 | 그림자 수신 bias와 NoL 판정은 closure의 법선으로 한다. UE는 그림자 mask를 최상층 법선으로 한 번 만든다. Rocks는 광원 반복 안에서 그림자를 읽어 closure마다 정확한 값을 쓸 수 있다 |
| LSD19 | fuzz는 Charlie 분포와 Neubelt 가시성을 쓰고, 방향 알베도는 수치 적분에 맞춘 식(최대 오차 0.052)을 쓴다. UE는 sheen LTC 표다. rect light의 fuzz는 대표 방향으로 평가한다 |
| LSD20 | 얇은 부피의 반사율은 UE의 ALU 맞춤식을 쓴다. UE 데스크톱은 시선·광원 각을 넣은 3D 표를 쓴다. 에너지 보존 표(GGX 다중 산란)는 나머지 조명과 같이 끈다. UE는 Adaptive 저장이면 표를 켠다(`ShadingEnergyConservation.ush` 21행). 켜면 같은 재질이 저장 방식에 따라 다르게 보이므로 Rocks는 두 방식에 함께 넣을 때까지 끈다 |
| LSD21 | 번역기는 단일 표면 함수와 closure 함수를 한 원문에 함께 낸다. 한 쿠킹 대상이 Forward+·`Deferred`·`DeferredLayered`를 모두 컴파일할 수 있고, 앞의 둘은 표면 하나를 읽는다. UE는 프로젝트마다 저장 방식이 하나라 한쪽만 낸다 |
| LSD22 | 산란 데이터 두 단어는 Eye만 쓴다. slab의 산란은 단어에서 다시 읽을 수 있다. UE는 slab도 따로 쓴다 |
| LSD23 | decal을 closure에 적용할 때 base color·metallic·specular로 바꿔 GBuffer 재질과 같은 식으로 블렌드한다. UE는 확산색·F0에서 바로 블렌드한다. 그래서 UE에서는 색만 쓰는 decal이 F0를 0으로 만들고, 거칠기만 쓰는 decal이 decal의 F0를 원래 F0에 더한다. Rocks는 두 저장 방식의 decal이 같게 보인다. 바꾸고 되돌리며 생기는 차이는 덮지 않은 비율로 남겨, decal 경계에서 값이 튀지 않는다 |
| LSD24 | 최상층 무게가 접힌 closure의 coverage에서 시작한다. UE는 1에서 시작한다. Rocks에서는 반만 덮는 겉층의 법선과 거칠기가 최상층 데이터에 반만 섞인다 |

### 8.9 closure 내보내기

**언제 내는가.** 번역 대상의 `surfaceStorage`가 `Adaptive`이고, Surface 영역의 불투명·Masked 머티리얼이며, 표면 트리의 뿌리가 slab이거나 slab만 흐르는 연산일 때다. 셰이딩 모델 노드가 뿌리에 바로 이어진 머티리얼과 Unlit·Hair·Eye·물, 이들이 섞인 Select는 지금처럼 표면 하나를 base pass가 바꾼다(8.6절 표).

**예산 결과.** 예산 루프(`AnalyzeSurfaceBudget`)는 편 트리의 마디마다 결과를 함께 돌려준다(`SurfaceClosurePlan`). 마디는 전위 순서이고, closure면 켜진 기능과 맨 위·맨 아래 표지를 갖는다. parameter blending 뿌리도 closure다. 내보내기는 같은 순서로 기록 트리를 걸으며 closure 마디마다 지금의 접기(`Fold`)를 부른다. 한 겹으로 접히면 Blendable 결과와 같은 값이다. 예산이 끈 기능은 값이 있어도 0으로 둔다. 그래서 셰이더가 쓰는 단어 수는 늘 번역기가 센 수 안이다.

**생성 원문.**

| 정의·함수 | 내용 |
|---|---|
| `MATERIAL_LAYERED_CLOSURES` | closure 수. 정의가 없으면 표면 하나를 바꾸는 머티리얼이다 |
| `MATERIAL_LAYERED_WORDS` | 화소당 단어 수(8.3절) |
| `MATERIAL_LAYERED_COMPLEX` | 1이면 복합 배치를 쓸 수 있다. 0이면 closure 하나이고 무게가 늘 1이다 |
| `MATERIAL_LAYERED_BASES`·`MATERIAL_LAYERED_BASIS_TANGENTS` | 공유 기저 수와 접선이 있는 기저의 비트 |
| `MATERIAL_LAYERED_BASIS_INDICES` | closure마다의 기저 번호(2 bit씩) |
| `MATERIAL_LAYERED_BOTTOM_MASK`·`MATERIAL_LAYERED_TOP_MASK` | 맨 아래·맨 위 closure 비트 |
| `MATERIAL_LAYERED_OPERATORS` | 연산 값 배열의 길이 |
| `EvaluateMaterialLayeredClosures` | closure마다의 slab 입력, 연산 값(가로 비율·무게), 머티리얼 AO |
| `CombineMaterialLayeredClosures` | `LayeredOperators.rsh` 호출로 편 연산 트리(8.5절). 뿌리 마디를 돌려준다. `MATERIAL_LAYERED_COMPLEX`가 1일 때만 낸다 |

두 함수는 `MATERIAL_PASS_LAYERED_SURFACE`를 켠 pass만 컴파일한다(다층 저장 base pass와 10장의 forward pass 둘).

**UE와 다른 점.** 맨 아래가 아닌 closure도 산란이 있으면 MFP 단어를 센다. 그 closure는 얇은 부피로 저장되기 때문이다. thin 표지는 내보내지 않는다. UE의 raster slab은 이 값을 ray tracing과 반투명에만 쓴다.

**기저.** 법선이 같은 값(IR 번호)이면 기저를 나눠 쓴다. 이방성 closure는 접선까지 같아야 한다. 기저가 넷(`LayeredMaxBases`)을 넘으면 번역 오류다(UE도 오류 — `SubstrateTranslatorCommon.cpp` 2081행). 법선은 world 값이고 접선 공간 머티리얼이면 양면 부호를 곱한다(픽셀 법선과 같다).

**base pass.** `LayeredSurfaceFromClosures.rsh`가 다음 순서로 묶는다.

1. closure마다 slab을 만들고 `PrepareLayeredSlab`으로 부피를 정한다. 위층의 정반사가 남긴 빛은 1 − luma(환경 BRDF 근사)다. 표를 쓰지 않는 것은 머티리얼 PS의 텍스처 자리를 아끼려는 것이다.
2. 연산 트리를 돌려 무게·위층 투과·coverage·거칠기를 정한다.
3. 무게가 0인 closure를 뺀다. 남은 수와 무게로 종류를 고른다(단순·단일·복합).
4. 발광은 closure 발광 × 무게의 합이다. 최상층 데이터는 최상층 무게로 평균한 법선과 거칠기다.
5. AO의 다중 반사 색은 무게로 평균한 F0다.

closure를 단어로 묶는 반복문은 펼치지 않는다. 펼치면 closure 여덟의 dxc 컴파일이 13초에서 52초로 늘었다.

**렌더러.** traits의 `surface.layeredShadingModels`가 0이 아니면 closure를 낸 머티리얼이다. 값은 해독 pass가 낼 수 있는 셰이딩 모델 집합이고, view의 모델 mask·GBuffer D·산란 pass를 이것으로 정한다. 저장 텍스처의 단어 수는 view 머티리얼의 `uintPerPixel` 최댓값이다. closure 조명 pass 둘은 그런 머티리얼이 view에 있을 때만 돈다.

### 8.10 decal

저장한 단어에는 블렌드할 수 없다. 그래서 다층 저장 view는 Forward+처럼 decal을 DBuffer에 모으고 base pass가 적용한다([렌더러](Renderer/30-RS7Design/30.05-Decal.ko.md) 30.5절). GBuffer decal pass는 돌지 않는다.

| 순서 | pass |
|---|---|
| 1 | prepass(다층 저장 view는 늘 그린다) |
| 2 | DBuffer decal: base color·법선·거칠기 묶음을 쓰는 decal이 있을 때 |
| 3 | base pass: decal을 받는 그리기만 DBuffer를 읽어 적용한다. SingleLayerWater는 받지 않는다 |
| 4 | Emissive decal: 장면 색 |
| 5 | 해독 pass, 화면 AO, AO decal |

**표면 하나인 머티리얼.** 셰이딩 모델 규칙을 적용하기 전에 표면 값에 적용한다. Forward+ base pass와 같은 함수(`BasePassDecals.rsh`)다.

**closure 여럿인 머티리얼(`LayeredDecals.rsh`).** 연산 트리를 돌리기 전에 모든 closure와 공유 기저에 같은 decal을 적용한다. 층을 가리지 않는 것은 UE와 같다.

| 값 | 적용 |
|---|---|
| 확산색, F0, 거칠기 | base color·metallic·specular로 바꿔 블렌드한다(LSD23) |
| fuzz 양, MFP, 산란 반경 | 색을 덮지 않은 비율을 곱한다. 전부 덮으면 산란을 끈다. 위층의 얇은 부피도 그만큼 불투명해진다 |
| 흐린 광택 무게, 이방성 | 거칠기를 덮지 않은 비율을 곱한다 |
| 공유 기저의 법선 | world 법선을 블렌드하고 정규화한다 |
| clear coat 아래 법선 | 기저 법선과 같으면 함께 바꾸고, 따로 낸 법선이면 그대로 둔다 |

머티리얼의 DBuffer 조회 노드도 다층 저장 view에서 값을 읽는다. GBuffer 저장 view에서는 읽지 못하고 경고를 낸다.

**쿠킹.** `DBufferDecalPixel`과 `DeferredDecalEmissivePixel`은 `ForwardPlus`나 `DeferredLayered`를 쿠킹할 때 만든다. GBuffer에 쓰는 `DeferredDecalPixel`은 `Deferred`일 때만 만든다. `render.dbuffer`를 끄면 색·법선·거칠기 decal을 그리지 않고 경고를 한 번 낸다.

### 8.11 화면 시험

`TestContentLayered`는 렌더 경로 `ForwardPlus`·`Deferred`·`DeferredLayered`를 모두 쿠킹한다. 장면 LS는 같은 장면을 `RendererGpuDesc::layeredSurfaceStorage`를 끄고 한 번, 켜고 한 번 그린다. 위쪽에는 셰이딩 모델마다 상자가 하나 있고, 아래쪽 벽은 프레임마다 머티리얼을 바꾼다. 벽에는 색·법선·발광 decal이 걸린다. 같은 비교를 구운 조명으로 한 번 더 한다(모든 물체에 라이트맵, 광원 둘은 Stationary — Renderer 30.7.11절).

| 비교 | 기대 |
|---|---|
| 셰이딩 모델 상자 아홉, DefaultLit 벽, slab 하나인 벽 여섯(기운 법선 둘과 산란 profile 둘 포함) | 두 저장의 장면 색이 같다. 구운 조명이면 GBuffer C 알파의 간접 조도도 같다 |
| slab A와 B를 가로로 섞은 벽(B 0.25) | 다층 저장으로 따로 그린 A와 B의 색을 0.75와 0.25로 더한 값 |
| 법선이 반대로 기운 slab 둘을 반씩 섞은 벽 | 따로 그린 둘의 평균. 구운 조명이면 간접 조도도 평균이다 |
| 색이 다른 산란 profile slab 둘을 가로로 섞은 벽(B 0.25) | 따로 그린 둘의 색을 0.75와 0.25로 더한 값 |
| B가 A를 일부 덮은 벽(coverage c = 0.4) | c·B + (1 − c)·(하늘빛과 발광 + (1 − c)·직접광). 불투명한 위층은 아래층을 시선 쪽과 광원 쪽에서 한 번씩 가린다(8.7절 표의 위층 투과). 직접광은 A에서 광원 둘을 뺀 프레임으로 나눈다 |
| decal 자리 | 위 비교가 모두 그대로 성립한다. decal이 closure마다 같게 적용되기 때문이다. 다만 산란 profile 벽은 산란이 decal 경계를 번지게 하므로 보지 않는다. 구운 조명에서는 두 저장끼리의 비교도 보지 않는다. GBuffer 저장의 decal은 base pass 뒤에 적용돼 구운 확산에 들어가지 않는다 |

한도는 자리마다 평균 상대 오차 3%, 화소 하나 12%다. 색을 두 번 양자화하는 차이(LSD17)를 담는다. Eye는 두 저장의 F0가 달라(LSD16) 8%와 30%다. A와 B가 서로 비슷해 보이면 무게 합 비교가 아무것도 말하지 않으므로, 두 벽의 차이가 20%를 넘는지도 본다. `pixelStorage`가 없는 장치는 이유를 출력하고 비교하지 않는다.

## 9. 개정 기록

- 개정 1(2026-11-27): 사용자 지시("후속으로 계획은 잡아둬. 나중에라도 지원해야함")에 따라 처음 썼다. 내용은 UE 5.8 Substrate 조사 요약, 목표 범위 LS-G1–X2, 단계 LS0–LS7, 결정 LSD1–LSD5(미확정, 권장안), 선행, 다른 문서 개정 요청이다. 계획 14.4절 문구와 EngineShaders 4.24절 A29 행을 이 문서에 맞춰 고쳤다.
- 개정 2(2026-12-04): LS1 머티리얼 몫 LS1a(표면 연산 한도 — MaterialSystem 6.11절 개정 82)를 끝내고 4절 LS1 행에 상태를 적었다. LS-G3은 LS0 뒤다.
- 개정 3(2026-12-04): LS-G3을 Blendable에서 끝난 것으로 정리하고(UE Blendable은 closure 1·byte 20이라 완전 단순화 — Rocks 접기와 같다) Adaptive 점진 단순화를 LS2로 옮겼다. LS1 끝.
- 개정 4(2026-12-04): LS0 Adaptive byte 배치를 UE 5.8 그대로로 기록했다(렌더 rocks-23 결정). 번역기 Adaptive 예산 루프를 끝냈다(MaterialSystem 개정 84).
- 개정 5(2026-12-23): LS2를 하위 단계 여덟으로 나누고(8.1절) 화소 데이터의 비트 자리·단어 수·저장 설정을 적었다. LSD3을 확정했다(형식 정의로 켬). 결정 LSD6–LSD10을 더했다.
- 개정 6(2026-12-23): LS2b 연산 트리의 식(8.5절)과 결정 LSD11·LSD12를 더했다.
- 개정 7(2026-12-23): LS2c0이 이미 있음을 확인하고 LS2c를 둘로 나눴다. 저장 방식을 CVar에서 쿠킹 렌더 경로 `DeferredLayered`로 바꾸고(8.4절, LSD13), base pass 출력(8.6절)과 LSD14·LSD15를 더했다. 결정 표는 8.7절이다(개정 8부터 8.8절).
- 개정 8(2026-12-23): LS2e를 소비처마다의 갈래에서 base pass 뒤 해독 pass 하나로 바꿨다(8.7절, LSD17). 여러 겹 화소의 조명을 LS2f로 나누고, 타일 분류 LS2d를 마지막으로 옮겼다. LSD16을 더했다.
- 개정 9(2026-12-23): LS2f 여러 겹 화소의 조명(8.7절)과 결정 LSD18–LSD20을 더했다. 산란 profile closure의 근사 규칙과 표지를 켜는 특성을 적었다.
- 개정 10(2026-12-23): LS2g를 넷으로 나누고 closure 내보내기(8.9절)와 결정 LSD21·LSD22를 더했다. LSD20의 UE 에너지 보존 표 설명을 바로잡았다(Adaptive는 켠다).
- 개정 11(2026-12-23): LS2g2의 단어 예산을 쿠킹 설정에서 대상 프로필 `shaderSettings`로 옮겼다(플랫폼마다 다른 값). 에디터 원천의 렌더 경로 규칙을 적었다.
- 개정 12(2026-12-23): LS2g3 다층 저장 view의 decal(8.10절)과 결정 LSD23을 더했다.
- 개정 13(2026-12-23): LS2g4 화면 시험(8.11절)을 더했다.
- 개정 14(2026-12-23): LS-F4 Toon의 설계를 [ToonShading](ToonShading.ko.md)으로 옮겼다. LS2d는 화면이 그대로이고 비용만 주는 일이라 사용자 지시(최적화는 나중에 따로)에 따라 최적화 단계로 미뤘다.
- 개정 15(2026-12-24): 첫 실행에서 나온 결과를 반영했다. 최상층 무게가 coverage에서 시작하고(LSD24), 전용 배치가 담지 않는 값을 적었다.
- 개정 16(2026-12-26): LS3의 세부를 [10장](LayeredSurface/10-Forward.ko.md)에 적었다. 반투명 slab은 늘 closure로 조명하고 색 투과를 합성한다. 결정 LSD25–LSD29를 더했다.
- 개정 17(2026-12-26): LS4의 세부를 [11장](LayeredSurface/11-Scatter.ko.md)에 적었다. MFP 산란은 화소마다의 거리로 화면 공간 산란을 거치고, 거친 굴절은 최상층 빛을 떼어 낸 뒤 장면 색을 흐린다. 결정 LSD30–LSD37을 더했다.
- 개정 18(2026-12-26): LS5의 세부를 [12장](LayeredSurface/12-Features.ko.md)에 적었다. 거친 확산은 실행 중 설정이고, 글린트는 사전 텍스처 없이 이항 분포로 조각 수를 뽑는다. 결정 LSD38–LSD41을 더했다.
- 개정 19(2026-12-26): LS5b를 구현했다. 조각 수는 Poisson 근사로 뽑고, 조각 밀도는 칸마다 4워드로 담으며, 번역기가 글린트를 뭉쳐 굽던 자리를 closure의 네 값(밀도·uv·두 미분)으로 바꿨다. 합칠 수 없는 slab은 평균 밀도로 굽는다.
- 개정 20(2026-12-26): LS5c(specular profile)의 세부를 12.3절에 적었다. profile마다 직접광 표와 환경광 표를 atlas 한 장에 담고, 구울 때는 문맥 값 하나로 색을 읽는다. 결정 LSD42–LSD44를 더했다.
- 개정 21(2026-12-26): LS6(시각화)의 세부를 [13장](LayeredSurface/13-Visualization.ko.md)에 적었다. 보기는 다섯이고, 속성표의 숫자는 셰이더가 찍는다. 결정 LSD45–LSD49를 더했다.
- 개정 22(2026-12-26): LS7(Radia)의 세부를 [14장](LayeredSurface/14-Radia.ko.md)에 적었다. 화면 간접광과 추적한 반사를 closure마다 구하고, surface cache의 색은 closure의 무게 합이다. RT와 패스 트레이싱은 Radia RD11로 넘겼다. 결정 LSD50–LSD54를 더했다.
- 개정 23(2026-12-26): Forward+ 불투명 slab이 라이트맵을 closure마다 받는다(10.2절). Deferred 다층 저장 view는 Renderer RS7e5 전까지 라이트맵 없이 그린다.
- 개정 24(2026-12-25): 구운 조명(Renderer RS7e5c)을 반영했다. 머리 bit 3–4를 정적 조명 상태로, bit 8–15를 GBuffer C 알파와 같은 부호로 바꾸고(LSD9), 정적 그림자 mask 장과 해독 pass의 GBuffer E 출력, 장면 LS의 구운 조명 비교를 더했다.
- 개정 25(2026-12-25): 개정 24의 리뷰를 반영했다. 산란 근사의 base color를 산란 closure 전부의 합으로 바꾸고, clear coat 배치가 담지 않는 기능을 묶기 전에 빼며, 장면 LS에 산란 slab 섞기와 라이트맵 없는 상자를 더했다.
- 개정 26(2026-12-27): 구운 조명과 LS3–LS7을 합쳤다. Deferred 다층 저장 view도 라이트맵과 볼륨 라이트맵을 closure마다 받고(개정 23의 제한을 없앰), Forward+ 불투명 slab은 볼륨 라이트맵과 구운 그림자 mask도 받는다(10.2절). 시각화는 구운 조명이 있는 view에서 AO 칸을 간접 조도와 나눠 읽고, 정적 그림자 mask의 4 byte를 센다(13장).
