# Renderer 설계 — 33. 텍스처 필터 품질(전역 이방성·공유 샘플러)

[목차로](README.ko.md)

## 33. 텍스처 필터 품질(개정 231)

머티리얼 세션 제안 두 가지를 받아 넣는다(2026-12-12).

1. 전역 최대 이방성 설정(UE `r.MaxAnisotropy`)과 품질 묶음 등급. 이것이 고정값 `CookedTextureDefaultMaxAnisotropy = 4`를 대신한다.
2. 머티리얼 공유 샘플러(`SharedWrapSampler`·`SharedClampSampler`)에 World 텍스처 그룹 필터와 전역 이방성을 적용한다. view mip bias는 셰이더가 이미 넣는다(개정 232 — 아래 33.2절).

### 33.1 UE 5.8 방식

- **전역 이방성.**
  - `r.MaxAnisotropy`의 기본값은 4이고 범위는 1–16이다(`Core/Private/HAL/ConsoleManager.cpp:4360`, ECVF_Scalability).
  - 샘플러 initializer의 MaxAnisotropy가 0이면 RHI가 샘플러를 만들 때 이 값을 쓴다: `ComputeAnisotropyRT`(`RHI/Public/RHIUtilities.h:699–705`). D3D11(`D3D11State.cpp:146`)·D3D12·Vulkan(`VulkanState.cpp:213`)·OpenGL·Metal이 모두 이것을 쓴다. 0보다 크면 그 값을 1–16으로 자른다.
  - 실행 중 값이 바뀌면 `UEngine`이 모든 `UTexture2D::RefreshSamplerStates`를 불러 샘플러를 다시 만든다(`Engine/Private/UnrealEngine.cpp:1213–1235`, 텍스처 쪽은 `FStreamableTextureResource::RefreshSamplerStates` — `StreamableTextureResource.cpp:283`). UE는 `UTexture2D`만 돌고, `r.MipMapLODBias`가 바뀔 때도 다시 만든다.
- **품질 묶음.** `BaseScalability.ini`의 `[TextureQuality@0..Cine]`에서 `r.MaxAnisotropy`는 1·2·4·8·8이다(`:746–790`). 기본 scalability(Epic = 3)에서는 8이다. UE는 시작할 때 scalability를 적용하므로 실제 시작 값이 8이다.
- **공유 샘플러.**
  - `FSharedSamplerState`(`Engine/Private/SceneManagement.cpp:1393–1408`)는 World 그룹 필터, World 그룹 MaxAniso(기본 0 → `r.MaxAnisotropy`), 전역 mip bias(`r.MipMapLODBias`, 기본 0)를 쓴다.
  - 기본 World 그룹은 `MinMagFilter=aniso, MipFilter=point`, 곧 `SF_AnisotropicPoint`다(`BaseDeviceProfiles.ini:190`).
  - view 샘플러 `View.MaterialTextureBilinearWrapedSampler`·`ClampedSampler`(`Renderer/Private/SceneRendering.cpp:1817–1870`)는 같은 필터·이방성에 mip bias = 전역 bias + view `MaterialTextureMipBias`를 넣는다.
  - 번역기는 자동 view mip bias를 쓰는 2D surface 표본만 공유 출처를 view 샘플러로 바꾸고, 그때 셰이더 수동 bias를 끈다(`HLSLMaterialTranslator.cpp:7363–7375`). 나머지 표본(2D 아님·surface 아님·mobile·명시 level)은 bias 없는 `Material.Wrap/Clamp_WorldGroupSettings`를 쓴다. 곧 UE는 주소 모드마다 bias 있는 것과 없는 것 두 공유 샘플러를 둔다.
- **ES의 LOD bias.** OpenGL ES는 샘플러 LOD bias가 없다(`OpenGLDrv/Private/OpenGLES.h:52` `SupportsTextureLODBias` false, `OpenGLState.cpp:313`).
- **AnisotropicPoint의 실제 mip 필터.** UE D3D11·D3D12는 AnisotropicPoint를 선형 mip의 `ANISOTROPIC`으로 만들고, MaxAnisotropy 1이면 `MIN_MAG_MIP_LINEAR`(trilinear)로 만든다(`D3D12State.cpp:263–272`, `D3D11State.cpp:155–163`). UE GL은 AnisotropicLinear로 떨어진다(`OpenGLState.cpp:247–262`). 최근접 mip은 UE Vulkan뿐이다(`VulkanState.cpp:23`).

### 33.2 Rocks 결정(개정 232 — 교차검증 반영)

