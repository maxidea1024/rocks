# 렌더러(Renderer) 설계 — 21. RS0a 설계

[목차](README.ko.md)

## 21. RS0a 설계(개정 16–20, 2026-11-28–29)

17.2절 RS0a(렌더 단독)의 구현 설계다. 머티리얼 세션이 MS3f(머티리얼 셰이더를 Project 라이브러리에 실제로 컴파일)를 하려면 렌더러 pass 셰이더 타입이 먼저 있어야 하므로, 그 부분을 **RS0a1**로 먼저 끝내고 알린다. 나머지 런타임(장면·view·가시성·GPU Scene 업로드·pass 실행)이 **RS0a2**다. 개정 18은 교차 리뷰(막는 문제 4·중요 12·사소 6)를 반영했다.

### 21.1 RS0a1 범위

- `RendererShaders` 모듈(3.2절 배치)과 그 엔진 모듈 등록.
- 머티리얼 pass 타입 넷과 엔진 타입(위치 전용 depth·velocity, 21.3절), "지원 머티리얼" 판정과 traits 거르기(21.4절), 정적 메시 정점 입력 타입 `StaticMesh`(21.5절).
- 머티리얼 문맥 공급 VIEW·VERTEX·PRIMITIVE(21.6절), GPU Scene 인스턴스 항목(21.7절), 공유 상수·자원 선언(21.8절).
- 완료 기준(21.11절)과 머티리얼 세션 알림(21.9절).

RS0a1은 장치를 쓰지 않는다. 런타임 그리기는 RS0a2(21.10절)다.

### 21.2 모듈

- `Engine/Source/Runtime/RendererShaders`, 의존은 ShaderCore·RenderData·MaterialSchema·Core와, 파라미터 구조체의 자원 멤버 타입(`GraphBufferSrvParameter` 등)을 위해 RenderBase·RenderGraph다(3.2절 개정 19). Renderer를 링크하지 않고, 장치를 만들거나 명령을 기록하지 않는다. 쿠커(Commandlet)는 이미 RenderBase·RenderGraph·장치 backend를 링크하고, 장치 쪽 모듈이 셰이더 타입을 등록하는 선례(UiRender — `Commandlet.Build.cs:49–52`)가 있으므로 결정 RN11의 "쿠커는 장치 모듈을 링크하지 않는다"는 "쿠커는 장치를 만들지 않는다"로 읽는다.
- 수명 객체 Startup이 셰이더 타입 등록부(ShaderCore `ShaderTypeRegistry` — RenderBase `EngineShaderTypes`와 같은 방식)에 21.3절 타입과 21.5절 정점 입력 타입을 등록한다. 등록부가 얼기 전(엔진 모듈 시작 단계)이다.
- 쿠킹 등록부 원천(`ModuleShaderCookRegistrySource`)은 엔진 모듈 묶음을 시작해 등록부를 받으므로(`ModuleShaderCookRegistrySource.cpp:55–79`), `RendererShaders`가 엔진 모듈 묶음에 들어 있으면 쿠커가 이 타입을 본다(3.2절 개정 14). 엔진 렌더를 쓰는 타깃(Sandbox·Commandlet·EngineTests·EngineModular)의 엔진 묶음에 넣는다(개정 20 — 게임 템플릿은 지금 Foundation 계층만 써서 엔진 렌더 모듈이 없다. 엔진 렌더를 쓰는 템플릿이 생기면 함께 넣는다).
- 원문(개정 20 — 엔진 셰이더 3장 배치): pass `.rsf`와 공용 `.rsh`는 `/Engine/Private/BasePass/`(`MeshPassCommon.rsh`·`MaterialPassSupply.rsh`·`DepthPasses.rsf`·`ForwardOpaquePass.rsf`·`PositionOnlyDepth.rsf`·`VelocityPass.rsf`·`VelocityEncoding.rsh`), GPU Scene 읽기는 `/Engine/Private/Scene/GpuSceneRead.rsh`, 정점 입력은 `/Engine/Private/VertexInput/`. 위치 전용 엔진 타입은 머티리얼 pass와 파일을 나눈다(머티리얼 생성 원문 연결 `/Engine/Generated/Material.rsh`는 머티리얼 job에만 있다).
- 장치 정점 배치(어느 stream·형식을 어느 location에 묶는지)는 RenderBase 10.6절 (3)대로 desc에 넣지 않고 **Renderer**가 메시마다 만든다. `RendererShaders`는 location 표(21.5절)만 정한다.

### 21.3 셰이더 타입

머티리얼 타입(머티리얼마다 곱한다 — 14.3절 행 가운데 RS0이 쓰는 것):

| 타입 | 단계 | `MeshPass` | 원문·진입점 | 거르기(21.4절) | UE |
|---|---|---|---|---|---|
| `DepthPassVertex` | VS | `Depth` | `BasePass/DepthPasses.rsf` `DepthPassVertex` | 지원 머티리얼·(위치를 바꾸거나 모든 픽셀을 쓰지 않음) | `TDepthOnlyVS<false>` |
| `DepthPassPixel` | PS | `Depth` | 같은 파일 `DepthPassPixel` | 지원 머티리얼·(마스크 또는 PDO) | `FDepthOnlyPS` |
| `VelocityMaterialVertex`·`VelocityMaterialPixel`(53.5절 FU5) | VS·PS | `MaterialVelocity` | `BasePass/VelocityMaterialPass.rsf` | `DepthPassVertex`와 같다 | `FVelocityVS`·`FVelocityPS`의 머티리얼 경로 |
| `ForwardOpaqueVertex` | VS | `ForwardOpaque` | `BasePass/ForwardOpaquePass.rsf` `ForwardOpaqueVertex` | 지원 머티리얼 | `TBasePassVS` |
| `ForwardOpaquePixel` | PS | `ForwardOpaque` | 같은 파일 `ForwardOpaquePixel` | 지원 머티리얼 | `TBasePassPS` |

엔진 타입(머티리얼 없음, 정점 입력 축만 — RenderBase `BuiltinMeshVertex`와 같은 방식, `EngineShaderTypes.cpp:22–39`):

| 타입 | 단계 | 쓰임 | UE |
|---|---|---|---|
| `DepthPositionOnlyVertex` | VS | 위치 전용 depth(아래) — `BasePass/PositionOnlyDepth.rsf` | `TDepthOnlyVS<true>` |
| `VelocityPositionOnlyVertex`·`VelocityPositionOnlyPixel` | VS·PS | 위치 전용 머티리얼의 이동 물체 velocity(현재·이전 변환) — `BasePass/VelocityPass.rsf`, 출력은 `RG16Float`의 (이전 − 현재) viewport UV(jitter 없음, 7.1절 velocity 규약) | `FVelocityVS`·`FVelocityPS`의 기본 머티리얼 경로 |
| `HzbBuild`(RS0a2) | CS | HZB furthest·closest(F5) | `FHZBBuildCS` |

- 머티리얼 타입 넷은 `ShaderTypeMaterialShader | ShaderTypeVertexInputAxis`이고 `materialShouldCompile`(셰이더 시스템 SSD86)만 쓴다. 엔진 타입은 `shouldCompile`(정점 입력 = `StaticMesh`)이다.
- **위치 전용 depth(UE와 같은 판정, 다른 배치).** UE는 "불투명이고, 위치를 바꾸지 않고(WPO·PDO 없음 — UE `MaterialModifiesMeshPosition`은 PDO도 넣는다, `HLSLMaterialTranslator.cpp:1730`), 모든 픽셀을 쓰고(마스크 없음), 정점 입력에 위치 전용 stream이 있는" 머티리얼의 depth를 위치 전용 VS와 기본 머티리얼로 그린다(`Renderer/Private/DepthRendering.cpp:949–990`, 둘째 갈래: 위치 전용 stream이 없으면 기본 머티리얼 + 전체 VS). Rocks 정적 메시는 위치 stream이 따로 있으므로(21.5절) 첫째 갈래만 있다. 이 VS는 머티리얼 함수를 부르지 않으므로 엔진 타입으로 둔다(머티리얼마다 곱하지 않아 쿠킹이 줄고, RS0a2 depth prepass가 머티리얼 없이 돈다).
  - 컬 모드는 원래 머티리얼의 양면 여부를 따른다(UE `DepthRendering.cpp:1016–1017`) — 셰이더가 아니라 렌더러 상태 묶음 키다.
  - UE `WritesEveryPixel`은 dithered LOD 전환·stencil·wireframe에서도 거짓이다(`MaterialShared.cpp:4886–4895`). Rocks에 이 기능이 생기면 이 판정에 더한다.
