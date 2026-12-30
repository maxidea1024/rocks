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
  - 품질 묶음 `quality.texture`(UE TextureQuality): 등급 0–4가 각각 `render.max_anisotropy` 1·2·4·8·8이다. 기본 등급은 3이다. 그래서 시작 실제 값은 8이다(CVar 기본 4는 묶음 펼침이 덮는다 — UE와 같다). 이 묶음은 텍스처 스트리밍의 풀 크기와 `boost`도 정한다(UE `r.Streaming.*` — TextureStreaming 5.7.5절).
  - host가 game lane에서 값을 읽어 렌더 packet으로 넘기고(`MaxAnisotropySetting()`), 렌더 lane이 `RendererLaneScenes::SetMaxAnisotropy`로 렌더러에 준다. 렌더 lane은 CVar snapshot이 없어 직접 읽지 못한다(개정 235 — 33.7절). 렌더러는 `AddScenePasses`(그래프 기록 전)를 시작할 때 장치 값과 다르면 `SetDefaultMaxAnisotropy`를 부른다. 바뀐 값은 그 뒤 기록부터 쓴다.
- **쿠킹 텍스처(RenderBase).** `PrepareCookedTexture`는 `maxAnisotropy` 0을 그대로 장치에 넘긴다. 상수 `CookedTextureDefaultMaxAnisotropy`와 0을 거부하는 `MinAnisotropy` 검사는 지운다. 0이 아닌 값은 지금처럼 16으로 자른다.
- **공유 샘플러(Renderer `MaterialSharedSamplerDesc`).**
  - 필터 `AnisotropicPoint`, `maxAnisotropy` 0, 주소 Wrap·Clamp다(bias 0 — 위).
  - 필터는 World 그룹 값이다. 다섯 target profile의 World 그룹이 모두 Aniso·Point라서 상수로 둔다(UE 기본 World 그룹과 같다).
  - **주의(드라이버 구현 정의):** Vulkan·OpenGL ES의 이방성 표본은 구현 정의라 드라이버가 최근접 mip을 지키지 않을 수 있다(33.8절 — NVIDIA Vulkan은 선형 mip과 같았다). UE도 같은 샘플러를 만든다.
  - **주의(UE와 다름):** Rocks AnisotropicPoint는 최근접 mip이다(사용자 결정 2026-11-18, `DeviceCaps.h:187` — 대응 필터가 없는 D3D11·옛 D3D12는 선형 mip). 등급 0(이방성 1)에서 Rocks D3D12(OPTIONS19)·Vulkan·GL은 bilinear + 최근접 mip이고, UE D3D는 trilinear다.
  - **주의:** 프로젝트가 target profile의 World 그룹 필터를 바꿔도 공유 샘플러는 따르지 않는다. 텍스처 그룹 표가 실행 중에 없기 때문이다. 후속은 19장 열린 항목 RN-TF1이다.
- **UI.** UiRender 샘플러는 명시 1을 그대로 쓴다(2D, 이방성 없음).

### 33.3 나눔

- **AN1 장치.** `IsValidSamplerDesc`(0 허용)·`ResolveSamplerDesc`, `Device::SetDefaultMaxAnisotropy`·`DefaultMaxAnisotropy`, 다섯 backend(D3D11·D3D12·Vulkan·OpenGL, Metal은 풀이 호출·assert만 — 빌드는 Mac에서)의 생성·`SetSampler`·view 풀이와 즉시 재풀이를 넣는다. `ParameterBatch` override도 0을 받는다.
- **AN2 렌더러.** CVar·묶음과 장치 반영, 쿠킹 텍스처 0 유지, 공유 샘플러 AnisotropicPoint·전역 이방성, 공유 샘플러 장면의 CPU 기준을 넣는다.

### 33.4 시험

- **EngineTests.**
  - GraphicsTypes: `IsValidSamplerDesc`가 0과 16은 받고 17은 거부한다(`SamplerTests.cpp`의 0 거부 기대를 바꾼다). `ResolveSamplerDesc`: Trilinear + 0 → 1, AnisotropicPoint + 0 → 기본값, AnisotropicLinear + 6 → 6.
  - Renderer: `MaterialSharedSamplerDesc(Wrap)`의 필터·0, 묶음 `quality.texture` 등급마다 `render.max_anisotropy` 값(1·2·4·8·8)과 기본 등급 3 → 8.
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

### 33.6 AN1 리뷰 반영(개정 234)