- **view mip bias는 샘플러에 넣지 않는다.** Rocks 머티리얼 번역은 이미 공유 출처 표본에도 셰이더 수동 bias(`MaterialTextureMipBias` SampleBias, Gradient는 미분 배율)를 넣는다(MaterialSystem 6.10절 편차 — `LowerTextures.cpp:639–674`). 공유 샘플러에 또 넣으면 두 번 적용된다. 또 Rocks는 주소 모드마다 공유 slot이 하나라서, bias를 샘플러에 넣으면 6.10절이 뺀 cube·volume·배열 표본도 bias를 받는다. 그래서 공유 샘플러 bias는 0이다. 셰이더 bias는 ES fragment에서도 되므로 ES 예외가 없다. `SamplerDesc::mipBias`는 쓸 곳(UE `r.MipMapLODBias` 대응)이 생길 때 더한다.
- **샘플러 값(GraphicsTypes `SamplerDesc`).**
  - `maxAnisotropy` 0을 허용한다. 뜻은 "장치 기본 이방성"이다(UE initializer 0과 같다). `IsValidSamplerDesc`는 0–16을 받는다.
  - 풀이 함수 `ResolveSamplerDesc(desc, defaultMaxAnisotropy)`를 GraphicsTypes에 둔다. 이방성 필터가 아니면 `maxAnisotropy`를 1로 바꾼다(0과 1이 같은 backend 객체 — 캐시 중복 없음). 이방성 필터의 0은 기본값으로 바꾼다.
- **장치(Graphics `Device`).**
  - `SetDefaultMaxAnisotropy(uint32)`·`DefaultMaxAnisotropy()`를 둔다. 값은 1–16으로 자르고 장치 한도 `limits.samplerAnisotropy`로 줄인다. 장치 시작 값은 4다(UE `r.MaxAnisotropy` 기본). 값은 장치 전체에 걸린다(UI lane·다른 렌더러도 같은 값을 본다).
  - `CreateTexture`·`CreateTextureView`·`SetSampler`(파라미터 묶음 override 포함)는 backend `SamplerFor`에 넘기기 전에 `ResolveSamplerDesc`를 부른다. backend 샘플러 생성은 `maxAnisotropy` ≥ 1을 assert한다(Metal 포함 — 0이 backend에 닿으면 D3D·GL·Metal은 잘못된 값, Vulkan은 이방성 꺼짐).
  - 텍스처·view 기록은 요청 desc(0 그대로)와 푼 backend 샘플러를 함께 둔다. 캐시 키는 푼 desc다(0과 명시 N이 같은 객체).
  - **재풀이는 즉시.** `SetDefaultMaxAnisotropy`가 장치 잠금 아래에서 요청 desc가 0인 이방성 텍스처·view 기록을 모두 다시 푼다(UE `RefreshSamplerStates` 대응, 텍스처를 다시 만들지 않는다). 기록이 열린 동안 부르면 `Busy`다(계약: 프레임 기록 사이에서 부른다). D3D11·D3D12·Vulkan은 옛 샘플러 객체를 캐시에서 지우지 않으므로 실행 중인 명령 목록은 그대로 유효하다. GL은 텍스처·view마다 샘플러 객체가 있어 그 객체에 `GL_TEXTURE_MAX_ANISOTROPY`를 다시 준다(장치 한도로 자름). Rocks는 텍스처 종류를 가리지 않고 모두 다시 푼다(UE는 `UTexture2D`만 — 더 넓다).
- **설정(Renderer).**
  - CVar `render.max_anisotropy`: int, 1–16, 기본 4(UE)다. 도움말은 "Maximum anisotropy for samplers that use the global value (0 in the cooked sampler)"다.
  - 품질 묶음 `quality.texture`(UE TextureQuality): 등급 0–4가 각각 `render.max_anisotropy` 1·2·4·8·8이다. 기본 등급은 3이다. 그래서 시작 실제 값은 8이다(CVar 기본 4는 묶음 펼침이 덮는다 — UE와 같다). 텍스처 스트리밍 항목(UE `r.Streaming.*`)은 스트리밍 설정이 생길 때 이 묶음에 더한다.
  - 렌더러는 `AddScenePasses`(렌더 lane, 그래프 기록 전)를 시작할 때 값을 읽는다. 장치 값과 다르면 `SetDefaultMaxAnisotropy`를 부른다. 바뀐 값은 그 뒤 기록부터 쓴다.