- **RS0의 base pass는 따로 두지 않는다.** RS0의 "Unlit·emissive base pass"는 `ForwardOpaque`를 지원 shading model {Unlit}으로 만든 것이고, RS1이 같은 타입에 DefaultLit 조명과 14.3절 퍼뮤테이션 차원을 더한다(원문이 바뀌므로 셰이더 집합 id가 바뀐다 — 하위 호환 없음 규칙대로 다시 쿠킹한다).
- **출력.**
  - `DepthPassPixel`: 마스크면 `clip(opacityMask − clipValue)`, PDO면 `SV_Depth`. 둘 다 없는 머티리얼(WPO만·엔진 기본 머티리얼)은 VS가 위치만 내고 PS는 빈 함수다(개정 20 리뷰 — UE `TDepthOnlyVS`의 위치 전용 출력과 null PS). `SV_Depth`는 conservative depth(`SV_DepthLessEqual` — UE `OPTIONAL_OutDepthConservative`)가 아니어서 early-Z를 잃는다: GLES(`GL_EXT_conservative_depth`)·형식별 지원을 확인해 성능 단계에서 바꾼다.
  - `ForwardOpaquePixel`: SceneColor(`RGBA16Float`) 하나에 Unlit 결과 `emissive`(UE Unlit은 emissive를 장면 색에 그대로 쓴다). **마스크면 늘 `clip`**(prepass 없는 프로필 — 21.12절 — 에서도 맞고, prepass에서 마스크한 머티리얼의 base pass는 UE처럼 `Equal`이라 같은 결과다 — 23.5절 개정 31). **PDO면 `SV_Depth`**(prepass와 같은 깊이를 써야 base pass 깊이 시험이 prepass와 같은 표본을 고른다 — 14.1절).
- **위치 불변(invariance).** depth·velocity·base pass의 VS가 같은 정점에 bit 단위로 같은 clip 위치를 내야 base pass 깊이 시험(`GreaterEqual`, early pass 마스크 머티리얼은 `Equal` — 23.5절)과 velocity 깊이 읽기가 prepass와 같은 표본을 고른다(엔진 라이브러리 VS와 Project 라이브러리 VS가 섞인다). 규칙: 위치는 공용 함수 하나(`GpuSceneTranslatedWorldPosition`·머티리얼 VS는 `MeshPassMaterialTranslatedPosition`, 21.5절)로만 만들고, `SV_Position` 출력은 단계 사이 struct 맨 앞의 `precise` 멤버다(셰이더 시스템 7.2절 7항)(UE `INVARIANT_OUTPUT`·`INVARIANT()` — `PositionOnlyDepthVertexShader.usf:13,25`, `DepthOnlyVertexShader.usf:24,61`, `BasePassVertexShader.usf:76`). GLSL은 RS0a1 컴파일 시험에서 HLSL `precise`만으로는 `invariant gl_Position`이 나오지 않음을 확인했고(SPIR-V에 연산 NoContraction만 남는다), 셰이더 시스템 개정 73(7.2절 8항)이 SPIR-V 고쳐 쓰기에서 정점 `BuiltIn Position` 출력에 `Invariant` 장식을 늘 더해 해결했다(UE SPIR-V 경로 기본값과 같은 결과 — `ShaderConductorContext.h:99`. upstream DXC에는 그 인자가 없다). 시험이 GLES 정점 출력마다 `invariant gl_Position`을 확인한다. 최종 확인은 RS0b self-test 4부의 깊이 bit 일치 시험이다(prepass 깊이 = prepass 끔 base pass 깊이 — 23.8절, 개정 31).

### 21.4 지원 머티리얼 판정과 traits 거르기

- **지원 머티리얼(머티리얼 단위).** 다음을 모두 만족하는 머티리얼이다. 머티리얼 타입 넷의 거르기는 모두 이 판정을 먼저 본다. 그래서 대체는 **머티리얼 단위**다: 지원하지 않는 머티리얼은 모든 pass(depth·velocity·base)를 엔진 기본 머티리얼로 그리고, pass마다 따로 대체하지 않는다(대체하면 prepass와 base pass 깊이가 달라 `Equal`이 깨진다 — UE도 셰이더 맵이 없으면 머티리얼 전체를 대체한다).
  - `domain == Surface`, `blendMode`가 Opaque 또는 Masked.
  - `shadingModels`가 0이 아니고 지원 집합의 부분집합(RS0 {Unlit}, RS1부터 {Unlit, DefaultLit} — `RendererShaders` 상수 하나).
  - 형식 등급 ≥ `minimumTier`(아래).
- **형식 등급.** MaterialSystem 6.4절 요구("형식 등급이 `minimumTier`보다 낮은 형식은 거르기에서 빠진다")를 따른다. 등급은 형식 정의 `capabilityTier`(Mobile·Sm5·Sm6 — 셰이더 시스템 12.1절 개정 73, 머티리얼 요구 MSR9)이고 `ShaderFormatFacts.capabilityTier`·셰이더 정의 `ROCKS_CAPABILITY_TIER_*`로 온다. DXC 셰이더 모델에서 유도하지 않는다(개정 20 리뷰 — VULKAN_SM5·METAL_SM5·GLES는 DXC 6_0으로 컴파일하지만 UE처럼 SM5·Mobile 등급이다: `SP_VULKAN_SM5`·`SP_METAL_SM5` = `ERHIFeatureLevel::SM5`). GLES31_PC(Pc+Mobile)는 Mobile 등급이다(실행 기기 능력이 모바일 GLES와 같다 — 형식 정의 검사가 Mobile 분류 ⇔ Mobile 등급을 강제한다).
- **pass별 조건.**
  - `DepthPassVertex`: `usesWpo || usesPdo || usesOpacityMask`(UE `!bWritesEveryPixel || MayModifyMeshPosition` — `DepthRendering.h:93–98`). 아니면 `DepthPositionOnlyVertex`가 그린다.
  - `DepthPassPixel`: `usesOpacityMask || usesPdo`(UE `DepthRendering.h:136`).
  - `ForwardOpaque*`: 지원 머티리얼이면 늘.
  - 정점 입력 타입이 `StaticMesh`(21.5절).
- **엔진 기본 머티리얼.** `engineDefaultMaterial`이면 네 타입을 모두 컴파일한다(UE special 머티리얼은 `TDepthOnlyVS<false>`도 컴파일한다 — `DepthRendering.h:86,96`). 기본 머티리얼은 지원 머티리얼이어야 한다(Opaque·Unlit 또는 DefaultLit). 어기면 쿠킹 오류여야 한다: 거르기 함수는 bool이라 오류를 낼 수 없으므로 검사 자리는 엔진 기본 머티리얼을 쿠킹하는 MaterialCook이다(개정 20 리뷰 정정 — 셰이더 라이브러리 단계는 traits를 해석하지 않는다, ShaderCore 계약). MaterialCook이 엔진 기본 머티리얼 묶음마다 형식별로 "머티리얼 셰이더 타입 전부(개발 전용 제외, 그 형식이 요구 기능을 갖춘 것) × 정점 입력 전부"의 조합이 모두 있는지 확인하고 빠지면 그 형식을 `MaterialDefaultIncomplete` 오류로 낸다(머티리얼 EC3 — c134ccae2, 개정 27). 기본 머티리얼 묶음은 사용 대상과 무관하게 정점 입력 전부로 넘긴다. 지금 경우는 머티리얼 pass 타입 넷 × `StaticMesh`다. 엔진 콘텐츠 머티리얼의 셰이더는 Project 종류 라이브러리에 든다(UE 5.8과 같다 — 에셋 AssetSystem 4.7절). 런타임(RS0b)도 엔진 기본 머티리얼의 셰이더가 없으면 Fatal이다(대체할 머티리얼이 없다).
- **traits 읽기.** 거르기는 조합마다 불리므로 할당 없이 읽어야 한다. MaterialSchema에 고정 부분만 읽는 `ReadMaterialShaderTraitsFixed(bytes, fixed, consumed)`(custom 출력 이름 목록은 길이만 건너뜀, 할당 없음)를 요청한다(머티리얼 세션 요구 MSR20). 손상 바이트는 거르기 false와 Log Error다(계약 위반). 묶음 원천(MaterialCook)이 묶음을 넣기 전에 traits를 읽기로 검사하므로(`MaterialShaderBundle.traits` 계약 — `MaterialTranslationNugget.cpp`) 정상 쿠킹에서는 일어나지 않는다(개정 20 리뷰 정정 — 셰이더 라이브러리 단계의 별도 검증은 두지 않는다).
- **문맥 기능.** 공급하지 않는 기능(21.6절 밖)을 쓰는 머티리얼도 컴파일한다. 그 접근자는 UE 기본값을 돌려준다(`MaterialContext.rsh` 머리 계약 — UE도 그 데이터가 없는 정점 팩토리·pass에서 같은 기본값이다). 렌더러가 그 기능을 나중에 공급하면 원문이 바뀌어 다시 컴파일된다.