- **재풀이는 원자적이다.** D3D11·D3D12·Vulkan·Metal `SetDefaultMaxAnisotropy`는 먼저 새 값으로 0 기록마다 `SamplerFor`를 부른다(1단계). 하나라도 실패하면 값을 앞 값으로 되돌리고 그 오류를 돌려준다. 이때 어느 기록도 바뀌지 않는다. 모두 성공했을 때만 기록의 샘플러를 바꾼다(2단계). 33.5절의 "일부 기록은 앞 샘플러를 쓰고 Warning + `CapacityExceeded`"는 이것으로 바뀐다. 실패 때 값·샘플러가 모두 그대로라는 것이 `Device.h` 계약이다.
- **소유 thread.** 네 backend가 `ownership_.Check()`로 장치 소유 thread가 아니면 그 오류를 돌려준다(GL은 앞부터 그랬다).
- **장치 한도로 자른 값으로 비교·풀이.** 같은 값 비교와 `ResolveSamplerDesc`에 넘기는 기본값은 `ClampDeviceMaxAnisotropy(value, limits.samplerAnisotropy)`다(GL 포함). 그래서 시작 값 4가 한도 1인 장치에서도 1로 풀린다.
- **`RecordingDevice`(RenderBase 시험).** 기록이 열린 동안 `Busy`이고, `SetSampler`로 받은 desc를 `SamplerDescAt(stage, slot)`으로 돌려준다. `ParameterBatchTests`는 override `{AnisotropicLinear, 0}`이 desc 그대로 넘어가는지와 기록 중 `Busy`·값 유지를 본다.
- **Sandbox.** (g) 0 desc를 기본 1에서 그린 결과가 명시 1과 byte까지 같다. 한도 1 장치에서 건너뛸 때도 앞 기본값을 되돌린다.

### 33.7 AN2 구현 기록(개정 235)

- **설정.**
  - `render.max_anisotropy`(int, 1–16, 기본 4)와 `quality.texture`(등급 0–4 → 1·2·4·8·8, 기본 등급 3, 스트리밍 항목은 TextureStreaming 5.7.5절)를 `RendererSettings.cpp`에 둔다. 상수는 `TextureQualityLevels`·`DefaultTextureQualityLevel`이다.
  - **lane 경로.** 렌더 lane에서 CVar를 읽으면 Fatal이다("read on a thread without a snapshot binding"). 처음 구현은 렌더러가 직접 읽어 engine host 장면이 이것으로 멈췄다. 그래서 subsurface 표본 채널과 같은 길로 바꿨다. host(`ScreenHost`)가 game lane에서 `MaxAnisotropySetting()`을 읽어 packet `maxAnisotropy`에 담는다. 렌더 lane(`ScreenRenderer`)이 `RendererLaneScenes::SetMaxAnisotropy`를 부르고, 이것이 `Renderer::SetMaxAnisotropy`에 넘긴다.
  - `RendererGpu::ApplyMaxAnisotropy`는 `AddScenePasses` 처음(깊이 준비 전)에 장치 값을 맞춘다. 렌더러 시작 값은 0(주지 않음)이고, 0이면 장치를 건드리지 않는다(개정 236). 한도로 자른 값이 장치 값과 같으면 아무것도 하지 않는다. `Busy`(다른 lane이 기록 중)면 다음 프레임에 다시 부르고, 경고는 내지 않는다. 다른 오류는 그 값을 거부된 값으로 적고 Warning을 한 번 남긴다("render.max_anisotropy {Value} was not applied to the device: {Error}; ..."). 값이 바뀌기 전에는 다시 부르지 않는다.