- **쿠킹 텍스처(RenderBase).** `PrepareCookedTexture`는 `maxAnisotropy` 0을 그대로 장치에 넘긴다. 상수 `CookedTextureDefaultMaxAnisotropy`와 0을 거부하는 `MinAnisotropy` 검사는 지운다. 0이 아닌 값은 지금처럼 16으로 자른다.
- **공유 샘플러(Renderer `SharedSamplerDesc`).**
  - 필터 `AnisotropicPoint`, `maxAnisotropy` 0, 주소 Wrap·Clamp다(bias 0 — 위).
  - 필터는 World 그룹 값이다. 다섯 target profile의 World 그룹이 모두 Aniso·Point라서 상수로 둔다(UE 기본 World 그룹과 같다).
  - **주의(UE와 다름):** Rocks AnisotropicPoint는 최근접 mip이다(사용자 결정 2026-11-18, `DeviceCaps.h:187` — 대응 필터가 없는 D3D11·옛 D3D12는 선형 mip). 등급 0(이방성 1)에서 Rocks D3D12(OPTIONS19)·Vulkan·GL은 bilinear + 최근접 mip이고, UE D3D는 trilinear다.
  - **주의:** 프로젝트가 target profile의 World 그룹 필터를 바꿔도 공유 샘플러는 따르지 않는다. 텍스처 그룹 표가 실행 중에 없기 때문이다. 후속은 19장 열린 항목 RN-TF1이다.
- **UI.** UiRender 샘플러는 명시 1을 그대로 쓴다(2D, 이방성 없음).

### 33.3 나눔

- **AN1 장치.** `IsValidSamplerDesc`(0 허용)·`ResolveSamplerDesc`, `Device::SetDefaultMaxAnisotropy`·`DefaultMaxAnisotropy`, 다섯 backend(D3D11·D3D12·Vulkan·OpenGL, Metal은 풀이 호출·assert만 — 빌드는 Mac에서)의 생성·`SetSampler`·view 풀이와 즉시 재풀이를 넣는다. `ParameterBatch` override도 0을 받는다.
- **AN2 렌더러.** CVar·묶음과 장치 반영, 쿠킹 텍스처 0 유지, 공유 샘플러 AnisotropicPoint·전역 이방성, 공유 샘플러 장면의 CPU 기준을 넣는다.

### 33.4 시험

- **EngineTests.**
  - GraphicsTypes: `IsValidSamplerDesc`가 0과 16은 받고 17은 거부한다(`SamplerTests.cpp`의 0 거부 기대를 바꾼다). `ResolveSamplerDesc`: Trilinear + 0 → 1, AnisotropicPoint + 0 → 기본값, AnisotropicLinear + 6 → 6.
  - Renderer: `SharedSamplerDesc(Wrap)`의 필터·0, 묶음 `quality.texture` 등급마다 `render.max_anisotropy` 값(1·2·4·8·8)과 기본 등급 3 → 8.
  - RenderBase: `PrepareCookedTexture`가 0을 유지하고 20을 16으로 자른다.
- **Sandbox graphics self-test(장치 7개, `limits.samplerAnisotropy` > 1인 장치 — 아니면 건너뜀을 출력하고 기본값이 1로 잘리는지만 단언).**
  - 체커 텍스처(0 mip은 고주파 체커, 다른 mip은 단색)를 바닥처럼 스치는 각의 사각형에 그린다. 텍스처는 기본값 4일 때 샘플러 0(AnisotropicLinear)으로 만든다.
  - (a) 기본값 1과 16의 결과가 ≥ 64 픽셀 다르다. 생성 때 값(4)에 묶였거나 재풀이가 없으면 둘이 같아 실패한다.
  - (b) 기본 16의 결과가 같은 텍스처에 명시 16 샘플러를 `SetSampler`로 준 결과와 byte까지 같다. 기본 1의 결과는 명시 1과 같다.
  - (c) 기본값 1 → 16 → 1에서 가운데(16)가 처음과 ≥ 64 픽셀 다르고, 마지막은 처음과 byte까지 같다.
  - (d) 같은 텍스처의 view(전체 mip view)도 (a)와 같이 바뀐다.
  - (e) 0 desc를 `SetSampler`로 준 결과(기본 16)와 파라미터 묶음 override 0(기본 16)이 명시 16과 같다.
  - (f) 기록이 열린 동안 `SetDefaultMaxAnisotropy`가 `Busy`다.