### 21.5 정적 메시 정점 입력 타입 `StaticMesh`

- **이름.** 정점 입력 타입 이름은 머티리얼 사용 대상 이름과 같은 `StaticMesh`다(`MaterialSchema/VertexInputUsage.h:16`). 정점 입력 id는 이름 해시이므로, 머티리얼 쪽은 사용 대상 이름을 해시해 id를 얻는다(변환 표가 없다 — MaterialSystem 12장 "usage → id 표는 RS0가 만든다"를 이 규칙으로 닫는다). 다른 정점 입력 타입(skinned — RS12)도 같은 규칙이다.
- **원문 둘(위치 전용과 머티리얼 채우기 분리).**
  - 등록 원문 `/Engine/Private/VertexInput/StaticMeshVertexInput.rsh`(개정 20): pass가 `VERTEX_INPUT_POSITION_ONLY`·`VERTEX_INPUT_MATERIAL_PASS`(0·1)를 정의하고 `/Engine/Generated/VertexInput.rsh`로 include한다. 위치 전용이면 속성 읽기만, 머티리얼 pass면 `MaterialVertexInputs`·`MaterialInputs` 채우기와 정점 → 픽셀 출력(정점 입력 계약 함수 `VertexInputGetIntermediates`·`…GetMaterialVertexInputs`·`…GetVaryings`·`…GetMaterialInputs`·`…FinishMaterialInputs` — 다른 정점 입력 타입도 같은 이름을 준다)을 더한다(`MaterialCommon.rsh` 뒤).
  - `/Engine/Private/VertexInput/StaticMeshVertexFetch.rsh`: 정점 속성 구조체(location 표), UV clamp, tangent 기저. 머티리얼 원문을 include하지 않는다.
  - `/Engine/Private/Scene/GpuSceneRead.rsh`: 인스턴스 번호 → GPU Scene 항목 읽기(21.7절), 카메라 상대 위치 공용 함수(`GpuSceneTranslatedWorldPosition`·이전 판 — 21.3절 위치 불변), clip 변환, 법선 변환. 정점 입력과 공급 함수가 같이 쓴다.
- **location 표(고정).** 메시 에셋 5.1절 `MeshRenderStream`에서 Renderer가 장치 배치를 만든다. 셰이더가 읽는 location은 늘 같다.

| location | 속성 | 형식(메시) | 없을 때 |
|---|---|---|---|
| 0 | position | `Float3` | 없을 수 없다(쿠킹이 보장) |
| 1 | tangent(w = 1) | `Byte4Snorm` 또는 `Short4Snorm` | 없을 수 없다 |
| 2 | 법선(w = 쌍법선 부호) | 같음 | 없을 수 없다 |
| 3–6 | UV 쌍 0–3(채널 2k, 2k+1) | `Half4`·`Float4`(마지막 홀수 채널 `Half2`·`Float2`) | 마지막 UV stream을 되풀이해 묶는다. UV가 하나도 없으면 공용 기본 stream(0) |
| 7 | 정점 색 | `Bgra8Unorm`·`UByte4Unorm` | 공용 기본 stream(흰색) |

  - 셰이더가 선언하는 UV 쌍 수는 머티리얼이 쓰는 UV 수(`MATERIAL_NUM_TEXCOORDS`, 생성 원문)의 ⌈n/2⌉다. 머티리얼마다 컴파일하므로 퍼뮤테이션이 아니다. 위치 전용 엔진 타입은 location 0만 읽는다.
  - **UV 채널 clamp(개정 20).** 머티리얼이 메시보다 많은 UV를 읽으면 UE는 메시의 마지막 채널을 준다(`LocalVertexFactory.ush:731–758` — `min(채널, 메시 UV 수 − 1)`). 쌍 stream을 되풀이해 묶는 것만으로는 홀수 채널 수(마지막 쌍이 `Half2`)에서 `.zw`가 (0, 1)이 되어 UE와 다르다. 그래서 셰이더가 `MeshDrawConstants.texCoordCount`(21.8절 — 그리기의 메시 UV 수)로 채널을 clamp하고 그 채널의 쌍·반쪽을 고른다. UV 수 0이면 공용 기본 stream(0)을 읽는다.
  - **공용 기본 stream.** RenderBase 10.4절은 stride ≥ 형식 크기라 stride 0을 쓸 수 없다. 그래서 Renderer가 "정점 수 이상" 크기의 공용 버퍼(흰색 `UByte4Unorm`·0 `Half4`)를 하나씩 두고 필요한 메시 정점 수까지 늘린다. 셰이더가 읽는 location ⊆ 배치(10.4절)를 늘 지킨다.
  - 형식 변형(Snorm 폭, Half·Float)은 장치 배치가 흡수하고 셰이더 입력은 모두 float다. 정점 입력 타입은 하나이고 퍼뮤테이션이 없다.
- **인스턴스 변환.** RenderBase 10.5절: `instanceIndex = InstanceIndices[MeshDrawConstants.instanceListOffset + SV_InstanceID]` → 21.7절 항목 → 카메라 상대 위치.
- **법선·tangent 변환(개정 20 리뷰 — UE와 같게).** local에서 쌍법선 B = cross(N, T)·부호를 만들고 T = cross(B, N)·부호로 다시 구해 직교화한 뒤(UE `CalcTangentToLocal` — `LocalVertexFactory.ush:836–845`, 양자화 오차 보정), local → world 3×3에서 축마다 scale을 뺀 행렬(행 정규화 — UE `CalcTangentToWorldNoScale`의 `InvNonUniformScale`, `:600–608`)로 법선과 tangent를 바꾼다. UE처럼 비균일 scale의 법선을 역전치로 바꾸지 않는다(처음 설계의 여인수 변환은 수학적으로 더 정확하지만 UE와 결과가 달라 버렸다). `InvNonUniformScale`은 항목에 두지 않고 행 길이로 구한다.
- **tangent 기저(개정 20, UE와 같은 배치).** world tangent 기저 행은 [T′, B′, N′]이다: T′·N′ = 위 변환, B′ = cross(N′, T′) × (쌍법선 부호 × 행렬식 부호)(UE `AssembleTangentToWorld` — `LocalVertexFactoryCommon.ush`, `TangentToWorldSign = TangentSign × DeterminantSign` — `LocalVertexFactory.ush:974`). `UnMirrored`는 같은 부호(UE `Result.UnMirrored = TangentToWorld2.w` — `:517`)다. `VertexNormal` = N′, `VertexTangent` = T′.
- **보간값.** 머티리얼 보간값은 생성 원문의 `MATERIAL_NUM_INTERPOLANT_VECTORS`만큼 정점 출력에 이어 붙인다.
- **정점 → 픽셀 출력(개정 20).** 머티리얼 pass(Depth 픽셀·ForwardOpaque)는 같은 출력 구조체를 쓴다(셰이더 시스템 7.2절 7항 — `SV_Position`이 맨 앞, 그 뒤 `TEXCOORDn` 오름차순). 고정: `SV_Position`(`precise`), 카메라 상대 위치(WPO 포함), WPO 전 위치(머티리얼이 WPO를 쓸 때만 — 아니면 같은 값이라 보간하지 않는다), T′, N′와 부호(w), 정점 색, 인스턴스 번호(`nointerpolation uint` — 픽셀의 PRIMITIVE 값). 가변: CustomizedUv ⌈`MATERIAL_NUM_CUSTOMIZED_UVS`/2⌉개 float4, 사용자 보간 `MATERIAL_NUM_INTERPOLANT_VECTORS`개. 머티리얼 velocity pass는 이전 프레임 위치(이전 WPO 포함)를 하나 더 보낸다(53.5절 FU5): 머티리얼이 WPO를 쓰지 않으면 비어 있는 TEXCOORD5, 쓰면 TEXCOORD15다. 고정 6 + UV 최대 4 + 사용자 보간이 TEXCOORD 16(셰이더 시스템 7.2절 7항)을 넘지 않아야 한다. UE는 UV와 사용자 보간을 합쳐 16 scalar(float4 4개)로 막는다(`HLSLMaterialTranslator.cpp:1851–1858`) — Rocks 머티리얼 V9 상한(사용자 보간만 float4 16개)은 UE보다 넓어 pass 고정 출력과 합치면 넘을 수 있다. 머티리얼에 UE 규칙(UV + 사용자 보간 ≤ 16 scalar)을 요구한다(MSR22, 21.9절). 그 전에 넘는 머티리얼은 셰이더 컴파일 오류로 드러난다(조용히 자르지 않는다).

