# 에셋

[Render target 텍스처 설계](README.ko.md)의 일부.

## 4. 에셋

### 4.1 필드

UE 열은 2D 클래스와의 대응이다. 배열, cube, volume도 같은 필드를 쓴다. UE의 `bHDR`과 초록 clear 색은 따르지 않는다(가져올 때 `bHDR`은 RGBA16Float이나 RGBA8로 바꾼다).

| Rocks | UE | 기본값 | 설명 |
| --- | --- | --- | --- |
| `sizeX`, `sizeY` | 같음 | 1, 1 | 2D, 배열, cube는 1–16384, volume은 1–2048. cube는 `sizeX`만 있다 |
| `slices`(배열), `sizeZ`(volume) | 같음 | 1 | 1–2048 |
| `targetFormat` | `RenderTargetFormat` | RGBA16f | `RenderTargetTextureFormat`: UE 열한 가지와 `R32Sint`, `R32Uint` |
| `clearColor` | `ClearColor` | (0, 0, 0, 1) | 만들 때와 크기를 바꾼 뒤에 칠하는 색. 선형 값이고, sRGB 형식이면 장치가 인코딩한다 |
| `addressX`, `addressY` | 같음 | Wrap | 2D와 배열만. volume과 cube는 Clamp다 |
| `supportsStorage` | `bSupportsUAV` | 거짓 | compute가 쓸 수 있다 |
| `autoGenerateMips` | `bAutoGenerateMips` | 거짓 | 쓰기가 끝날 때마다 mip을 다시 만든다. 모든 차원에서 된다 |
| `mipsFilter` | `MipsSamplerFilter` | Default | 5.4절 |

- 필터는 기반 `Texture`의 것을 쓴다. 텍스처 묶음의 기본값은 `RenderTarget`, `neverStream`은 참이다. `srgb`는 고르지 않고 `targetFormat`에서 정한다. 머티리얼의 샘플러 종류가 이 값을 보므로 저장과 쿠킹이 맞춰 둔다.
- UE처럼 원본, 압축, 보정, 합성 묶음은 화면에 보이지 않는다.
- `OverrideFormat`과 `bForceLinearGamma`는 두지 않는다. 형식 목록 밖의 형식이 필요하면 목록에 더한다.
- `MipsAddressU`, `MipsAddressV`는 두지 않는다. UE는 대상 texel의 중심에서 읽으므로 크기가 줄 때 샘플이 그림 밖으로 나가지 않고, 어느 주소를 골라도 값이 같다(`ComputeGenerateMips.usf` 26).
- UE의 `TargetGamma`는 두지 않는다. UE에서는 이 render target에 장면을 그릴 때 tonemapper의 출력 감마가 된다(`PostProcessTonemap.cpp` 280). scene capture의 출력 감마는 CM9에서 정한다.
- 정수 형식의 `clearColor`는 성분을 0 쪽으로 자르고 형식의 범위로 제한한 값이다. NaN은 0이다.

### 4.2 픽셀 형식

| `RenderTargetTextureFormat` | `PixelFormat` | GLES의 storage | 원자 연산 |
| --- | --- | --- | --- |
| R32Sint, R32Uint | 이름이 같은 형식 | 된다 | 네 백엔드 모두 된다 |
| RGBA8, RGBA16Float, R32Float, RGBA32Float | 이름이 같은 형식(RGBA8은 Unorm) | 된다 | 쓰지 않는다 |
| R8, RG8, RGB10A2, R16Float, RG16Float, RG32Float | 이름이 같은 형식(앞 셋은 Unorm) | 안 된다 | 쓰지 않는다 |
| RGBA8Srgb | `RGBA8UnormSrgb` | 어느 백엔드에서도 안 된다 | 쓰지 않는다 |

- 필요한 능력은 `RequiredPixelFormatCaps`가 desc에서 정한다: `RenderTarget`과 `Sampled`에, 설정에 따라 `StorageWrite`, `Mipmaps`, volume의 `Texture3D`, cube의 `TextureCube`가 더해진다. 크기는 `CheckTextureLimits`가 장치 한계와 견준다. 둘 가운데 하나라도 안 되면 RTD6이다.
- 정수 형식에 `supportsStorage`를 켜면 `StorageAtomic`도 본다(이미 있는 능력 비트다). UE Niagara의 정수 포트가 AtomicAdd, AtomicMin, AtomicMax, AtomicCompareAndExchange를 쓴다.
- sRGB 형식은 storage로 쓸 수 없다. 두 설정을 함께 고르면 쿠킹과 만들기가 오류를 낸다.
- 32 bit float의 bilinear 필터를 못 하는 GLES 장치(`GL_OES_texture_float_linear` 없음)는 장치 계층이 이미 가장 가까운 점으로 바꾼다. 캐시가 에셋마다 한 번 Warning을 남긴다.
- 블렌드하며 그리는 pass(7장)는 `Blendable`도 본다. GLES의 32 bit float는 `GL_EXT_float_blend`가 있어야 한다.
- GLES의 형식 테이블은 float 형식의 렌더 타깃을 확장 없이 된다고 적는다. 맞다: ES 3.2가 `EXT_color_buffer_float`를 core로 넣었고, Rocks는 ES 3.2보다 낮은 context를 받지 않는다(`EglPlatform.cpp`).

