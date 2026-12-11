# Renderer 설계 — 33. 텍스처 필터 품질(전역 이방성·공유 샘플러)

[목차로](README.ko.md)

## 33. 텍스처 필터 품질(개정 231)

머티리얼 세션 제안 두 가지를 받아 넣는다(2026-12-12).

1. 전역 최대 이방성 설정(UE `r.MaxAnisotropy`)과 품질 묶음 등급. 이것이 고정값 `CookedTextureDefaultMaxAnisotropy = 4`를 대신한다.
2. 머티리얼 공유 샘플러(`SharedWrapSampler`·`SharedClampSampler`)에 World 텍스처 그룹 필터, 전역 이방성, view mip bias를 적용한다.

### 33.1 UE 5.8 방식

- **전역 이방성.**
  - `r.MaxAnisotropy`의 기본값은 4이고 범위는 1–16이다(`Core/Private/HAL/ConsoleManager.cpp:4360`, ECVF_Scalability).
  - 샘플러 initializer의 MaxAnisotropy가 0이면 RHI가 샘플러를 만들 때 이 값을 쓴다: `ComputeAnisotropyRT`(`RHI/Public/RHIUtilities.h:699–705`, D3D12·OpenGL·Metal 공통). 0보다 크면 그 값을 1–16으로 자른다.
  - 실행 중 값이 바뀌면 `UEngine`이 모든 `UTexture2D::RefreshSamplerStates`를 불러 샘플러를 다시 만든다(`Engine/Private/UnrealEngine.cpp:1213–1235`).
- **품질 묶음.** `BaseScalability.ini`의 `[TextureQuality@0..Cine]`에서 `r.MaxAnisotropy`는 1·2·4·8·8이다(`:746–790`). 기본 scalability(Epic = 3)에서는 8이다.
- **공유 샘플러.**
  - `FSharedSamplerState`(`Engine/Private/SceneManagement.cpp:1393–1408`)는 World 그룹 필터, World 그룹 MaxAniso(기본 0 → `r.MaxAnisotropy`), 전역 mip bias(`r.MipMapLODBias`, 기본 0)를 쓴다.
  - 기본 World 그룹은 `MinMagFilter=aniso, MipFilter=point`, 곧 `SF_AnisotropicPoint`다(`BaseDeviceProfiles.ini:190`).
  - view 샘플러 `View.MaterialTextureBilinearWrapedSampler`·`ClampedSampler`(`Renderer/Private/SceneRendering.cpp:1817–1870`)는 같은 필터·이방성에 mip bias = 전역 bias + view `MaterialTextureMipBias`(시간 업스케일 bias)를 넣는다. bias가 전역 값과 같으면 공유 샘플러를 그대로 쓰고, 아니면 view state 캐시에 만든다.
  - 머티리얼 번역기는 자동 view mip bias를 쓰는 공유 샘플러를 view 샘플러로 바꾼다(`HLSLMaterialTranslator.cpp:7372–7375`).
- **ES의 LOD bias.** OpenGL ES는 샘플러 LOD bias를 지원하지 않아 UE는 bias를 무시한다(`OpenGLES.h:52` `SupportsTextureLODBias` false, `OpenGLState.cpp:313`). desktop GL은 지원한다.

### 33.2 Rocks 결정

- **샘플러 값(GraphicsTypes `SamplerDesc`).**
  - `maxAnisotropy` 0을 허용한다. 뜻은 "장치 기본 이방성"이다(UE initializer 0과 같다). `IsValidSamplerDesc`는 0–16을 받는다.
  - `mipBias`(float, 기본 0, 범위 −15–15 — UE `GetGlobalMipMapLODBias` clamp)를 더한다. 같음 비교와 장치 desc 캐시 키에 들어간다.
- **장치(Graphics `Device`).**
  - `SetDefaultMaxAnisotropy(uint32)`·`DefaultMaxAnisotropy()`를 둔다. 값은 1–16으로 자르고 장치 한계로 줄인다. 기본은 4다(UE `r.MaxAnisotropy` 기본).
  - desc 캐시는 0을 그때의 기본값으로 바꾼 desc로 backend 객체를 찾는다.
  - 텍스처 기본 샘플러(`TextureDesc::sampler`)가 0이면 장치는 원래 desc를 기록에 둔다. 기본값이 바뀐 뒤 처음 묶을 때 다시 푼다(세대 번호 비교 — UE `RefreshSamplerStates` 대응, 텍스처는 다시 만들지 않는다).
  - `DeviceFeatures::samplerMipBias`: D3D11·D3D12·Vulkan·desktop GL은 참, OpenGL ES 문맥은 거짓이다. 거짓인 장치에 `mipBias` ≠ 0을 주면 `SetSampler`·`CreateTexture`가 `Unsupported`다(조용히 무시하지 않는다). 무시할지는 쓰는 쪽이 정한다.