### 21.6 머티리얼 문맥 공급(RS0)

머티리얼 pass는 `MATERIAL_SUPPLY_VIEW`·`MATERIAL_SUPPLY_VERTEX`·`MATERIAL_SUPPLY_PRIMITIVE`를 1로 정의한 뒤 `MaterialContext.rsh` → 공급 함수 `/Engine/Private/BasePass/MaterialPassSupply.rsh` → `/Engine/Private/Material/MaterialCommon.rsh` 순으로 include한다(공급 함수는 생성 원문 `/Engine/Generated/Material.rsh` — `MaterialCommon.rsh` 끝 — 보다 먼저 선언돼야 하고 문맥 구조체 타입이 필요하다. 개정 20). PRIMITIVE 값과 `TexCoord`는 pass가 `Evaluate*` 전에 채우는 정적 상태(현재 인스턴스·단계별 UV)를 읽는다(문맥 구조체는 생성 표가 정해 인스턴스 칸이 없다). 나머지 기능(SKIN·LIGHTMAP·LIGHT·SKY·SCENE 등)은 공급하지 않으므로 UE 기본값이다(21.4절).

- **함수 수.** VIEW 37(개정 611 — `DepthOfFieldFunction`), VERTEX 4(개정 136 — `TransformTangentNormalToWorld`), PRIMITIVE 62(개정 936 — custom primitive data의 이전 값 둘, 생성 표 `MaterialContext.rsh`). 값의 출처는 다음과 같다.

| 묶음 | 함수 예 | 출처 |
|---|---|---|
| 변환(카메라·view·translated world, 현재·이전) | `MaterialPassTransformTranslatedWorldPositionToView`, `MaterialPassPreviousTransformViewVectorToTranslatedWorld` 등 | `View` 행렬(21.8절) |
| PreViewTranslation(현재·이전) | `MaterialPassPreViewTranslation` | `View` 카메라 위치 DF(21.8절)의 부호 반전 |
| 화면 | `MaterialPassPixelPosition`·`ViewportUv`·`PixelDepth`·`IsOrthographic` | `SV_Position`, `View` 크기·투영 |
| pass 정체 | `ShadowPass`·`RayTracingPass`·`ReflectionCapturePass`·`LightBakePass`·`GlobalIlluminationPass`·`VirtualizedGeometryPass` | pass 정의(RS0은 모두 거짓) |
| 경로 | `RenderPathDeferred`·`RenderPathForwardPlus` | 14.3절 경로 정의 이름 |
| 능력 등급 | `CapabilityTierSm5`·`Sm6` | 21.4절 형식 등급 |
| 기타 view | `PeriodicWorldOrigin*`·`PostProcessVolumeFlagTest`·`ScalarBlueNoise` | UE와 같은 식. 후처리 볼륨 플래그는 거짓, 파란 잡음은 RS0에서 시스템 텍스처가 없으므로 UE 기본값 — 시스템 텍스처가 생기면 공급 |
| 정점 | `MaterialPassTexCoord`·`TransformTangentVectorToWorld`·`WorldToTangent` | 21.5절 정점 입력·법선 변환 |
| 인스턴스·local 변환(현재·이전, double 판 포함) | `MaterialPassLocalToWorldDouble`·`TransformLocalPositionToWorld` 등 | GPU Scene 항목(21.7절). 역변환은 셰이더에서 3×4 역행렬 |
| bounds | `ObjectBounds`·`ObjectLocalBoundsMin` 등 | GPU Scene 항목 bounds |
| 인스턴스 값 | `PerInstanceRandom`·`PerInstanceFadeAmount`·`PerInstanceCustomData*`·`CustomPrimitiveData*` | 항목 칸이 생길 때까지 UE의 "데이터 없음" 기본값 — custom data는 55.4절(인스턴스)과 58장(primitive) |
| 미리 skin된 bounds | `PreSkinnedLocalBounds*` | 정적 메시는 local bounds와 같다(UE 정적 메시와 같다) |

- `MaterialInputs`의 view 칸(실시간·pre-exposure·FOV·temporal 번호·mip bias·이전 행렬 등)은 같은 `View` 값으로 채운다. RS0에 없는 값(노출 — RS6)은 UE의 "노출 없음" 값(pre-exposure 1)이다.
- 이 표의 "UE 기본값"은 데이터가 아직 없는 칸이다. 공급하지 않은 채 0이 조용히 들어가는 것이 아니라, 문서로 정한 값이다. 칸이 생기는 단계에서 표를 고친다.

#### 21.6.1 값별 정의(개정 20)

UE 정의(`BaseMaterialExpressions.ini:1038–1140`, `MaterialTemplate.ush`, `SceneView.cpp:2740–2830`)와 대조한 값별 식이다. **원칙: 렌더러 단계가 바뀌어도 머티리얼 셰이더가 다시 컴파일되지 않도록, 단계마다 달라질 값은 상수로 박지 않고 `View`·GPU Scene 칸에서 읽는다**(셰이더 컴파일 시간 — 모든 머티리얼이 렌더러 원문에 의존한다). 상수로 박는 것은 RS0 이후에도 정적 메시 단일 인스턴스에서 UE가 상수인 값뿐이다.

- **좌표.** translated world = world + PreViewTranslation, PreViewTranslation = −카메라 위치(UE와 같다). `M` = 항목의 local → 상대 world 3×4(21.7절), `h` = 항목 위치 상위, `c` = `View` 카메라 DF. 카메라 상대 위치 = `(h − c.high) + (p·M − c.low)`(21.5절 공용 함수).
- **Double 값**(`MaterialDouble3` — tile + offset): DF(high, low) → tile = `round(high / 2097152)`, offset = `(high − tile × 2097152) + low`(21.7절). 이 변환 하나만 쓴다.