### 4.3 쿠킹과 만들기

- 쿠킹 결과는 필드와, 대상 프로필로 푼 샘플러(필터, 비등방 수, 주소)다. 필터의 `Default`는 텍스처 묶음의 설정이고 그 설정은 쿠킹에만 있기 때문이다. 샘플러는 `platformData.sampler`에 담고, `platformData`의 나머지는 비운다(픽셀 형식 0, mip 0). 원본은 없다.
- 텍스처 빌드 단계(압축, mip, 원본 검사)는 이 타입을 건너뛰고 샘플러만 푼다. 원본이 없다는 오류를 내지 않는다.
- 값 검사 `CheckRenderTargetDesc`를 쿠킹과 실행 중 만들기가 함께 쓴다. 크기 범위, sRGB와 storage의 조합, 정수 형식과 자동 mip의 조합(만들 수 없다)을 본다. 쿠킹 진단은 `InvalidSetting`이고 `detail`이 `RenderTargetTextureIssue`의 번호다.
- 편집하면 정리 hook(`NormalizeRenderTargetSettings`)이 크기와 층을 범위 안으로 자르고 `srgb`를 형식에 맞춘다. 함께 쓸 수 없는 조합은 고치지 않고 저장도 막지 않는다. 텍스처의 다른 설정과 같은 방식이다.
- 만드는 길은 셋이다: 명령 `asset-new RenderTargetTexture2D /Game/…`, Strata의 새 에셋 메뉴(Texture 묶음. 2D는 바로, 나머지 셋은 "Render Target" 제목 아래), 다른 에셋 편집기의 새로 만들기. 메뉴에서 만든 크기는 2D, 배열(층 하나), cube가 한 변 256, volume이 64다(UE `EditorFactories.cpp`의 render target factory 넷과 같다).
- 가로나 세로가 2048을 넘으면 텍스처 편집기의 세부가 메모리 크기를 경고 줄로 보인다. UE처럼 창을 띄워 묻지 않는다. 저장하기 전의 편집 값으로 셈하고, 값이 바뀌면 글도 따라간다(`RenderTargetMemoryRow`).

### 4.4 타입이나 원본을 보는 코드

텍스처 타입을 이름으로 가리거나 원본을 읽는 곳은 새 타입을 모른다. 단계마다 함께 고친다.

| 곳 | 지금 | 고친 뒤 | 단계 |
| --- | --- | --- | --- |
| `TextureTools`: `TextureCook`, `TextureBuildPrepare`, `TextureSettingsNormalize`, `TextureSettingsCheck`, `TextureSourceRebuild` | 모르는 타입은 TypeMismatch, 빈 원본은 InvalidSource | 4.3절대로 샘플러만 푼다 | RT1 |
| `MaterialCook`: `MaterialTextureKindOf` | 다섯 클래스만 받는다 | 차원이 같은 종류로 받는다. 정수 형식은 "머티리얼이 샘플링할 수 없다"는 쿠킹 오류다 | RT2 |
| `MaterialCook`: `ReadMaterialTextureFacts` | 종류를 보고 `Texture2D` 등으로 `static_cast`한다 | 타입을 확인한 뒤 render target은 자기 필드에서 읽는다. 앞 줄만 고치면 잘못된 cast가 된다 | RT2 |
| `MaterialCook`: `MaterialTextureSamplerType` | `srgb`로 Color와 LinearColor를 가른다 | 그대로다. 앞줄이 render target의 `srgb`를 필드가 아니라 `targetFormat`에서 준다. 편집 중에는 형식만 바뀌고 `srgb`는 저장할 때 맞춰지기 때문이다 | RT2(시험만) |
| `EditorMaterial`: `MaterialNodeAssets` | `MaterialTextureKindOf`를 따른다 | 그대로다. 위의 두 함수를 고치면 render target도 텍스처 노드가 된다 | RT2(시험만) |
| `EditorTexture`: `TextureEditorWindow`, `TextureDetailsLayout` | 원본과 압축 결과를 보인다 | 8장 | RT2 |
| `UiWorld`: `UiAssetBrushes` | `Texture2D`만 받고, Ready가 된 뒤에는 새 판을 보지 않는다 | `RenderTargetTexture2D`도 받는다. handle이 바뀌면 같은 번호에 바꿔 끼운다(6.1절) | RT5b2 |
| `Ignis`: `ExtractMaterialTextures`, `BakeTextureSource`, 하늘 cube, IES | 원본을 읽는다 | 내용이 실행 중에 정해지므로 구울 수 없다. 머티리얼의 텍스처는 IGN034의 새 이유 5(render target)다. 하늘 cube와 IES 자리는 이미 IGN030(형 다름)이다 | RT2 |
| `PlumeCook`: `PlumeCutoutCook` | `Texture2D` 자리의 원본을 읽는다 | 그대로다. 그 자리는 `Texture2D`만 받으므로 render target이 들어오지 못한다 | — |

`UiAssetBrushes`는 지금 게임 쪽만 쓰고 게임의 텍스처는 판이 바뀌지 않아 문제가 없었다. 실행 중 크기 바꾸기가 이 전제를 깬다. `TextureRenderCache` 헤더의 같은 설명도 RT2에서 고친다.