- **설정(Renderer).**
  - CVar `render.max_anisotropy`: int, 1–16, 기본 4(UE)다. 도움말은 "Maximum anisotropy for samplers that use the global value (0 in the cooked sampler)"다.
  - 품질 묶음 `quality.texture`(UE TextureQuality): 등급 0–4가 각각 `render.max_anisotropy` 1·2·4·8·8이다. 기본 등급은 3(UE 기본 Epic — 8)이다. 텍스처 스트리밍 항목(UE `r.Streaming.*`)은 스트리밍 설정이 생길 때 이 묶음에 더한다.
  - 렌더러는 `AddScenePasses`(렌더 lane)를 시작할 때 값을 읽는다. 장치 값과 다르면 `SetDefaultMaxAnisotropy`를 부른다.
- **쿠킹 텍스처(RenderBase).** `PrepareCookedTexture`는 `maxAnisotropy` 0을 그대로 장치에 넘긴다. 상수 `CookedTextureDefaultMaxAnisotropy`는 지운다. 0이 아닌 값은 지금처럼 1–16으로 자른다(UE와 같다).
- **공유 샘플러(Renderer `SharedSamplerDesc`).**
  - 필터는 `AnisotropicPoint`, `maxAnisotropy`는 0, 주소는 Wrap·Clamp, `mipBias`는 view `materialTextureMipBias`다.
  - 필터는 World 그룹 값이다. 다섯 target profile의 World 그룹이 모두 Aniso·Point라서 상수로 둔다(UE 기본 World 그룹과 같다).
  - **주의:** 프로젝트가 target profile의 World 그룹 필터를 바꿔도 공유 샘플러는 따르지 않는다. 텍스처 그룹 표가 실행 중에 없기 때문이다. 쿠킹이 World 그룹 샘플러를 실행 데이터로 내보내는 것은 후속이다(19장 열린 항목 RN-TF1).
  - Rocks에는 `r.MipMapLODBias`가 없어 전역 bias는 0이다.
- **ES의 view mip bias.** `samplerMipBias`가 거짓인 장치(OpenGL ES)는 공유 샘플러 bias를 0으로 둔다(UE ES와 같은 결과). 그 view의 bias가 0이 아닐 때 렌더러가 Info 로그를 한 번 낸다: "View material texture mip bias {Bias} is not applied: the device has no sampler LOD bias (OpenGL ES, same as UE)".
- **UI.** UiRender 샘플러는 명시 1을 그대로 쓴다(2D, 이방성 없음).

### 33.3 나눔

- **AN1 장치.** `SamplerDesc`(0·`mipBias`), `IsValidSamplerDesc`, `Device::SetDefaultMaxAnisotropy`·`DefaultMaxAnisotropy`, `DeviceFeatures::samplerMipBias`를 넣는다. 네 backend(D3D11·D3D12·Vulkan·OpenGL)의 desc 캐시 풀이와 텍스처 기본 샘플러 세대 재풀이를 넣는다. Metal은 SH5다(backend 순서 결정).
- **AN2 렌더러.** CVar·묶음과 장치 반영, 쿠킹 텍스처 0 유지, 공유 샘플러의 World 필터·전역 이방성·view mip bias, ES 로그를 넣는다.

### 33.4 시험

- **EngineTests.**
  - GraphicsTypes: `IsValidSamplerDesc`가 0과 16은 받고 17은 거부한다. `mipBias`는 ±15를 받고 ±15.01·NaN은 거부한다. 같음 비교에 `mipBias`가 들어간다.
  - Renderer:
    - `SharedSamplerDesc(Wrap, −1.25)`의 필터·0·bias를 본다.
    - 묶음 `quality.texture` 등급마다 `render.max_anisotropy` 값(1·2·4·8·8)과 기본 등급 3 → 8을 본다.
    - 쿠킹 텍스처 준비가 0을 유지하는지 본다(`PrepareCookedTexture` 단위 시험).
- **Sandbox graphics self-test(장치 7개).**
  - 체커 텍스처(mip마다 다른 단색, 0 mip은 고주파 체커)를 바닥처럼 스치는 각의 사각형에 그린다.
  - (a) 기본 샘플러 0으로 만든 텍스처를 기본값 1과 16에서 그린 결과가 ≥ 64 픽셀 다르다(이방성이 실제로 바뀜).
  - (b) 기본 16의 결과가 명시 16 샘플러를 준 결과와 byte까지 같다.
  - (c) 기본값을 1 → 16 → 1로 돌리면 처음과 byte까지 같다(재풀이).
  - (d) `mipBias` +1(1:1 화면, `Bilinear`)이 mip 1 색을 낸다(`samplerMipBias` 참인 장치). 거짓인 장치는 `SetSampler`가 `Unsupported`다.
- **Sandbox renderer self-test.**
  - 공유 샘플러를 쓰는 기존 장면(D 등)의 CPU 기준을 AnisotropicPoint로 맞춘다. 정면(1:1)·mip 0 픽셀은 이방성과 무관해 기준이 같다. 스치는 픽셀은 모호로 둔다.
  - 시간 업스케일 view(화면 비율 50%)에서 공유 샘플러 머티리얼이 bias 판(view bias를 0으로 둔 경로)과 ≥ 64 픽셀 다르다(`samplerMipBias` 참인 장치). ES에서는 Info 로그가 한 번이다.
- 끝나면 머티리얼 세션에 hash를 알린다.