| 값(공급 함수·칸) | 정점 | 픽셀 | UE 근거 |
|---|---|---|---|
| `PreViewTranslation`(이전) | −(c.high + c.low) Double | 같음 | `GetPreViewTranslation` |
| `Transform…ToView`·`…ToCamera`·`…FromView`·`…FromCamera`(위치·벡터, 이전) | `View`의 translatedWorldToView·translatedWorldToCameraView와 역(이전 판은 prev 행렬). 벡터는 3×3 | 같음 | ini `TransformTranslatedWorld…` |
| `PeriodicWorldOrigin(s)` | `frac(frac(hi) + frac(lo)) × s`, (hi, lo) = TwoProduct(PreView.high, 1/s) + PreView.low/s(확장 정밀도 — `ExtendedPrecision.rsh`) | 같음 | `GetPeriodicWorldOrigin`·`DFFracDemote` |
| `PeriodicWorldOriginPow2(s)` | `frac(frac(PreView.high/s) + frac(PreView.low/s)) × s` | 같음 | `DFFmodByPow2Demote` |
| `IsOrthographic` | `viewToClip._44 ≥ 1` → 1·0 | 같음 | `IsOrthoProjectionFloat` |
| `ScreenPosition`(칸) | `mul(float4(twp, 1), translatedWorldToClip)` | 같은 식(픽셀 twp) | `GetScreenPosition` |
| `PixelDepth` | view 공간 z = `mul(float4(twp, 1), translatedWorldToView).z` | 같음 | `GetScreenPositionDepth`(원근 w·직교 device z 역변환 = view z) |
| `ViewportUv` | clip → NDC → (x·0.5 + 0.5, −y·0.5 + 0.5) | `(SV_Position.xy − viewRectMin) × invViewSize` | `GetViewportUV` |
| `PixelPosition` | `ViewportUv × viewSize` | `SV_Position.xy − viewRectMin` | `GetPixelPosition` |
| `ScalarBlueNoise` | — | UE 기본값 0(파란 잡음 텍스처 — 시스템 텍스처 단계) | |
| pass 정체 6종 | 거짓(RS0 pass는 모두 일반 view pass) | 같음 | |
| `RenderPathDeferred`·`ForwardPlus` | pass 원문의 `RENDER_PATH_*` 정의(ForwardOpaque는 ForwardPlus, Depth·Velocity는 둘 다 거짓 — Default 입력). 깊이에 닿는 진입점(WPO·마스크·PDO)에서는 머티리얼 검증 V15가 경로 조건을 막으므로(`Translator.cpp:1472`) depth와 base pass의 위치·coverage·깊이가 같다(개정 20 리뷰 확인). UE는 경로를 플랫폼으로 하나 고른다(편차는 MaterialSystem 6.9절) | 같음 | MaterialSystem 6.9절 3항 |
| `CapabilityTierSm5`·`Sm6` | 형식 등급 SC10 정의 `ROCKS_CAPABILITY_TIER_SM5`·`ROCKS_CAPABILITY_TIER_SM6`(셰이더 시스템 개정 73 — 21.4절) | 같음 | |
| `PostProcessVolumeFlagTest(i)` | `(View.postVolumeUserFlags >> i) & 1` → 1·0 | 같음 | HT:11934–11944 |
| `CameraVector`(칸) | — | 직교면 −viewForward, 아니면 normalize(−twp) | `MaterialTemplate.ush:4702` |
| `ReflectionVector`(칸) | — | `−V + N × dot(N, V) × 2`(N = 픽셀 노멀, V = CameraVector) | `:4383` |
| 시간·크기 칸 | `time`·`realTime`·`deltaTime`(이전), `viewSize` = renderSize, `sceneTexelSize` = invBufferSize | 같음 | View UB |
| FOV 칸 | `fieldOfView`, tan·cotan = `tanAndInvTanHalfFov`(이전) | 같음 | `FieldOfViewWideAngles`·`TanAndInvTanHalfFOV` |
| 1인칭 칸 | `View` first person 값(1인칭 없으면 CPU가 장면 FOV·scale 1을 넣는다 — UE `GetFirstPersonScale`) | 같음 | `SceneView.cpp:2812–2815` |
| `worldViewOrigin`(이전) | viewToTranslatedWorld 원점 − PreViewTranslation(이전 = 이전 카메라 위치) | 같음 | `SceneView.cpp:2762, 2787` |
| 그 밖 view 칸 | `temporalSample*` = temporalAaParams, `resolutionFraction`(역수), `preExposure`·`oneOverPreExposure`, `postVolumeUserFlags`, `nearPlane`, `materialTextureMipBias`·`DerivativeMultiply`, `stateFrameIndexMod8` | 같음 | View UB |
| `TexCoord(i)` | 정점 UV(21.5절 clamp) | CustomizedUv i의 보간 값 | `GetMaterialPixelParameters` |
| `TransformTangentVectorToWorld(v)`·`WorldVectorToTangent(v)` | `mul(v, T2W)`·`mul(T2W, v)`(T2W = [T′, B′, N′]) | 같음 | HT `TransformTangent…` |
| `TransformTangentNormalToWorld(v)` | normalize(`mul(v, T2W)`) — decal pass는 decal 법선 변환(30.5절) | 같음 | MT `TransformTangentNormalToWorld` |
| 정점 칸 | `vertexColor`, `vertexNormal` = N′, `vertexTangent` = T′, `tangentToWorld`, `twoSidedSign`(픽셀: 양면 머티리얼이면 facing × 거울 view 부호(`viewFlags` `ViewFlagMirrored`) × 행렬식 부호, 아니면 1 — `:4713–4728`), `unMirrored` | | |
| 위치 칸 | `translatedWorldPosition`(정점: WPO 전, 이전 판은 이전 변환·이전 카메라), `worldPosition` = Double(twp − PreView), `localPosition`(정점: 정점 local 위치, 픽셀: twp의 local 역변환), `primitivePosition` = `localPosition`(단일 인스턴스), `…NoShaderOffsets`(픽셀: WPO 전 위치에서 같은 식) | | `MaterialTemplate.ush:4664–4690` |
| 변환 행렬 `InstanceToWorld`·`LocalToWorld…`(이전) | local → world float4x4(평행 이동 = world 위치를 float로 줄임 — UE `DFDemote`). `*Double` 판도 같은 float4x4다(MaterialSchema가 행렬을 Float4x4 하나로 둔다 — MSR23로 표현 확인 요청) | 같음 | `GetInstanceToWorld`·`GetLocalToWorldDF` |
| 역행렬 `WorldToLocal`·`WorldToInstance`(이전) | 3×3 역(여인수 / 행렬식)과 −원점·역 | 같음 | `GetWorldToLocal` |
| 위치·벡터 변환(local·instance ↔ world·translated world, 이전) | 위 행렬과 21.5절 공용 함수. world 위치 인자·결과는 Double | 같음 | HT `TransformBase` |
| `ObjectPosition`·`ObjectTranslatedPosition` | world 경계 중심 = local 경계 중심·M + h(Double·translated) | 같음 | `ObjectWorldPosition` = world bounds origin(Builder:194) |
| `ObjectBounds` | world 경계 반 크기 = Σ\|extent_i × M 행 i\| | 같음 | `ObjectBoundsX/Y/Z` = world BoxExtent(Builder:196–198) |
| `ObjectRadius` | min(local 구 반지름 × √max(열 길이²), \|world 반 크기\|) | 같음 | `FBoxSphereBounds::TransformBy`(`BoxSphereBounds.h:529–537`) |
| `ObjectOrientation` | normalize(M 행 2)(local Z축) | 같음 | `ObjectOrientation` |
| `ObjectLocalBounds*`·`InstanceLocalBounds*`·`PreSkinnedLocalBounds*` | local 경계(중심 ± 반 크기, Full = 2 × 반). 정적 메시 단일 인스턴스는 셋이 같다. 인스턴스 묶음의 Object 값은 묶음 전체다(55.4절) | 같음 | ini 1115–1126 |
| `ActorPosition`·`ActorTranslatedPosition`(이전) | 항목 actor 상대 위치 + h. 이전 = actor의 local 좌표를 이전 변환으로(UE와 같은 식) | 같음 | `MaterialTemplate.ush:1460–1462` |
| `PerInstanceRandom` | 항목 칸(RS0 CPU는 0 — UE 비인스턴스 `RandomID` 0) | 인스턴스 번호로 같은 칸 | `:1982–1990` |
| `PerInstanceFadeAmount` | 1(UE 비인스턴스 `PerInstanceParams.x` = 1). 인스턴스 묶음은 55.4절 | 같음 | `:1994–2010` |
| `PerInstanceCustomData*(i, 기본값)` | 기본값 인자(custom data 없음 — UE 범위 밖이면 기본값). 인스턴스 묶음은 55.4절 | 같음 | `:1501–1593` |
| `CustomPrimitiveData1·4` | 컴포넌트의 값(58.5절). 값이 없는 번호와 물체 행이 없는 pass는 0 | 같음(정점의 이전 프레임 평가는 이전 값) | |
| `DistanceCullFade` | 1 | 1(UE fade 없는 primitive는 `FadeTimeScaleBias` (0, 1)) — fade 단계에서 칸 | `:2013–2020` |

- **양면 픽셀 노멀.** UE는 tangent 공간 노멀 머티리얼의 world 노멀을 `TwoSidedSign`으로 뒤집는다(`MaterialTemplate.ush:4378–4381`). 뒤집을지는 머티리얼 속성(`tangentSpaceNormal`)이 정하므로 생성 원문 `EvaluateMaterialNormal`이 뒤집어야 한다(MSR21, 21.9절). pass는 `EvaluateMaterialNormal` 결과를 그대로 `pixelNormal`에 넣고 그 뒤 `ReflectionVector`를 채운다. MSR21 전에는 양면 머티리얼의 뒷면 노멀이 뒤집히지 않는다(RS0 Unlit에서 노멀은 PixelNormal·ReflectionVector 노드만 읽는다).
- **단일 인스턴스 가정.** RS0 GPU Scene 항목은 primitive 하나 = 인스턴스 하나다(UE 비 ISM 정적 메시와 같다). 인스턴스 여럿(ISM)은 primitive 값을 묶음 테이블로 나눈다: [55.4절](55-InstancedMeshDesign.ko.md).

### 21.7 GPU Scene 인스턴스 항목(MRD7 확정)

`RGBA32Float` typed buffer에서 인스턴스마다 `float4` 13개다(RenderBase 10.5절 추정 10–12, 개정 20에서 10 → 11, 개정 652에서 11 → 12, Polyte 개정 57에서 12 → 13). 용량은 `texelBufferElements ÷ 13`이다(최소 보장 65536이면 5,461 인스턴스).