- **쿠킹 텍스처.** `PrepareCookedTexture`가 0을 그대로 넘기고 16보다 큰 값은 `MaxMaxAnisotropy`로 자른다. `CookedTextureDefaultMaxAnisotropy`와 0 거부를 지웠다. 비교 샘플러와 잘못된 desc는 `IsValidSamplerDesc`로 거부한다(`InvalidSampler`).
- **공유 샘플러.** `MaterialSharedSamplerDesc(address)`는 공개 함수다(Renderer `RendererSettings.h`). `RendererMaterialDraw`의 private `SharedSamplerDesc`를 이것으로 바꿨다. UiRender는 명시 1을 그대로 쓴다(주석만 더함).
- **시험(EngineTests).** `RendererSettings_TextureQualityGroupSetsMaxAnisotropy`는 기본 8, 등급 1·2·4·8·8, 직접 16이 등급 0보다 우선, 17·0 거부를 본다. `RendererSettings_MaterialSharedSamplerUsesWorldGroupFilter`가 있다. `CookedTexture`는 0 유지와 20·64 → 16을 본다.
- **시험(Sandbox `--renderer-self-test`).**
  - `MaterialSceneSelfTest`의 CPU 기준이 텍스처 표본 픽셀마다 이웃 차분으로 LOD(등방·이방)를 재서 최근접 mip을 고른다. 경계(±0.05)와 이방성 비 1.5 초과 픽셀은 모호로 둔다.
  - 장면을 그리기 전에 `SetMaxAnisotropy(8)`을 주고, 장면 pass 뒤 장치 값이 `Clamp(8, 한도)`인지 단언한다. 닫을 때 앞 값을 되돌린다.
  - 결과(2026-12-12): 모든 장면이 "LOD -2.26 to -0.26, 0 of 5415 sampled pixels ambiguous"다. 시험 텍스처 `T_MaterialChecker`는 NoMipmaps(16×16)이고 확대되어 그려진다. 그래서 이 장면들에서는 최근접 mip과 선형 mip이 같은 mip 0을 읽는다. AnisotropicPoint의 최근접 mip은 장치 수준 `AnisotropySelfTest` (h)가 확인한다(개정 236).
  - 장치 8개 중 7개가 통과한다. Vulkan software(lavapipe)는 noise LUT 장면 GradientTex3D만 틀린다(최대 오차 1.35, 65536 중 59096). 같은 장치에서 SimplexTex·GradientTex(2D)는 맞는다. 3D noise 텍스처는 자체 Bilinear·이방성 1 샘플러라 AN 경로를 지나지 않는다. 원인은 33.8절이다(AN과 무관).
- **`--self-test`(lavapipe 포함).** Graphics self-test 실패 0, engine host world screen·showcase 캡처 통과다.

### 33.8 AN2 리뷰 반영과 lavapipe noise 원인(개정 236)

- **렌더러 시작 값 0.** `Renderer::maxAnisotropy_`의 시작 값은 0(주지 않음)이다. 0이면 `ApplyMaxAnisotropy`가 장치를 건드리지 않는다. 처음 구현은 시작 값이 4라서 설정을 넘기지 않는 렌더러(RendererSelfTest·LightGridSelfTest·앞으로의 Strata 뷰포트)가 매 프레임 장치 전역 값을 4로 되돌렸다. 한 장치에 값이 다른 렌더러가 둘이면 서로 덮어써 프레임마다 모든 텍스처 기록을 다시 풀었다. 이제 설정을 넘기는 호스트만 장치 값을 정한다.
- **거부 값 기억.** Busy가 아닌 실패(캐시 가득 참, 소유 thread 아님)는 값이 바뀔 때까지 다시 시도하지 않는다. 렌더 lane이 장치 소유자라는 계약 아래에서 이 실패들은 영구적이고, Warning이 한 번 남는다.
- **AnisotropicPoint GPU 시험((h), `AnisotropySelfTest`).** 192 텍스처(8 mip)를 이방성 비 16으로 스치게 그리면 LOD가 log2(96 / 16) = 2.58이다. AnisotropicPoint 0 desc는 기본 16에서 명시 16과 byte까지 같다. D3D12(OPTIONS19)는 AnisotropicLinear와 ≥ 64 pixel 다르고, 대응 필터가 없는 장치(D3D11·D3D11 WARP)는 AnisotropicLinear로 만들어 byte까지 같다. 결과(2026-12-12): D3D12·WARP·OpenGL ES·ES on GL core·lavapipe는 1024 pixel 모두 다르다. NVIDIA Vulkan은 0이다. **주의(UE와 같은 한계):** Vulkan·GL 이방성 표본은 구현 정의라 드라이버가 `mipmapMode NEAREST`를 무시할 수 있다. UE Vulkan도 같은 샘플러를 만든다. 그래서 이 두 backend는 차이 수만 출력한다.
- **lavapipe GradientTex3D.**
  - 원인은 llvmpipe AoS 표본 경로다. 이 경로는 RGBA8 필터 결과를 8 bit로 돌려준다. UE `FastGradientPerlinNoise3D_TEX` 식 `dot(xyz, n) - d`는 n(×255/127)과 d(×255)를 되돌리므로 8 bit 반올림을 최대 15배 키운다. 그래서 최대 오차가 1.35가 된다.
  - `GALLIVM_PERF=no_aos_sampling`으로 돌리면 최대 오차가 0.00247이고 renderer self-test 8장치가 모두 통과한다(2026-12-12). Rocks 결함이 아니다.
  - **주의(UE와 같은 한계):** 필터 결과 정밀도가 8 bit인 장치에서는 UE와 Rocks 모두 이 noise가 거칠다. 고치지 않는다.
  - lavapipe 검증 환경은 `GALLIVM_PERF=no_aos_sampling`을 둔다(RenderBase 4장). 시험은 이 채널이 어긋나면 이 설정을 알려 준다.