- **Sandbox renderer self-test.** 공유 샘플러를 쓰는 머티리얼(`M_SharedSampler`·`M_SharedSamplerClamp`·`M_UnlitTexture`·`M_Masked`)의 장면을 확인한다. 각 장면 픽셀의 LOD 범위를 재서 CPU 기준을 AnisotropicPoint(최근접 mip — LOD 반올림)로 맞춘다. LOD가 정수 경계(±0.05) 근처인 픽셀과 스치는 픽셀(이방성 비 > 1.5)은 모호로 둔다. 장치가 대응 필터가 없으면(`anisotropicPointFilter` 거짓) 선형 mip 기준을 쓴다.
- 끝나면 머티리얼 세션에 hash와 "view mip bias는 셰이더 몫이라 샘플러에 넣지 않음"을 알린다.

### 33.5 AN1 구현 기록(개정 233)

- **오류 코드.** 기록이 열린 동안의 `SetDefaultMaxAnisotropy`는 `Busy`다. Rocks `ErrorCode`에는 `InvalidState`가 없고, 같은 계약(기록 중 호출 거부)인 `Device::ReleaseOwnership`이 `Busy`를 쓴다. 33.2절·33.4절의 표기를 이것으로 바꿨다.
- **GraphicsTypes.** `MinMaxAnisotropy`(1)·`MaxMaxAnisotropy`(16)·`DefaultDeviceMaxAnisotropy`(4), `ClampDeviceMaxAnisotropy(value, deviceLimit)`, `ResolveSamplerDesc`, `UsesDefaultMaxAnisotropy`(이방성 필터 ∧ 0 — 다시 풀 샘플러)를 둔다.
- **D3D11·D3D12·Vulkan·Metal.**
  - 텍스처 기록에 요청 desc(`requestedSampler`)를 둔다. view는 원 텍스처의 요청 desc를 이어받는다.
  - `SamplerFor`는 푼 desc로 캐시를 찾고 `maxAnisotropy` ≥ 1을 assert한다.
  - `SetDefaultMaxAnisotropy`는 `gate_` 잠금 아래에서 모든 기록을 다시 푼다. 캐시가 가득 차 다시 풀지 못한 기록 수는 Warning("... textures keep their previous sampler because the sampler cache is full")으로 남기고 `CapacityExceeded`를 돌려준다. 그 기록은 앞 샘플러를 그대로 쓴다.
- **OpenGL ES.** 텍스처·view·`SetSampler` 캐시 칸마다 샘플러 객체가 있다. 그래서 요청 desc가 0인 객체만 `GL_TEXTURE_MAX_ANISOTROPY`를 다시 준다(최근접으로 만든 객체 — `samplerFilterable` 거짓 — 는 건너뛴다). 장치에 `EXT_texture_filter_anisotropic`이 없으면 한도가 1이라 값은 늘 1이다.
- **시험(EngineTests).**
  - `Sampler_ResolveSubstitutesDefaultAnisotropy`는 풀이 표와 `ClampDeviceMaxAnisotropy` 경계를 본다.
  - `RenderBase_ParameterBatchAppliesValidatedValues`에서 override `{AnisotropicLinear, 0}`을 받아 장치 `SetSampler`로 넘긴다. 33.4절 (e)의 "묶음 override 0"은 이 단위 시험과 Sandbox의 `SetSampler` 0 대조를 합쳐 확인한다. 묶음은 desc를 바꾸지 않고 장치 `SetSampler`에 넘기기 때문이다.
  - 0을 잘못된 desc의 예로 쓰던 두 시험(`ParameterBatchRejectsNullAndKindMismatch`·`ParameterBatchSetsGeneratedParameters`)은 17(`MaxMaxAnisotropy + 1`)로 바꿨다.
- **시험(Sandbox `--self-test`, `AnisotropySelfTest.cpp`·`Texture.rsf GrazingPS`).**
  - 32×32 대상에 u는 pixel당 1/32, v는 1/2인 바닥을 그린다. 이방성 비가 16이다. 256 텍스처(9 mip)에서 기본 1은 mip 7을, 16은 mip 3을 읽는다.
  - 결과(2026-12-12): D3D12·D3D12 WARP·D3D11·D3D11 WARP·OpenGL ES·OpenGL ES on GL core·Vulkan·Vulkan software(lavapipe) 모두 한도 16이고, 기본 1과 16이 1024 pixel 모두 다르며 (a)–(f) 실패 0이다. Metal은 Mac 빌드 대기다.
  - `--texture-self-test`(쿠킹 텍스처 장면만)는 Sandbox 셰이더 집합이 없어 이 검사를 돌리지 않는다.