| float4 | 내용 |
|---|---|
| 0 | 현재 위치 상위(DF high) xyz, w = 표시 비트를 정수값 float로(`uint(w)` — 비트 0 행렬식 음수, 1 해제된 행, 2·3 편집 선택·하위 선택, 4 WPO 끔(53.5절), 5 Masked Polyte(Polyte 4.1절), 7 한 점 정적 그림자(30.6.10절), 9–12 custom primitive data의 원소 수(58.3절), 나머지 예약, 2^24 미만). 비트 패턴(`asuint`)으로 담지 않는다: 작은 정수 비트는 float denormal이라 typed·texel buffer fetch(GLES·모바일)가 0으로 내릴 수 있다(개정 20 리뷰) |
| 1–3 | 현재 local → 상대 world 행렬의 열 셋(행 벡터 `p·M`의 열 — `dot(float4(p, 1), 열 j)` = world j − 상위 j) |
| 4 | 이전 위치 상위 xyz, w = local 경계 구 반지름(메시 에셋 bounds — `ObjectRadius`, 21.6.1절) |
| 5–7 | 이전 local → 상대 world 행렬의 열 셋 |
| 8 | local bounds 중심 xyz, w = per-instance random(RS0 CPU는 0) |
| 9 | local bounds 반 크기(half extent) xyz, w = 인스턴스 묶음 행이나 스플라인 행의 번호 + 1(0이면 없음, 55·56장). 라이트맵 행은 인스턴스 표지로 안다(30.6.3절) |
| 10 | actor world 위치 − 현재 위치 상위 xyz(UE `ActorWorldPosition`), w = 편집 Wireframe 색(42.5c절) |
| 11 | WPO 한도(53.5절 FU5): x = 최대 변위(cm, 0이면 제한 없음), y = 끄기 거리의 제곱(cm², 0이면 없음), z = Polyte 메시 행 + 1(0이면 Polyte로 그리지 않음), w = Polyte 머티리얼 표의 시작(Polyte 4.1절) |
| 12 | x = culling이 bounds를 축마다 늘리는 길이(cm — 최대 WPO + 머티리얼 변위, Polyte 9.5절), y = 스킨 메시의 skin 레코드 자리 + 1(아니면 0, 38.5a절). 나머지는 0 |

- **큰 월드: UE와 같은 double-float(MRD6 확정, 개정 18).** UE 5.8 GPU Scene은 격자가 아니라 double-float다: CPU에서 원점을 double로 만들고 `PositionHigh = float(원점)`, 행렬은 그 상위 기준의 상대 값이다(`Engine/Public/PrimitiveUniformShaderParametersBuilder.h:313–323`, `Core/Public/Math/DoubleFloat.h:22–25`, `Shaders/Private/SceneData.ush:153–155`). Rocks도 같다. 격자(tile) 방식은 버린다: 2^21 cm 격자면 격자 가장자리에서 하위 값이 2^20 cm까지 커져 정점이 약 0.125 cm 간격으로 양자화된다. DF는 위치와 무관하게 국소 정밀도가 유지된다.
- 카메라 상대 위치 = `(인스턴스 상위 − View.cameraPositionHigh) + (p·M − View.cameraPositionLow)`이고(5.1절), 이전 프레임도 같은 식이다. 계산은 21.5절 공용 함수 하나로만 한다(21.3절 위치 불변).
- 머티리얼 LWC 값(`MaterialDouble3` — tile 번호 + offset, `MaterialDouble.rsh:1–31`)이 필요한 함수(`*Double`)는 셰이더에서 DF → tile 변환을 한다: tile = `round(high ÷ UE_LWC_RENDER_TILE_SIZE)`, offset = `(high − tile × 크기) + low`(UE 머티리얼 LWC와 같은 tile 크기 2,097,152 cm — `Core/Public/Misc/LargeWorldRenderPosition.h:14`). 이 상수는 머티리얼 LWC에만 쓴다.
- 행렬식 음수 비트는 컬 방향과 법선 부호에 쓴다(RenderBase 10.5절 앞면). "이전 변환 있음" 비트는 두지 않는다 — 4.2절대로 갱신이 없으면 이전 = 현재로 쓰므로 항목에 늘 이전 값이 있다.
- UE `FInstanceSceneData`(`SceneData.ush:227`)는 역행렬·비균일 scale·primitive id·random 등을 더 담는다. RS0에는 쓰는 곳이 없어 넣지 않는다(쓰는 단계에서 항목을 늘린다 — 런타임 버퍼라 형식 호환이 없다).

### 21.8 공유 상수·자원·파라미터 layout(RS0 멤버)

15.2절 `View`·`Scene`을 RS0 멤버로 선언한다. 상수는 공유 상수 slot(RenderBase 9.5절), 자원은 공유 자원 구조체(9.6절), 생성 HLSL은 셰이더 시스템 SH3(16.2절)이다.

- `View`(slot): `translatedWorldToClip`(jitter 포함)·`translatedWorldToClipNoJitter`·`clipToTranslatedWorld`·`translatedWorldToView`·`viewToTranslatedWorld`·`translatedWorldToCameraView`·`cameraViewToTranslatedWorld`·`viewToClip`·`clipToView`와 각 이전 값, `cameraPositionHigh`·`cameraPositionLow`·`prevCameraPositionHigh`·`prevCameraPositionLow`(float3, DF), `renderSize`·`invRenderSize`·`viewRectMin`·`invBufferSize`(float2), `time`(UE GameTime)·`prevTime`·`realTime`·`prevRealTime`·`deltaTime`, `stateFrameIndex`·`frameIndexMod8`, `cullingSign`(UE `CullingSign` — 거울 view면 −1), `nearPlane`, `fieldOfView`·`prevFieldOfView`(float2 전체 각), `tanAndInvTanHalfFov`·`prevTanAndInvTanHalfFov`(float4), 1인칭 같은 넷과 `firstPersonScale`·`prevFirstPersonScale`, `temporalAaParams`(번호·개수·offset — RS0은 (0, 1, 0, 0)), `resolutionFraction`(비율·역수 — RS0은 1), `preExposure`·`oneOverPreExposure`(RS0은 1), `postVolumeUserFlags`(RS0은 0), `materialTextureMipBias`(RS0은 0)·`materialTextureDerivativeMultiply`(1). 개정 20에서 21.6.1절 값별 정의에 맞춰 늘렸다(UE View UB 값 — `SceneView.cpp:2740–2830`). 21.6절 공급 함수가 읽는 값은 모두 여기서 온다. 직교 투영 여부는 칸을 두지 않고 `viewToClip._44 ≥ 1`로 본다(UE `IsOrthoProjection`).
- `Scene`(slot): `instanceCount`.
- `SceneResources`(공유 자원 구조체): `InstanceData`(`RGBA32Float` typed buffer SRV), `InstanceIndices`(`R32Uint` typed buffer SRV).
- `MeshDrawConstants`(루트 상수 앞 16 byte, RenderBase 10.5절): `instanceListOffset`, `texCoordCount`(이 그리기 메시의 UV 채널 수 — 21.5절 clamp, 개정 20) + 예약 8 byte.
- **타입별 `parameterLayouts`**(라이브러리 항목의 layout 서명이 이 값이다 — 셰이더 시스템 SSD88):
  - 메시 pass 타입(머티리얼 넷·위치 전용 depth·velocity): `View`, `Scene`, `SceneResources`, `MeshDrawConstants`. 머티리얼 상수·텍스처는 머티리얼 생성 원문의 layout이고(MS4가 값을 채운다), 레이아웃 서명 칸은 MSR14가 정한다.
  - `HzbBuild`: 자기 pass 상수(원본 mip·크기)와 SRV·UAV.

### 21.9 머티리얼 세션에 줄 것과 받을 것

| 방향 | 내용 |
|---|---|
| 렌더 → 머티리얼(RS0a1) | 타입 이름 넷과 21.4절 거르기, 정점 입력 이름 = 사용 대상 이름(`StaticMesh`), 공급 기능 VIEW·VERTEX·PRIMITIVE, 생성 원문 호출 계약(아래) |
| 머티리얼 → 렌더 | MSR20 `ReadMaterialShaderTraitsFixed`(할당 없는 고정 부분 읽기), MS3d4·MS3f(RS0a1 타입으로 실제 컴파일), MS4 최소(17.1절) |
| 렌더 → 머티리얼(개정 20 요구) | 엔진 기본 머티리얼 쿠킹이 형식마다 머티리얼 셰이더 타입 전부 × 정점 입력 전부의 조합을 모두 얻는지 확인(21.4절 — EC3에서 일반 규칙으로 구현, 개정 27). MSR21: `tangentSpaceNormal`이면 `EvaluateMaterialNormal`이 결과에 `MaterialContextTwoSidedSign(c)`를 곱한다(UE `MaterialTemplate.ush:4378–4381` — 뒤집을지는 머티리얼 속성이 정한다). MSR22: 보간 예산을 UE 규칙으로 — CustomizedUv와 사용자 보간을 합쳐 16 scalar(`HLSLMaterialTranslator.cpp:1851–1858`), `MATERIAL_MAX_INTERPOLANT_VECTORS`를 그에 맞게(21.5절 정점 출력). MSR23: LWC 행렬 값(`*Double`)의 원문 표현 — 지금은 Float4x4 하나라 Double 판과 float 판이 같은 값이다(21.6.1절). MSR24: 생성 원문에 `MATERIAL_PIXEL_DEPTH_OFFSET_LEGACY` 0·1(traits `pixelDepthOffsetMode` — UE `PIXEL_DEPTH_OFFSET_MODE`, `HLSLMaterialTranslator.cpp:2320`) — 오기 전에는 pass가 기본값 AlongCameraVector로 계산한다 |

- **생성 원문 호출 계약.** 공급 정의 → `MaterialCommon.rsh` include → 픽셀에서 `EvaluateMaterialNormal`로 `pixelNormal`을 먼저 채운 뒤 `EvaluateMaterialSurface`(MaterialSystem 7장, 시험 pass `MaterialTestPass.rsf:32`와 같은 순서). 정점에서 `EvaluateMaterialVertex`(·이전), 마스크·PDO는 `EvaluateMaterialOpacityMask`·`EvaluateMaterialPixelDepthOffset`. 이것으로 MRD17(픽셀 법선 순서 — Renderer 담당)을 닫는다.

### 21.10 RS0a2(런타임) 순서 — 상세 설계는 22장(개정 21)

1. `Renderer` 모듈 골격, `RenderScene`(변경 목록 적용·SoA 표), `RenderView`·`ViewHistory`.
2. 가시성 V1(5.3절), 그리기 항목 캐시·상태 묶음(위치 전용 depth·velocity 항목 — 컬 모드는 머티리얼 양면, 행렬식 부호 따로 묶음).
3. `GpuScene` 업로드(변경 범위만, slot GPU 완료 gate 뒤 영역 재사용), `InstanceIndices` 프레임 목록, 공용 기본 정점 stream(21.5절).
4. depth prepass(불투명 인스턴스 전부를 `DepthPositionOnlyVertex`로 — prepass 유무는 인자, 21.12절), velocity(`VelocityPositionOnly*`), HZB(`HzbBuild`), 최소 tone map 연결, 공유 slot 등록(SM10 남은 부분).
5. 완료 기준: 17.2절 RS0a (a)·(b)·(c)·(e)와 RenderBase 10.5절 RS0 기준 — (`instanceListOffset`, `SV_InstanceID`) → 인스턴스 변환이 CPU 참조와 같은지 픽셀 대조(D3D12·Vulkan·GLES 미리보기, GLES는 VS texel buffer 경로), offset이 0이 아닌 그리기, 행렬식 음수 인스턴스의 별도 그리기와 컬링 픽셀.

런타임 Project 셰이더 라이브러리 열기(RR9)는 머티리얼 셰이더를 쓰는 RS0b의 일이다(17.2절 표를 그에 맞게 고쳤다).

### 21.11 RS0a1 완료 기준

- 등록: 머티리얼 타입 넷과 정점 입력 타입이 등록되고 엔진 열거(`EnumerateShaderLibraryCombinations` — `ShaderLibraryContents.h:46`)에 나오지 않는다(SSD88). 엔진 타입 셋(`DepthPositionOnlyVertex`·`VelocityPositionOnlyVertex`·`VelocityPositionOnlyPixel`)은 엔진 열거에 나오고 엔진 라이브러리에 쿠킹된다.
- 거르기 표 시험: traits 조합(domain·blend·shading model·마스크·WPO·PDO·기본 머티리얼·tier × 실제 형식 정의 다섯의 등급)마다 네 타입의 컴파일 여부가 21.4절과 같다. 손상 traits 바이트(잘림·남는 byte)는 false. 기본 머티리얼 조합 검사는 MaterialCook 몫이다(21.4절).
- 컴파일 시험(개정 20 — 구현): 문맥 값 표의 VIEW·VERTEX·PRIMITIVE 값을 전부 부르는 시험 원문 넷(Opaque·Masked 양면 UV 8·보간 4(MSR22 뒤 상한 — 개정 27)·WPO+PDO 홀수 UV·Masked WPO+PDO)과 생성기 골든 원문 넷으로 머티리얼 타입 넷을, 엔진 타입 셋과 함께 형식마다(D3D12·D3D11·Vulkan·GLES 둘) 컴파일한다. 머티리얼 job은 쿠킹 옵션(`warningsAsErrors` false — SSD79)이고 생성 머티리얼 원문 밖의 경고가 없음을 단언한다(생성 원문 경고는 생성기 몫 — 골든 Math의 FXC X3554 `[branch]`는 머티리얼 세션에 알림). GLES 정점 출력의 `invariant gl_Position`과 Vulkan SPIR-V Position의 Invariant 장식을 확인한다(21.3절). Metal·D3D11 대체 경로는 이 호스트에서 확인하지 못한다(Mac·SH5).
- 공급 값의 수치 확인(CPU 참조 대조)은 장치가 있는 RS0a2·RS0b 영상 시험에서 한다(RS0a1 시험은 컴파일만 본다).
- 엔진 셰이더 쿠킹(`asset-cook --engine`) 결과는 엔진 타입 셋 항목만 늘어난다.
- 알림: 21.9절 표를 머티리얼 세션에 보낸다(MS3f 선행 해소).

### 21.12 타일 기반 GPU(TBDR) 고려(개정 17)

모바일 GPU(Apple·Mali·Adreno·PowerVR)는 화면을 타일로 나눠 타일 메모리 안에서 그리고 끝에만 메모리에 쓴다. 이미 반영된 것과 빈 곳은 다음과 같다.

- **이미 반영:** 모바일 기본 경로가 Forward+다(결정 RN7 — GBuffer 왕복 대역폭이 없다). Deferred 조명은 tiled compute가 아니라 전체 화면 PS다(7.3절). 같은 attachment를 쓰는 연속 raster pass를 render pass 하나로 합친다(RenderBase RG3). 장치 패스는 attachment마다 load·store·clear를 받는다(GX4 — 쓰지 않을 내용은 버린다). subpass·framebuffer fetch(모바일 deferred 단일 pass, MSAA on-tile resolve)는 GX13로 모바일 경로(RS8)·Android(SH6)와 함께 간다.
- **depth prepass는 경로·프로필 선택이다(결정).** 데스크톱은 늘 켠다(HZB, base pass 깊이 쓰기 없음 — UE `CF_DepthNearOrEqual`, early pass 마스크 머티리얼은 `Equal` — 5.1절·23.5절 개정 31). TBDR GPU는 하드웨어 숨은 면 제거(HSR·FPK)가 있어 prepass가 정점 일만 두 번 하게 되므로, UE 모바일은 기본으로 끈다(`r.Mobile.EarlyZPass` 기본 0 — `Renderer/Private/RendererScene.cpp:157`). Rocks도 모바일 프로필의 Forward+는 기본 prepass 없음으로 둔다. 그때 base pass는 깊이 `GreaterEqual` 쓰기이고, HZB는 base pass 깊이에서 만든다. 마스크 머티리얼만 prepass에 남기는 선택(UE `DDM_MaskedOnly`)도 같은 설정의 값으로 둔다. **RS0a 코드는 prepass 유무를 인자로 받는다**(base pass 깊이 상태·HZB 원천이 그 값을 따른다). 모바일 기본값과 측정은 RS1(Forward+)과 Android 프로필(SH6)에서 정한다.
- **메모리 없는 attachment(요구 RQ24).** 패스 밖으로 내용을 내보내지 않는 attachment(MSAA 색·깊이 중간값, 단일 pass 안의 GBuffer)는 메모리를 잡지 않는다: Vulkan `TRANSIENT_ATTACHMENT` 용도 + `LAZILY_ALLOCATED` 메모리, Metal `MTLStorageModeMemoryless`(UE `TexCreate_Memoryless` — `RHI/Public/RHIDefinitions.h:1116`). D3D·데스크톱에서는 일반 텍스처다. RenderBase GX13와 함께 장치 텍스처 용도 비트로 둔다.
- **대역폭 측정.** 타일 flush·reload 횟수와 대역폭은 실기기에서 잰다(Android 단계 측정 목록에 넣는다).

### 21.13 noise 시스템 텍스처 연결(MPQ-NoiseTexture, 2026-12-11, 개정 196)

RenderBase 11.5절이 만든 noise 시스템 텍스처 둘(`BuiltinTexture::PerlinGradient2D` 128², `PerlinGradient3D` 16³)을 머티리얼 셰이더가 읽게 묶는다. 머티리얼 선행 `MPQ-NoiseTexture`(MaterialSystem 6.13절 — Noise 노드 LUT 함수 SimplexTex·GradientTex·GradientTex3D)를 푼다. UE는 View uniform buffer의 `PerlinNoiseGradientTexture`·`PerlinNoise3DTexture`로 묶는다(`R/SceneRendering.cpp:1279–1295`, `SH/Random.ush:412–419, 460`). 결정은 권장안으로 확정했다.

- **공유 자원 구조체.** `SystemTextureResources`(RendererShaders — 상수 없음): `perlinNoiseGradient`(`ShaderTexture2D` — UE `PerlinNoiseGradientTexture`), `perlinNoise3D`(`ShaderTexture3D` — UE `PerlinNoise3DTexture`)다. `MeshPassParameters`가 멤버 이름 `systemTextures`로 포함한다. HLSL 이름은 `systemTextures_perlinNoiseGradient`·`systemTextures_perlinNoise3D`, 짝 샘플러는 `…Sampler`다. 샘플러 값은 텍스처 desc 기본(결정 R12 — 2D point·wrap, 3D bilinear·wrap, RenderBase 11.5절 3항)이다. 셰이더가 쓰지 않으면 바인딩 layout이 걸러 비용이 없다(RenderBase 9.6절).
  - 버린 대안: `View` slot — 공유 상수 slot은 자원을 담지 못한다(15.2절). 메시 pass만 머티리얼 코드를 돌리므로 메시 pass 구조체가 포함하는 것으로 충분하다.
- **머티리얼 쪽 이름.** `MaterialPassSupply.rsh`가 `MaterialPassPerlinNoiseGradientTexture`·`…Sampler`, `MaterialPassPerlinNoise3DTexture`·`…Sampler`를 정의한다(위 HLSL 이름). LUT 함수 원문(`MaterialNoise.rsh`)과 번역·`MPQ-NoiseTexture` 해제는 머티리얼 세션 몫이다(21.9절 경계 — 렌더러는 이름과 바인딩까지).
- **텍스처 출처.** `RendererGpuDesc::builtinResources`(내장 자원 팩 — 렌더러보다 오래 산다)다. `RendererGpu::Open`이 handle 둘을 예약해 팩 텍스처에 잇는다(`BindTexture` + 아무것도 하지 않는 retire sink — 수명은 팩 주인). `Close`가 handle을 retire한다. 팩이 없거나 준비 전이면 `Open`이 실패한다(`InvalidArgument`·`NotReady`, 영어 이유 — 조용한 대체 없음). 버린 대안: 렌더러가 따로 만든 텍스처(RenderBase 11.5절 1항이 버린 안).
- **바인딩.** 메시 pass 파라미터를 채우는 모든 자리(depth·base·velocity·투명·굴절·decal·그림자 머티리얼·capture)가 그래프마다 한 번 import한 두 텍스처를 넣는다(공용 함수 하나).
- **시험.**
  - EngineTests: `MeshPassParameters` 생성 layout에 두 텍스처와 짝 샘플러가 있다.
  - Sandbox self-test: 팩 없는 `Open`이 실패한다(음성). 장면 하나를 그린 뒤 두 handle이 Ready이고 팩 텍스처와 같은 장치 텍스처를 가리킨다.
  - 셰이더 쪽 값 대조(LUT noise 머티리얼 렌더)는 머티리얼 세션이 LUT를 번역한 뒤 그 시험에 둔다.

**구현 기록(개정 197).**

- `SystemTextureResources`·`MeshPassParameters::systemTextures`(RendererShaderParameters.h), `MaterialPassSupply.rsh` 이름 넷(`MaterialPassPerlinNoiseGradientTexture`·`…Sampler`·`MaterialPassPerlinNoise3DTexture`·`…Sampler`).
- `RendererGpuDesc::builtinResources`. `InstallMaterialContext`가 handle 둘을 예약해 팩 텍스처에 잇는다(retire sink는 아무것도 하지 않는다 — 수명은 팩 주인). `Close`가 handle을 retired로 돌려준다. `SystemTextures()`가 handle을 낸다(시험). `AddScenePasses`가 공용 메시 pass 파라미터에 import한다(모든 메시 pass·decal이 이 구조체를 복사한다).
- 팩을 넘기는 곳: Sandbox `ScreenRenderer`(엔진 렌더 자원의 팩), 머티리얼 장면 self-test 다섯 렌더러(`LoadedContent::builtins`).
- 결과: EngineTests `RendererShaders_MeshPassSystemTextures` 통과, renderer self-test FAIL 0(장치마다 handle이 팩 텍스처를 가리킴, 팩 없는 문맥 설치는 `InvalidArgument` — 음성 Error 로그는 의도), `--engine` 실행 오류 없음.

**접근 선언 정정(개정 204).** 구현(개정 197)은 메시 pass 파라미터에 두 텍스처를 넣기만 하고 pass 접근에 선언하지 않았다. 그래서 `GraphPassContext::Texture`가 null을 돌려주고 장치가 대체 텍스처를 묶었다(머티리얼 세션의 LUT 값 대조가 7개 장치에서 찾음 — 2D 표 흰색 상수, D3D11 debug layer 354 차원 불일치). 장면 G의 handle 일치 검사는 장치 텍스처만 보고 pass 묶기는 보지 않아 놓쳤다.
- 메시 pass 묶음을 만드는 두 곳(`recordDraws`·`recordMaterialDraws` — depth·base·velocity·투명·굴절·그림자·capture)과 decal pass가 두 텍스처를 `SrvGraphics`로 선언한다.
- 선언하지 않은 그래프 자원 멤버를 셰이더가 쓰면 `GraphPassContext::SetParameters`가 원인을 Error로 찍고 `InvalidArgument`로 실패한다(RenderBase 9.6절 개정 80). 같은 종류의 누락이 다시 조용히 지나가지 않는다.
- 시험: EngineTests `RenderGraph_SetParametersRejectsUndeclaredGraphResource`(선언 없음 거부, null 멤버·선언한 멤버 받음), RenderGraph 92·Renderer 127·Ui 804 통과, renderer self-test PASS(선언 누락 Error 없음). 셰이더 쪽 값 확인은 머티리얼 세션의 noise LUT 장면이다.

#### 21.13.1 머티리얼 텍스처 자리의 종류 검사와 기본값(개정 774)

머티리얼 텍스처 자리는 파라미터 구조체 밖에서 따로 묶으므로 `ParameterBatch::Validate`의 차원 검사를 지나지 않는다. 그래서 두 결함이 있었다.

- 텍스처가 없는(null) 자리는 묶지 않았고, 장치가 셰이더의 모양과 상관없이 흰 2D 텍스처로 대신했다. cube·배열·볼륨 자리에는 차원이 다른 SRV가 묶였다.
- 종류가 다른 텍스처를 넘기면 그대로 묶었다. GPU가 형식 예외(TEX FORMAT)를 낼 수 있는 상태다.

**규칙(UE `FUniformExpressionSet::FillUniformBuffer`와 같다).** 텍스처가 없거나 자리의 종류와 맞지 않으면 그 종류의 기본 텍스처를 묶고 그린다.

| 종류 | 기본 텍스처 | UE |
| --- | --- | --- |
| Texture2D·External | `White2D` | `GWhiteTexture` |
| TextureCube | `WhiteCube` | `GWhiteTextureCube` |
| Texture2DArray | `Black2DArray`(0,0,0,0) | `GBlackArrayTexture` |
| TextureCubeArray | `BlackCubeArray`(0,0,0,0) | `GBlackCubeArrayTexture` |
| Texture3D | `Black3D`(0,0,0,0) | `GBlackVolumeTexture` |

- 맞는다는 것은 차원이 같고(`material::MaterialTextureFits`), 표본이 하나이고, SRV가 있고, float 값으로 읽히고, 기본 샘플러가 비교 샘플러가 아니라는 뜻이다. 차원 함수는 MaterialSchema에 두고 WorldIntegration의 실행 중 머티리얼도 같은 함수를 쓴다.
- UE는 종류가 달라도 말없이 바꾼다. Rocks는 까닭을 머티리얼마다 값이나 구조가 바뀔 때 한 번 Error로 남긴다(조용한 대체 금지).
- 기본 텍스처 handle은 noise 시스템 텍스처와 함께 `SystemTextureHandles`에 있다. cube 배열은 장치에 능력이 없으면 null이고, 그 장치에서는 그런 셰이더도 만들 수 없으므로 `Unsupported`다.
- 모든 머티리얼 pass가 `RendererGpu::ImportMaterialTexture` 하나를 지난다: 메시 pass, 그림자, 후처리, light function atlas, 볼륨 구름·안개, heterogeneous volume, Polyte, 광선 히트. primitive마다 바꾼 텍스처(override)도 같다.
- 시험.
  - EngineTests: 종류와 차원의 짝(`MaterialTextureFit_…`), 맞지 않는 텍스처마다의 거절 까닭(`MaterialTextureImport_…`), 내장 팩의 새 텍스처 셋.
  - Sandbox self-test: 새 텍스처 셋의 값 readback, 문맥이 종류마다 기본 텍스처를 이었는가.
