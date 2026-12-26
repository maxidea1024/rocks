# Render target 텍스처 설계

GPU가 그린 결과를 담고, 머티리얼과 도구가 보통 텍스처처럼 읽는 에셋이다(UE `UTextureRenderTarget`과 그 파생). 지형의 가져오기·내보내기, Plume의 RenderTarget 포트, 뒤에 올 scene capture가 함께 쓴다.

상태: 개정 15(2026-12-27, RT1–RT5a와 RT5b의 정적 텍스처·파일 코드 작성 — 아직 빌드하지 않음). 담당은 Terrain 세션이다. 구현은 브랜치 `terrain-rt`에서 하고, Terrain 둘째 묶음이 본선에 들어간 뒤에 합친다.

## 1. 범위

| 한다 | 하지 않는다(다른 단계나 담당) |
| --- | --- |
| 에셋 타입 다섯(2D, 2D 배열, cube, volume과 추상 기반), 쿠킹, 에디터에서 만들기 | 추가 view, `SceneCaptureComponent`, `PlanarReflectionComponent`(ComponentCatalog CM9) |
| GPU 자원 만들기, clear, 크기와 형식 바꾸기, mip 다시 만들기 | runtime virtual texture |
| 저장하지 않는 실행 중 render target | 다른 프로세스와의 GPU 공유(UE `bGPUSharedFlag`) |
| 머티리얼 샘플링, CPU로 읽어 오기, CPU 값 올리기, 정적 텍스처로 바꾸기, 머티리얼 그리기 | MSAA(UE `GetSampleCount`는 파생 클래스만 1이 아닌 값을 준다. 2D 에셋에는 고르는 필드가 없다) |

## 2. 확인한 UE 5.8 사실

경로는 `Engine/Source/Runtime/Engine` 아래다.

| 사실 | 근거 |
| --- | --- |
| `UTextureRenderTarget`은 `UTexture`의 파생이다. 그래서 머티리얼의 텍스처 파라미터에 그대로 들어간다 | `Classes/Engine/TextureRenderTarget.h` |
| 2D의 기본값은 크기 1×1, `RTF_RGBA16f`, clear 색 (0, 0, 0, 1), UAV 끔, mip 자동 생성 끔이다 | `Private/TextureRenderTarget2D.cpp` 생성자 |
| 형식은 열한 가지다: R8, RG8, RGBA8, RGBA8 sRGB, R16f, RG16f, RGBA16f, R32f, RG32f, RGBA32f, RGB10A2. 코드는 `OverrideFormat`으로 다른 `EPixelFormat`을 줄 수 있다 | `Classes/Engine/TextureRenderTarget2D.h` |
| `RTF_RGBA8_SRGB`만 sRGB다. `OverrideFormat`이 있으면 `bForceLinearGamma`가 거짓일 때 sRGB다 | `UTextureRenderTarget2D::IsSRGB` |
| mip을 자동으로 만들면 mip 수는 floor(log2(max(X, Y))) + 1이고, 아니면 1이다 | `CreateResource`, `ResizeTarget` |
| mip을 자동으로 만드는 텍스처는 형식이 compute를 받으면 UAV도 켠다 | `GetCreateFlags` |
| 자원을 만들면 다음 갱신에서 clear 색으로 지운다. 크기를 바꾼 뒤에도 지운다 | `InitRHI`의 `AddToDeferredUpdateList(true)`, `ResizeTarget` |
| 편집기에서 크기는 1–16384로 자른다. 한 변이 2048을 넘으면 메모리 크기를 알리고 묻는다. 거절하면 2048로 줄인다 | `PostEditChangeProperty` |
| 주소는 X와 Y만 고른다. Z는 wrap이다 | `InitRHI` |
| Niagara의 정수 포트는 `OverrideFormat`에 `PF_R32_SINT`를 넣고 UAV를 켠다 | `NiagaraDataInterfaceIntRenderTarget2D.cpp` 70, 737–739 |
| 배열, cube, volume에는 형식 목록이 없다. `bHDR`이면 RGBA16F, 아니면 BGRA8이고 `OverrideFormat`만 다른 형식을 준다. 기본 clear 색은 초록 (0, 1, 0, 1), 각 변은 2048까지다. mip 자동 생성은 2D와 cube에만 있다. 주소는 배열이 Wrap, volume과 cube가 Clamp로 고정이다 | `Private/TextureRenderTarget2DArray.cpp` 140–145, 278–280, `TextureRenderTargetVolume.cpp` 143–148, 280–282, `TextureRenderTargetCube.cpp` 162–165, 346–348 |
| 텍스처 묶음은 `TEXTUREGROUP_RenderTarget`, `NeverStream`은 참이다. 기반의 `SRGB`는 참이지만 쓰지 않고 `IsSRGB()`로 묻는다 | `Private/TextureRenderTarget.cpp` 25–38 |
| 파일로 내보내기는 RGBA16f와 RGBA32f면 EXR이고, 파일 이름이 `.hdr`이면 HDR다. 나머지 형식은 모두 PNG다 | `Private/KismetRenderingLibrary.cpp` 263–279 |
| 머티리얼로 그리기는 있는 내용을 지우지 않고 그 위에 그린 뒤 mip을 다시 만든다 | 같은 파일 164–229 |
| 정적 텍스처로 바꾸기는 mip 0만 옮긴다. 압축 설정은 R16F와 R32F가 HalfFloat, 그 밖의 HDR 형식이 HDR, 나머지가 Default다 | `Private/TextureRenderTarget.cpp` 196–210 |
| 실행 중 함수: 만들기, 놓기, 크기 바꾸기, 지우기, 머티리얼로 그리기, canvas로 그리기, 픽셀 읽기(기다린다), 파일로 내보내기, 정적 텍스처로 바꾸기(에디터) | `Classes/Kismet/KismetRenderingLibrary.h` 42–230 |

지형 쪽(`Engine/Source/Runtime/Landscape`):

| 사실 | 근거 |
| --- | --- |
| 높이 가져오기는 RGBA16f, RGBA32f, RGBA8만 받는다. float이면 R을 높이(0–65535)로 읽거나, 고르면 R·G를 8 bit씩 읽는다. RGBA8은 늘 R이 위 8 bit, G가 아래 8 bit다 | `Private/LandscapeEdit.cpp` 8127–8224 |
| 높이 가져오기는 render target이 지형보다 작으면 겹치는 만큼만 쓴다. 끝 좌표로 `Width() - 1`, `Height() - 1`을 넘겨, 지형의 최소 좌표가 0이 아니면 다른 자리에 쓴다 | 같은 함수의 `SetData` 호출 |
| weight 가져오기는 render target이 지형 이상이어야 하고 R 채널만 읽는다 | `LandscapeImportWeightmapFromRenderTarget` |
| 높이 내보내기는 지형의 최소 좌표를 render target의 (0, 0)에 놓고 나머지를 검정으로 지운다. weight 내보내기는 늘 거짓을 돌려준다(없앤 기능) | 같은 파일 8230–, 8495– |
| 실행 중 그리기 `RenderHeightmap`은 RGBA8·BGRA8·RG8(높이를 나눠 담음)과 G16을, `RenderWeightmap(s)`는 8 bit 형식만 받는다. 영역이 비면 읽은 지형 전체다. 여러 weight는 채널에, 배열이면 층에 이어 담는다 | `Private/Landscape.cpp` 3792–4170 |

## 3. 결정

| 번호 | 결정 | 까닭 |
| --- | --- | --- |
| RTD1 | 이름은 `RenderTargetTexture`(추상), `RenderTargetTexture2D`, `RenderTargetTexture2DArray`, `RenderTargetTextureCube`, `RenderTargetVolumeTexture`다. 모두 `Texture`의 파생이고 `Texture` 모듈에 둔다 | 텍스처 참조 칸이 그대로 받는다. 이름은 서술형이다 |
| RTD2 | GPU 텍스처는 `TextureRenderCache`가 만든다. 따로 캐시를 두지 않는다 | 머티리얼, UI, 후처리가 이미 이 캐시로 텍스처를 찾는다. handle을 찾는 쪽은 그대로다. 타입이나 원본을 보는 쪽은 고친다(4.4절) |
| RTD3 | 크기나 형식을 바꾸면 새 GPU 텍스처를 만들고, 머티리얼은 캐시의 새 판 절차로 옮겨 간다 | 옛 handle을 실은 packet이 끝날 때까지 옛 텍스처가 살아 있어야 한다. 그 절차가 이미 있다 |
| RTD4 | 실행 중에 만든 것은 객체가 아니라 저장소 `RuntimeRenderTargetStore`의 번호다. 저장소는 누구나 만들어 장면 연결에 붙일 수 있다 | `RuntimeMaterialStore`와 같은 모양이다. 저장과 Tryout 복사에 섞이지 않고, World가 없는 도구도 쓴다 |
| RTD5 | CPU로 읽기는 비동기뿐이다 | UE의 동기 읽기는 렌더 스레드를 비울 때까지 게임을 멈춘다. 에디터 조작도 결과가 온 틱에 적용한다 |
| RTD6 | 장치가 형식이나 크기를 못 하면 다른 값으로 바꾸지 않는다. 첫 판이면 항목이 Failed가 되고, 바꾸던 판이면 지금 판이 남는다. 어느 쪽이든 Error 하나를 남긴다 | 조용한 대체는 정밀도 문제를 숨긴다 |
| RTD7 | UAV가 꺼진 에셋에 UAV로 쓰려고 하면 `Unsupported`다. 자원을 몰래 다시 만들지 않는다 | UE(Niagara)는 다시 만들면서 내용을 잃는다. Plume의 요청이기도 하다 |
| RTD8 | 정수 형식 `R32Sint`와 `R32Uint`를 형식 목록에 더한다. 머티리얼에서 샘플링하지 못한다 | UE는 `OverrideFormat`으로만 된다. 목록에 있으면 편집기에서 만들 수 있다 |
| RTD9 | 쓰기가 끝나면 반드시 `FinishRenderTargetWrite`를 부른다 | 텍스처의 번호가 그대로라, 알리지 않으면 읽는 쪽이 내용이 바뀐 것을 모른다 |
| RTD10 | mip은 렌더 그래프의 pass로만 만든다 | 그래프 밖의 도우미는 프레임을 기록하는 동안 부를 수 없어서, 같은 프레임의 뒤 pass가 옛 mip을 읽는다 |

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
| `UiWorld`: `UiAssetBrushes` | `Texture2D`만 받고, Ready가 된 뒤에는 새 판을 보지 않는다 | `RenderTargetTexture2D`도 받는다. handle이 바뀌면 다시 등록한다 | RT5b |
| `Ignis`: `ExtractMaterialTextures`, `BakeTextureSource`, 하늘 cube, IES | 원본을 읽는다 | 내용이 실행 중에 정해지므로 구울 수 없다. 머티리얼의 텍스처는 IGN034의 새 이유 5(render target)다. 하늘 cube와 IES 자리는 이미 IGN030(형 다름)이다 | RT2 |
| `PlumeCook`: `PlumeCutoutCook` | `Texture2D` 자리의 원본을 읽는다 | 그대로다. 그 자리는 `Texture2D`만 받으므로 render target이 들어오지 못한다 | — |

`UiAssetBrushes`는 지금 게임 쪽만 쓰고 게임의 텍스처는 판이 바뀌지 않아 문제가 없었다. 실행 중 크기 바꾸기가 이 전제를 깬다. `TextureRenderCache` 헤더의 같은 설명도 RT2에서 고친다.

## 5. GPU 자원

### 5.1 만들기

`TextureRenderCache::Update`가 lease를 연 객체가 `RenderTargetTexture`이면 업로드 대신 만든다.

1. `RenderTargetTextureDesc`(차원, 크기, 형식, mip 수, storage, clear 색, 샘플러)를 필드에서 만든다. 게임 lane의 값 사본이다.
2. handle을 예약하고 lane 작업 `CreateRenderTargetOnLane`을 올린다. 용도는 `RenderTarget`이고, `supportsStorage`면 `RenderTarget | Storage`다. 이 용도의 텍스처는 늘 샘플링할 수 있다. handle은 다른 텍스처처럼 그 판에 담으므로 `Shutdown`이 같은 순서로 놓는다.
3. 같은 작업이 모든 층과 mip을 clear 색으로 지운다. GPU가 쓰는 텍스처의 처음 내용은 정해지지 않으므로 지우기 전에 읽히는 때가 없어야 한다.
4. 통지가 오면 Ready다. `TextureRenderInfo`에 `isRenderTarget`과 `supportsStorage`를 더한다.

- **지우는 방법.** 패스의 load clear는 mip과 층 하나씩이라, 층 2048개에 mip 12개면 패스가 24,576개다. RT2에서 `Device::ClearRenderTexture(handle, 색)`을 더한다. D3D11과 D3D12는 mip마다 모든 층을 담은 render target view 하나를, Vulkan은 `vkCmdClearColorImage` 한 번을, GLES와 Metal은 (mip, 층)마다 지우기를 쓴다. 색은 패스의 clear와 같은 `ClearColor`(float 넷)이고, 정수 형식이면 패스처럼 정수로 바꾼다. 바꾸는 식은 `ResolveClearColor` 하나이고 다섯 백엔드가 함께 쓴다: 0 쪽으로 버리고, 형식의 범위로 자르고, NaN은 0이다. 에셋의 clear 색도 float이라 정수 색을 따로 받지 않는다. 소유 스레드가 기록 밖에서만 부른다(기록 중이면 `Busy`). GLES는 기록 중인 패스의 framebuffer를 바꾸지 않고는 지울 수 없기 때문이다. 앞서 쌓은 업로드 뒤, 다음 제출보다 먼저 실행된다.
- **샘플러만 바꾸기.** 장치는 텍스처마다 기본 샘플러를 갖는다. 저장한 에셋의 필터나 주소만 바뀌었을 때 내용을 지키도록 `Device::SetTextureSampler(handle, 샘플러)`를 더한다. handle과 내용은 그대로이고 그 텍스처의 view도 함께 바뀐다. 소유 스레드가 기록 밖에서만 부른다. 비교 샘플러로 바꾸거나 되돌리는 것은 거절한다.
- mip이 둘 이상이고 형식이 compute를 받으면 storage 용도도 켠다(UE `GetCreateFlags`). 이때도 `supportsStorage`는 거짓이다. 밖에서 UAV로 쓰는 것은 여전히 거절한다.
- 같은 에셋을 여러 World가 쓰면 GPU 텍스처는 하나다(UE와 같다).

### 5.2 크기와 형식 바꾸기

실행 중에는 `TextureRenderCache::ReshapeRenderTarget(RenderTargetRef, RenderTargetShape)`와 `RuntimeRenderTargetStore::Reshape`다. `RenderTargetShape`는 크기(층, 깊이 포함), 형식, mip 자동 생성 여부다. 차원과 storage 여부는 바꾸지 못한다. 에셋과 실행 중 render target이 같은 규칙을 따른다. 이 문서의 "크기 바꾸기"는 셋 모두를 말한다. 에셋 객체의 필드는 바꾸지 않는다. UE는 객체의 값을 바꾸므로 저장하면 남는다. Rocks에서 저장되는 값은 편집만 바꾼다.

저장하지 않은 편집은 편집본(RocksStrata 50장)으로 온다. 이 캐시에는 다시 저장한 것과 같은 새 판이다. 편집 통지를 따로 받지 않는다.

캐시 항목에는 지금 판과 다음 판의 자리가 하나씩 있다. 저장과 크기 바꾸기가 그 자리를 두고 다투지 않도록 규칙을 정한다.

1. 항목은 실행 중에 정한 모양을 따로 갖는다. 원하는 desc는 늘 "가장 새 에셋 필드 + 실행 중 모양"이다.
2. 저장이나 크기 바꾸기가 오면 원하는 desc를 다시 계산한다. 가장 새 판과 차원, 크기, 형식, mip 수, 용도가 같으면 GPU 텍스처와 내용을 그대로 두고 샘플러와 clear 색만 고친다. 편집, Undo, 저장은 관계없는 필드만 바꿔도 새 에셋 판을 만들기 때문에 이 규칙이 없으면 내용을 잃는다.
3. 다음 판을 만드는 중이면 원하는 desc만 적어 둔다. 그 판이 나온 뒤에 마지막 desc로 하나를 더 만든다. 틱마다 크기를 바꿔도 읽는 쪽이 새 판을 보게 된다.
4. 항목이 가장 새 에셋의 lease를 갖는다. GPU 텍스처는 패키지를 빌리지 않으므로 판마다 둘 필요가 없다. lease가 없으면 에셋이 상주에서 빠져 뒤의 저장을 알아채지 못한다.
5. 실행 중 모양은 에셋의 크기, 형식, mip 필드가 바뀌거나 마지막 `Release`가 오면 없어진다.
6. 새 판을 만들지 못하면 지금 판이 남고 Error 하나를 남긴다. 원하는 desc가 바뀔 때까지 다시 하지 않는다. `refreshFailed`는 저장한 에셋의 값이 아직 어느 판에도 들어가지 못했을 때만 참이다. 실행 중에 바꾼 모양만 실패했으면 거짓이다. 지금 판이 에셋의 값 그대로이기 때문이다. 저장한 값이 실패한 뒤에 모양을 바꾸어 판을 만들면 그 판이 에셋의 새 판이고 `refreshing`이다.
7. 새 판의 내용은 clear 색이다.

다시 저장한 에셋은 다음 판과 따로 읽는다. 다 읽은 뒤에 원하는 desc에 반영하므로, 만드는 중이거나 이미 쓴 판을 저장이 버리지 않는다. 저장한 에셋이 render target이 아니게 됐으면 만들던 판을 버리고 보통 텍스처의 새 판으로 올린다.

실행 중의 크기 바꾸기는 머티리얼의 새 판을 막지 않는다. `MaterialRenderCache`는 텍스처가 `refreshing`이면 기다렸다가 머티리얼을 바꾸는데, 실행 중에 모양만 바꾸는 동안은 `refreshing`이 거짓이다. 지금 판의 handle로 그려도 옳고, 바뀌면 텍스처만 갈아 끼운다. 다시 저장해서 생긴 새 판은 다른 텍스처처럼 `refreshing`이다. 차원까지 바뀌었을 수 있기 때문이다.

**지금 모양 묻기.** 게임 lane의 `FindRenderTargetShape(id)`는 원하는 desc의 크기, 형식, mip 수를 준다. 바꾸기를 부른 직후에도 새 값이고, GPU 텍스처가 만들어졌는지는 상관없다. 에셋을 아직 읽는 중이면 `NotReady`다. Plume의 CPU 스크립트가 쓴다.

**쓰는 쪽의 handle.** `WriteTarget(id)`는 `RenderTargetWriteTarget{handle, 차원, 크기, 형식, mip 수, storage 여부, 판 번호}`를 준다. 다음 판이 있으면 다음 판의 것이다. 만들기 작업이 lane 줄에서 앞서므로 크기를 바꾼 틱에 쓴 것도 새 텍스처에 남는다. 읽는 쪽은 `PublishNext`가 바꿀 때까지 옛 텍스처를 본다.

- 이 값은 캐시의 다음 `Update` 전까지만 쓴다. 프레임마다 다시 묻는다.
- 쓰는 쪽도 `Acquire`해야 한다. 아직 읽는 중이면 `NotReady`, 실패했으면 그 오류다.
- 한 번이라도 `WriteTarget`으로 나간 판을 버릴 때는 곧바로 Retire하지 않는다. 바뀐 옛 판과 같은 줄에 넣어 그 handle을 실은 packet이 끝난 뒤에 놓는다. `PublishNext`는 지난 호출 뒤로 줄에 들어간 수를 모두 알리므로, 바뀐 항목이 없어도 연결이 놓을 때를 안다.
- 마지막 `Release`는 나간 판이 있어도 바로 놓는다. 쓰는 쪽은 그 값을 실은 packet을 낸 뒤에 놓는다.
- 마지막 `Release` 뒤에는 내용이 남지 않는다. UE는 객체가 살아 있으면 내용도 남는다. 내용을 지켜야 하는 쪽이 계속 `Acquire`한다.

**판을 바꾸는 자리.** `PublishNext`는 장면 연결의 `BuildFrame`만 부른다. 장면 연결 없이 캐시만 쓰는 프로그램(UI만 그리는 호스트)은 프레임 시작에 직접 불러야 한다. RT5b에서 UI 쪽 호출을 더한다.

### 5.3 쓰기

쓰기는 렌더 lane의 일이다. 두 길이 있다.

- **렌더 그래프 안:** `WriteTarget`의 handle을 그래프에 `ImportTexture`로 넣는다. import한 자원에 쓰는 pass는 지워지지 않는다. 한 프레임에 여러 pass나 여러 view가 차례로 쓸 수 있다. 한 pass가 같은 텍스처를 읽으면서 쓰면 그래프가 거절한다. 그래서 view의 출력 대상을 후처리 머티리얼이나 단순 요소의 sprite가 읽으면 렌더러가 검정을 주거나 그리지 않고 한 번 알린다(그렇지 않으면 view 전체가 실패한다). 장면을 그리는 머티리얼은 지난 프레임의 내용을 읽는다. 읽는 pass도 그 텍스처를 그래프에 선언해야 한다. 선언이 있어야 같은 프레임의 쓰기 뒤에 상태 전이가 들어가고, compute queue에서 쓴 것을 graphics queue가 기다린다(그래프의 fork·join은 import한 자원도 똑같이 다룬다). 렌더러는 머티리얼이 읽는 텍스처를 pass마다 이미 선언한다(`ImportTextureOnce`). 다만 쓰는 쪽과 읽는 쪽이 같은 handle을 따로 import하면 그래프에는 서로 모르는 자원 둘이 된다. 그래서 그래프가 같은 handle의 import를 하나로 묶는다(RenderBase 7.4절, RT4). volume의 깊이 한 장에 그리려면 import할 때 깊이를 준다(`GraphImportOptions::depth`). 쓰는 쪽은 `RenderTargetImportOptions(desc)`로 import 설정을 얻는다.
- **렌더 그래프 밖:** lane 작업이 handle로 직접 쓴다(`ClearRenderTarget`, `UploadRenderTarget`). 게임 lane이 부른 순서대로, 그 틱의 packet보다 먼저 실행된다.

**CPU 값 올리기** `UploadRenderTarget(id, mip, 영역, 행 간격, 값)`의 영역은 층(cube는 면, volume은 깊이)과 사각형이다. 값의 형식은 대상과 같아야 한다. 틀린 영역과 크기는 부른 자리에서 거절한다. 장치 함수는 `Device::UpdateTextureRegion`이다. `TextureRegion2D::layer`가 층이고, render target과 배열, cube, volume을 받는다. view, 깊이, 비디오, MSAA, placed 텍스처는 모든 백엔드가 같은 오류로 거절한다. `CopyTexture`는 mip 0 전체만 옮기므로 쓰지 않는다.

**쓰기의 끝.** 쓴 쪽은 어느 길이든 게임 lane에서 `FinishRenderTargetWrite(id, mip 상태)`를 부른다. mip 상태(`RenderTargetMips`)는 `Rebuild`(다시 만든다, 기본)와 `UpToDate`(쓴 쪽이 이미 만들었다)다. 그래프 안에서 쓴 쪽은 `UpToDate`로 끝낸다. 하는 일은 둘이다.

1. 내용 번호를 올린다(`TextureRenderInfo::contentRevision`). 캐시 하나에서 하나씩 오르는 번호이고 새 판으로 바뀌어도 이어진다. 장면 연결이 packet을 만들 때, 이 대상을 읽는 에셋 머티리얼과 런타임 머티리얼의 `textureContentRevision`에 읽는 대상의 번호 가운데 가장 큰 것을 더해 값 교체로 싣는다. 받아들여지지 않은 packet의 번호는 다음 packet이 다시 싣는다. 바뀐 내용이 없는 프레임에는 머티리얼을 훑지 않고, 있어도 render target을 읽는 머티리얼만 본다. 정수 형식은 빈 텍스처로 보이므로 세지 않는다.
   광원이 읽는 것도 같다. rect light의 소스 텍스처, sky light와 반사 capture의 지정 cube는 desc에 번호를 싣고(`rectSourceTextureRevision`, `cubemapContentRevision`), 번호가 바뀌면 렌더러가 atlas를 다시 채우거나 다시 찍는다. UE는 이 cube에 render target을 받지 않지만 Rocks는 차원이 같으면 받으므로 갱신도 한다.
   잔디 맵은 따라가지 않는다. 지형 머티리얼이 읽는 render target이 바뀌어도 이미 만든 잔디 맵은 그대로이고, `terrain.grass.map.rebuild`로 다시 만든다(UE도 잔디 맵을 다시 만들지 않는다).
2. `autoGenerateMips`이고 `Rebuild`면 mip을 만드는 작업을 lane에 올린다(5.4절).

**순서.** lane 작업은 부른 순서대로 돌고, 그래프의 쓰기는 그 프레임의 packet 안에서 돈다. 그래서 packet보다 먼저 올린 작업은 그 프레임의 그래프 쓰기를 보지 못한다. `ReadRenderTarget`은 바로 올리지 않고 요청을 쌓아 두며, 장면 연결이 그 틱의 `SubmitFrame` 뒤에(`Commit`) 올린다. packet이 거부되면 올리지 않는다. 그 packet의 쓰기는 다음 packet이 다시 싣기 때문이다. packet을 내지 않는 호스트에서는(거부가 이어질 때도) 요청한 뒤 두 번째 캐시 `Update`가 올린다. handle을 놓기 전에는 그 텍스처의 요청을 먼저 올린다.

**장치를 잃으면** 기다리던 쓰기와 읽기는 장치가 준 오류로 끝나고 내용은 사라진다. 자원을 다시 만드는 길은 지금 엔진에 없다.

### 5.4 mip

mip을 만드는 길은 쓴 곳을 따라 둘이다. 셰이더와 경로 고르기는 같다(`GenerateMips.rsf`, `SelectMipGenerationPath`).

| 쓴 곳 | 만드는 함수 | 때 |
| --- | --- | --- |
| 그래프 안 | `AddGenerateMipsPass`(RenderGraph) | 쓴 쪽이 같은 그래프에 이어 넣고 `UpToDate`로 끝낸다. 그 프레임의 뒤 pass가 새 mip을 읽는다 |
| 그래프 밖 | `GenerateRenderTargetMipsOnLane`(RenderBase) | `FinishRenderTargetWrite`가 lane 작업으로 올린다. 올리기와 지우기 뒤, 그 틱의 packet 앞에서 돈다 |

그래프 밖의 mip을 packet에 싣지 않는 까닭은 셋이다(개정 9까지는 실으려 했다). 작업의 순서가 올리기와 저절로 맞고, 그릴 장면이 없는 호스트에서도 되고, 거부된 packet의 요청을 다시 싣는 규칙이 필요 없다.

- **lane 작업의 셰이더.** 렌더 lane 처리기가 `RenderLaneProcessor::EngineResources()`로 자기 `EngineRenderResources`를 내놓는다. 작업은 거기서 셰이더 집합과 도우미 파이프라인 캐시(`UtilityPipelines()`)를 얻는다. 캐시는 집합과 수명이 같고, 셰이더 교체 때 옛 항목을 놓는다. 처리기가 내놓지 않으면 mip을 만들지 않고 Error를 남긴다. 한 대상에서 같은 까닭의 실패가 이어지면 한 번만 알린다. mip마다 읽기와 쓰기의 전이를 직접 내고, 끝나면 텍스처 전체를 셰이더 읽기로 둔다.
- **그래프 pass의 셰이더.** 그래프를 짜는 쪽이 셰이더 집합과 파이프라인 캐시를 준다. compute 경로는 mip마다 compute pass 하나, raster 경로는 mip과 층마다 raster pass 하나다.
- 2D, 2D 배열, volume은 compute나 raster, cube는 raster다. cube 배열은 지원하지 않고, 그런 에셋 타입도 없다.
- 만든 render target에는 늘 그릴 수 있으므로 raster 경로는 늘 된다. compute 경로는 형식과 장치가 받을 때 먼저 고른다.
- `mipsFilter`의 Default와 Bilinear, Trilinear는 정확한 면적 평균이다(`MipGenerationFilter::Average`). 크기가 짝수면 UE의 bilinear 샘플 하나와 같은 값이다. 홀수면 UE는 일부 texel을 빠뜨리고 Rocks는 모두 평균하므로 다르다. Rocks의 값을 기준으로 삼는다.
- `mipsFilter`가 Nearest면 UE처럼 대상 texel 중심에서 가장 가까운 texel 하나를 고른다(`MipGenerationFilter::Nearest`). 축마다 원본의 2x + 1번 texel이다. 원본의 크기가 1이면 0번이다.
- 무게가 0인 texel은 읽지 않는다. 무한대나 NaN인 texel이 상관없는 대상 texel을 망가뜨리지 않는다.
- Plume이 쓰는 UE `ENiagaraMipMapGenerationType`에는 Gaussian 커널 넷(3, 5, 7, 9 texel)이 더 있다. Plume이 PU10에서 `MipGenerationFilter`에 값과 커널을 더한다.
- `WriteTarget`이 `autoGenerateMips`와 `mipsFilter`, 장치 desc를 함께 준다. 그래프 안에서 쓰는 쪽이 pass를 넣을지 이것으로 정한다. `isWritten`은 그 GPU 텍스처에 쓴 적이 있는가다. 거짓이면 내용은 clear 색이라, 값을 읽어 가는 도구가 빈 대상을 가려낸다.

### 5.5 읽어 오기

- `ReadRenderTarget(id, 층, mip) → 번호`가 요청을 쌓고(5.3절의 순서), 결과는 통지 뒤에 `TakeRenderTargetRead(번호)`로 받는다. 결과는 크기, 형식, 행 순서의 byte다.
- 읽는 판은 요청할 때 `WriteTarget`이 주는 판이다. 크기와 형식도 그때 적어 둔다.
- 층은 배열의 층, cube의 면, volume의 깊이 한 장이다. 모든 백엔드가 volume도 한 장만 준다. 전체를 읽으려면 층마다 요청한다. 기록(sim cache)처럼 한 번에 읽는 요청은 쓰는 곳이 생길 때 더한다.
- 장치 함수는 `Device::RequestReadback(대상, mip, 층)`이다. 결과는 그 mip의 폭과 높이에 형식의 texel 크기를 곱한 byte이고 행 사이에 빈 곳이 없다.
- `RenderLane::RequestReadback(텍스처, 표시, mip, 층)`의 요청은 `CancelReadback(번호)`로 놓는다. 캐시의 요청은 `CancelRenderTargetRead(번호)`다. 끝나기 전에 놓으면 끝나는 대로 버린다. World가 연결에서 떨어지면 `RenderTargetScene`이 남은 요청을 모두 놓는다. 캐시를 직접 쓰는 도구는 스스로 놓는다. 종료한 뒤에는 어느 요청이든 `ShuttingDown`이다.
- 아직 끝나지 않은 요청은 `NotReady`, 읽지 못한 요청은 그 오류를 한 번 준다(장치 손실은 `Destroyed`). 가져간 요청은 지워진다. 결과의 크기가 이미지와 다르면 `CorruptData`다. lane이 메모리가 모자라 통지를 버렸으면, 온 결과는 직접 가져오고 결과가 없는 요청은 `OutOfMemory`로 끝낸다. 기다리는 요청이 영원히 남지 않는다.
- 요청 줄은 `RenderTargetReadQueue`다. 실행 중 render target(6장)도 같은 클래스를 쓴다. lane 통지는 `RenderTargetReadbackTag`로 가린다. 에디터의 picking 결과와 섞이지 않는다.
- 변환 함수 `RenderTargetToLinear`가 형식마다 `LinearColor` 배열로 푼다. sRGB는 선형으로 푼다. 없는 채널은 셰이더가 읽는 값과 같이 G와 B가 0, 알파가 1이다. 정수 형식은 받지 않고 원래 byte를 쓰게 한다.

## 6. 실행 중 render target

**값과 GPU 텍스처.** 값은 저장소가, GPU 텍스처는 텍스처 캐시가 갖는다.

- `RuntimeRenderTargetStore`는 World에 매이지 않은 클래스다. `Create(desc) → RuntimeRenderTargetId`, `AddUser`, `Release`, `Reshape`, `Find`가 있다. 마지막 사용자가 놓으면 지운다(UE `ReleaseRenderTarget2D`는 자원만 놓고 객체는 GC가 지운다).
- GPU 텍스처는 `TextureRenderCache`가 갖는다. 저장소를 `AttachStore`로 붙이면 에셋의 render target과 같은 항목이 되고, 5장의 판 규칙, 쓰기, mip, 읽기, 내용 번호를 그대로 따른다. 처음 쓰거나 읽을 때 만든다. 만든 틱에 바로 쓸 수 있다.
- 쓰는 쪽은 저장소의 사용자이기만 하면 되고 캐시에 `Acquire`하지 않아도 된다. 읽는 쪽(머티리얼의 칸)만 캐시의 사용자다. 저장소에서 지워진 render target은 캐시의 사용자가 모두 놓은 뒤의 `Update`가 놓는다. 그때까지 그리던 머티리얼은 마지막 내용으로 그린다. 지워진 번호로 쓰거나 읽으면 `NotFound`다.
- `RuntimeRenderTargetId`는 slot과 저장소 번호다(`RuntimeMaterialId`와 같다). 다른 저장소의 번호는 `NotFound`다. World의 `World/Textures/RenderTargetRef.h`에 있다. 머티리얼 창구(`RenderMaterialScene`)가 받기 때문이다.
- 텍스처 에셋과 실행 중 render target을 함께 받는 인자는 `RenderTargetRef{AssetId 또는 RuntimeRenderTargetId}`다. 5장의 함수는 모두 이것을 받는다.
- `desc`의 샘플러는 부른 쪽이 정한 값이다. 기본값은 UE의 실행 중 render target과 같이 bilinear, 비등방 없음이고, 주소는 2D와 배열이 Wrap, cube와 volume이 늘 Clamp다. 쿠킹한 텍스처 묶음 설정은 실행 중에 찾지 않는다.

**World의 창구.** `RenderTargetScene`이 저장소를 하나 갖고, `RenderSceneSubsystem::RenderTargets()`가 준다. 만들기, 사용자, 모양, 쓰기, 읽기를 에셋과 실행 중 render target에 같은 함수로 한다.

- 화면이 없는 실행(전용 서버)에서는 번호와 값만 있고 GPU 자원이 없다. 만들기, 사용자, 모양은 되고, 쓰기와 읽기는 `Unsupported`다. 기다려도 되지 않으므로 `NotReady`가 아니다.
- 연결을 떼면 GPU의 내용과 끝나지 않은 읽기가 없어지고 번호와 값은 남는다. 다시 붙으면 clear 색에서 다시 시작한다. 읽는 쪽이 붙잡아 텍스처가 남아 있어도 같다.
- World 없이 도는 도구는 저장소를 스스로 만들어 캐시에 붙이고 캐시의 함수를 직접 부른다.

**런타임 머티리얼.** `RuntimeMaterialTexture`에 `renderTarget` 칸을 더한다. 삽입 텍스처(`lane`)는 handle을 직접 담아서, 크기를 바꾸면 부른 쪽이 다시 넣어야 한다. 번호로 담으면 캐시가 새 handle을 찾는다.

- 머티리얼의 값은 저장소의 사용자다(UE의 MID도 텍스처를 붙잡는다). 만든 쪽은 머티리얼에 넣은 뒤 자기 몫을 놓아도 된다. `RuntimeMaterialStore`는 사용자를 셀 저장소를 만들 때 받는다. 받지 않은 저장소나 다른 저장소의 번호를 넣으면 `NotFound`다.
- 창구는 `RenderMaterialScene::SetRenderTarget`과 `GetRenderTarget`이다.
- 새 판으로 바뀌면 `PublishNext`가 그 번호를 알리고, 머티리얼의 사본이 새 handle과 크기로 다시 만들어진다. 셰이더와 다른 차원이거나 정수 형식이면 에셋처럼 앞 텍스처가 남고 Error를 남긴다. 모양을 바꾸어 정수 형식이 되면 부모의 텍스처로 돌아가고, 다시 바꾸면 돌아온다.
- 컴포넌트의 텍스처 필드(rect light의 소스 등)는 에셋만 받는다. 실행 중 render target은 저장되지 않기 때문이다. UI 브러시는 RT5b다.

## 7. 머티리얼로 그리기

UE `DrawMaterialToRenderTarget`(`KismetRenderingLibrary.cpp` 164–229)에 대응한다. 머티리얼 하나를 2D render target 전체의 사각형에 그린다.

### 7.1 부르는 쪽

창구는 `RenderTargetScene::DrawMaterial(target, material, done) → 번호`다. `material`은 `SceneMaterialRef`(머티리얼 에셋이나 런타임 머티리얼)이고, `done`은 결과를 한 번 받는 함수다(비워도 된다).

- **바로 그리지 않는다.** UE는 부른 자리에서 머티리얼의 컴파일을 기다린다. Rocks는 요청을 줄에 넣고 다음 packet에 싣는다. 머티리얼의 에셋, 텍스처, 셰이더를 읽는 중이면 준비될 때까지 요청이 줄에 남는다. 같은 프레임에 그 대상을 읽는 같은 World의 view는 그린 결과를 본다.
- **값은 부른 때의 것이다.** 한 틱에 "값을 바꾸고 그린다"를 되풀이하면 그림마다 값이 달라야 한다(UE와 같다). packet에는 머티리얼마다 마지막 값 하나만 실리므로, 런타임 머티리얼은 부른 때의 값을 사본에 담아 그 사본으로 그린다(7.4절). 에셋 머티리얼은 사본이 없다. 장면의 시간(시간, 실제 시간, 프레임 간격)도 부른 때의 값을 요청이 갖는다. view가 없는 packet에는 시간이 없기 때문이기도 하다.
- **순서.** 요청은 World 안에서 부른 순서대로 그린다. 앞 요청이 아직 준비되지 않았으면 뒤 요청도 기다린다. 앞의 결과를 뒤에서 읽을 수 있고, 무엇을 읽는지는 셰이더가 준비된 뒤에야 알기 때문이다. 대신 컴파일 중인 머티리얼 하나가 그 World의 다른 대상까지 늦춘다. 한 에셋을 여러 World가 그리면 World 사이의 순서는 정하지 않는다.
- **취소.** `CancelDraw(번호)`는 `done`을 부르지 않게 하고, 아직 보내지 않은 요청이면 버린다. 이미 보낸 요청은 그려질 수 있다. 그래서 취소는 대상이 그대로라고 약속하지 않는다.
- **다른 쓰기.** `Clear`는 같은 줄에 넣어 순서를 지킨다. 256개에 함께 세고, 실패는 Error로 남긴다. `Upload`는 lane 작업이라 packet보다 앞선다. 줄이 비고 보낸 요청의 결과가 모두 올 때까지, 대상과 상관없이 `Busy`다. 다른 대상이라도 줄의 그리기가 읽을 수 있다. `WriteTarget`으로 그래프에서 쓰는 쪽(지형, Plume)은 줄과 순서를 맞추지 않는다. 그 pass는 줄의 요청 뒤, view 앞이다.
- **읽기.** `Read`는 그리기를 기다리지 않는다. 그린 내용을 읽으려면 `done`에서 부른다. 그 사이에 뒤 요청이 같은 대상에 그렸으면 그것까지 읽힌다.
- **끝.** 다 그리면 `FinishRenderTargetWrite(UpToDate)`를 창구가 부른다. mip은 같은 그래프에서 이미 만들었다. 내용 번호는 그린 것이 확인된 뒤에 오른다. 기다리는 동안 프레임마다 오르면 그림자 캐시가 계속 버려지기 때문이다. 그래서 이 텍스처를 읽는 머티리얼의 그림자는 몇 프레임 늦게 바뀐다.
- **`done`이 불리는 때.** 연결이 통지를 받는 자리, 곧 틱에서 프레임을 열기 전이다. 그 안에서 `DrawMaterial`, `CancelDraw`, `Read`를 불러도 된다. 새 요청은 줄의 끝에 붙는다. 연결을 떼면 남은 요청이 `Cancelled`로 끝나고, 그 안에서 부른 `DrawMaterial`은 `Unsupported`다. World를 닫을 때는 부르지 않는다. 프레임을 여는 동안(packet을 채우는 동안) 창구를 부르면 다른 창구처럼 치명 오류다.
- 줄은 World마다 256개까지다. 넘으면 `CapacityExceeded`다.
- 프레임이 돌아야 줄이 비워진다. 화면이 그대로면 쉬는 호스트(에디터)는 줄이 빌 때까지 프레임을 낸다.

바로 돌려주는 오류:

| 오류 | 까닭 |
| --- | --- |
| `Unsupported` | 장면 연결이 없다(전용 서버), 대상이 정수 형식이다 |
| `UnsupportedCapability` | 장치가 대상의 형식에 블렌드하며 그리지 못한다(4.2절의 `Blendable`) |
| `NotFound` | 모르는 대상이나 머티리얼 |
| `InvalidArgument` | 빈 번호 |
| `TypeMismatch` | 대상이 2D가 아니다. UE도 2D만 받는다 |
| `CapacityExceeded` | 줄이 찼다 |

`done`이 받는 오류:

| 오류 | 까닭 |
| --- | --- |
| `InvalidArgument` | 머티리얼의 영역이 Surface나 UserInterface가 아니다. 머티리얼이 그 대상을 텍스처로 읽는다 |
| `UnsupportedCapability` | 쿠킹한 머티리얼에 이 용도의 셰이더가 없다(7.3절). 머티리얼이 parameter collection을 읽는데 렌더러가 아직 주지 않는다 |
| `StaleHandle` | 기다리거나 결과가 오는 동안 대상의 모양이 바뀌었다. 옛 크기로 그리려던 요청이라 새 대상에 그리지 않고, 옛 판에 그린 것은 버려졌다 |
| `Cancelled` | 연결을 뗐다 |
| `Destroyed` | 장치를 잃었다. 통지를 잃어 그렸는지 알 수 없다 |
| 그 밖 | 머티리얼이나 텍스처를 읽지 못함, 셰이더 컴파일 실패(`DependencyFailed`) |

실패는 `done`이 없어도 같은 대상과 머티리얼의 같은 까닭마다 Error를 한 번 남긴다.

사용 예:

```cpp
RenderTargetScene& targets = world.GetSubsystem<RenderSceneSubsystem>()->RenderTargets();
(void)materials->SetScalar(ripple, "Strength", 1.0f);
(void)targets.DrawMaterial(heightTarget, ripple);
```

### 7.2 그리는 것

- 받는 영역은 Surface와 UserInterface다. UE의 canvas는 영역을 가리지 않지만, 후처리와 decal 영역은 읽을 장면이 없어 뜻이 없다.
- 사각형은 정점 넷이다. 로컬 위치는 대상의 픽셀 좌표 (px, py, 0)이고 월드 변환은 단위 행렬이라 월드 위치도 같다. UV는 왼쪽 위가 (0, 0), 오른쪽 아래가 (1, 1)이다. Surface는 모든 UV 채널이 같다. 정점 색은 흰색, 접선 공간은 X (1, 0, 0), Y (0, 1, 0), Z (0, 0, 1)이다(UE `FCanvasTileRendererItem`, 타일 메시).
- UserInterface의 UV 채널은 UI와 같다: 0과 1은 UV, 2는 (1, 1), 3은 요소의 픽셀 크기(대상의 크기), 4는 로컬 UV, 5부터는 0이다. 글자 거리장처럼 그릴 것이 없는 UI 값은 UI의 빈 값이다.
- view는 대상 크기만큼을 보는 직교 view다. 가로와 세로가 달라도 되므로 grass map의 정사각형 view와 따로 만든다. 카메라 벡터는 (0, 0, 1)로 접선 Z와 같고, 뒷면을 버리지 않으며 늘 앞면이다. Fresnel과 양면 머티리얼의 값이 여기서 정해진다.
- 시간은 요청이 가진 값이다. 화면 위치 노드는 대상의 0..1이다. view를 따라가는 값(노출, 이전 프레임, 장면 색과 깊이)은 카드 view의 빈 값이다.
- World Position Offset과 CustomizedUV, 정점 보간은 적용한다(UE도 base pass 셰이더로 그린다).
- 조명은 없다. 출력은 Emissive다. 자르는 값은 UE처럼 형식에서 정한다: 16 bit float 형식은 65504, 그 밖은 자르지 않는다. unorm은 장치가 0..1로 자르고, sRGB 형식은 장치가 부호화한다.
- 있는 내용을 지우지 않고 그 위에 그린다. 새로 시작하려면 먼저 `Clear`를 부른다.

블렌드마다 대상에 남는 값이다. `C`는 Emissive, `a`는 0..1로 자른 Opacity, `D`와 `Da`는 있던 색과 알파다. 장면의 반투명 블렌드(`TranslucentBlendFor`)는 알파의 관례가 반대라 쓰지 않고, 이 pass의 블렌드 상태를 따로 정한다.

| 블렌드 | 색 | 알파 | 상태(색, 알파) |
| --- | --- | --- | --- |
| Opaque | C | 1 | 블렌드 없음 |
| Masked | 버리지 않은 픽셀만 C | 1 | 블렌드 없음 |
| Translucent | C·a + D·(1 − a) | a + Da·(1 − a) | SrcAlpha/InvSrcAlpha, One/InvSrcAlpha |
| Additive | C·a + D | 그대로 | One/One, Zero/One |
| Modulate | C·D | 그대로 | Zero/SrcColor, 쓰기 마스크 RGB |
| Alpha Composite | C + D·(1 − a) | a + Da·(1 − a) | 둘 다 One/InvSrcAlpha |
| Alpha Holdout | D·(1 − a) | Da·(1 − a) | 둘 다 Zero/InvSrcAlpha |

- Additive의 `C·a`는 Surface만 pass 셰이더가 곱한다. UserInterface는 머티리얼 컴파일러가 이미 곱했다(`LowerSurface.cpp`).
- Thin Translucent는 블렌드가 아니라 shading model이다. 엔진의 반투명 pass처럼 `C + D·T`(T는 색이 있는 투과)이고, 알파는 Translucent와 같다. 장치에 dual source 블렌드가 없으면 같은 pass처럼 회색 투과로 그린다.
- Colored Transmittance는 렌더러가 아직 받지 않는 블렌드다(MPQ-ColoredTransmittance). 머티리얼이 준비되지 않아 오류로 끝난다.

UE는 알파를 뒤집어 담는다(불투명이 0). 장면 색의 관례가 canvas로 새어 나온 것이고, 그래서 UE에서는 결과를 UI나 PNG로 쓰려면 알파를 다시 뒤집는다. Rocks의 render target은 알파가 덮은 정도다. UE 프로젝트를 옮길 때 다른 점이므로 여기 적는다.

### 7.3 셰이더와 쿠킹

- **정점 입력 `RenderTargetQuad`.** StaticMesh 정점 입력의 변형이다(입자 메시, 스플라인 메시와 같은 방법). 정점 버퍼 대신 `SV_VertexID`로 사각형을 만든다. 물체 행은 GPU Scene 대신 셰이더가 만드는 단위 행이다. 바운드는 대상의 크기, custom primitive data는 0, 행의 표시와 그룹과 거리 한계도 0이다.
  - 행을 읽는 자리는 정점 단계와 픽셀 단계에 하나씩이다(`StaticMeshVertexInput.rsh`). 둘 다 바꾸고, 인스턴스 번호 버퍼를 읽는 `GetVertexInputInstanceIndex`와 UV 채널 수(`MeshDraw.texCoordCount`)도 지나친다.
  - 스플라인 메시처럼 `STATIC_MESH_INSTANCE_GROUP`은 0이고 `MATERIAL_SUPPLY_INSTANCE_GROUP`을 정의하지 않는다. 라이트맵(`STATIC_LIGHTING_POLICY`)과 속도(`VERTEX_INPUT_PREVIOUS_POSITION`)의 매크로도 정의하지 않는다.
- **pass 타입 `RenderTargetQuadVertex`와 `RenderTargetQuadPixel`.** 셰이더 파일은 `BasePass/RenderTargetQuadPass.rsf`다. 머티리얼 조건은 영역이 Surface나 UserInterface인 것이다.
- **영역마다 공급이 다르다.** Surface는 지형 grass map과 같이 `MeshPassCommon.rsh`와 `MaterialPassSupply.rsh`를 쓴다. UserInterface는 같은 정점 셰이더에, 픽셀 쪽은 `MATERIAL_SUPPLY_USER_INTERFACE`와 UI의 공급(`Ui/UiMaterialSupply.rsh`)을 쓴다. 두 공급은 같은 이름의 함수를 정의하므로 한 permutation에 하나만 들어간다. UI 공급이 읽는 root constant는 이 pass가 대상의 크기로 채운다.
- **짝.** 이 정점 입력은 이 두 타입하고만, 두 타입은 이 정점 입력하고만 짝이 된다.
- **용도.** 머티리얼의 Usage에 `RenderTargetQuad`를 켠다. 켠 머티리얼만 이 조합을 쿠킹한다. UE의 타일은 StaticMesh 용도(기본값이 켬)의 셰이더를 쓰므로 거의 모든 머티리얼로 그릴 수 있지만, Rocks에서는 모든 머티리얼에 쓰지 않는 조합이 하나씩 는다. 실행 중에 부르는 코드만 아는 용도라 레벨에서 유도할 수도 없다. 켜지 않은 머티리얼로 그리면 설정의 이름을 적은 Error가 난다.
- 메시에 쓰지 않는 머티리얼은 StaticMesh 용도를 끄면 메시 셰이더를 쿠킹하지 않는다. 그 용도는 기본값이 켬이라 이 용도를 켜는 것만으로는 빠지지 않는다. UserInterface 영역은 UI pass와 이 pass를 갖는다.
- 엔진 기본 머티리얼은 이 용도를 켜지 않는다. 컴파일하지 못한 머티리얼을 대신하지 않기 때문이다. 잘못된 그림을 대상에 남기는 것보다 오류로 끝내는 편이 낫다.

이 머티리얼을 막거나 더 쿠킹하는 자리와 고칠 것:

| 자리 | 고칠 것 |
| --- | --- |
| `MaterialPassShouldCompile` | 두 타입에 전용 필터를 준다. 지금은 아는 정점 입력과 Surface만 받는다 |
| 정점 입력의 공용 필터(메시 입력) | 두 타입을 뺀다. 새 입력은 자기 필터를 갖는다 |
| `MaterialBundlePasses` | 영역 검사보다 앞에 새 입력의 갈래를 둔다. 두 타입만 있으면 완전하다 |
| `RendererSupportsMaterial` | UserInterface를 거절한다. 이 pass는 영역을 따로 보는 판정을 쓴다. 다른 자리의 판정은 그대로다 |
| `RenderMaterialTable`의 완전 판정 | `quadComplete`와 `quadReady`를 더한다. 이 입력만 가진 머티리얼이 "컴파일 중"이나 불완전으로 남지 않는다 |
| `PrepareMaterial` | 메시도 지형도 아닌 머티리얼의 갈래를 더한다 |
| 지형 조합의 `UseOnlyVertexInput` | `RenderTargetQuad`도 끈다. 그러지 않으면 이 용도를 켠 부모의 지형 조합마다 사각형 셰이더를 쿠킹한다 |

### 7.4 프레임에 싣기

지형 grass map(Renderer 55.7절)과 비슷한 틀이지만, 그리기는 되풀이하면 결과가 달라지므로 순서와 다시 보내기의 규칙이 다르다.

- **줄.** `RenderTargetDrawQueue`가 요청을 순서대로 갖는다. 요청은 그리기나 `Clear`다. 번호는 프로세스 전체에서 하나씩 오른다. 한 lane이 여러 World의 통지를 번호로 가르기 때문이다. packet에는(`RendererFramePacket::targetDraws`) 번호, 대상의 handle과 크기, 형식, mip 설정, `RenderMaterialId`, 시간이 든다. packet이 거부되면 다음 packet이 다시 싣는다.
- **보내기 전에 보는 것.** 앞에서부터 차례로 보고, 기다려야 하는 요청을 만나면 거기서 멈춘다. 런타임 머티리얼은 렌더 캐시가 마지막 값을 담았는지(`CheckLatest`)까지 본다. 다시 쓰는 사본은 새 텍스처를 읽는 동안 앞 요청의 텍스처를 그대로 갖고 있어서, 준비됐다고만 보면 옛 그림을 그린다. 실패했으면 그 요청을 오류로 끝내고 다음으로 간다.
- **자기를 읽는 머티리얼**은 게임 쪽에서 대상의 정체로 견준다(머티리얼이 읽는 render target과 텍스처 에셋의 목록). handle로만 견주면 모양을 막 바꾼 대상을 놓친다. 렌더 lane도 handle로 한 번 더 본다.
- **`NotReady`와 다시 보내기.** 렌더 lane에서 셰이더나 텍스처가 준비되지 않은 요청은 `NotReady`로 돌아온다. 결과는 몇 프레임 뒤에 오므로 그 사이에 더 뒤의 번호를 실은 packet이 이미 갔을 수 있다. 순서는 두 규칙이 지킨다.
  1. 렌더러가 장면마다 막힌 번호 k를 기억하고, k보다 큰 번호를 모두 `NotReady`로 돌려준다. k가 다시 오거나, packet이 싣는 "살아 있는 가장 작은 번호"가 k보다 커지면 푼다. k가 이미 정해져 있으면 더 작은 번호만 바꾼다.
  2. 줄은 `NotReady`를 하나라도 받으면, 보낸 요청의 결과가 모두 올 때까지 아무것도 싣지 않는다. 다 오면 가장 작은 번호부터 순서대로 다시 싣는다.

  규칙 1만으로는 부족하다. k의 결과를 받은 게임이 k와 새 번호 k+3을 함께 보내면, 아직 돌아오는 중인 k+1과 k+2보다 k+3이 먼저 그려진다.
- **막음은 프레임을 끝낼 때 정한다.** 장면을 기록하지 못했거나 pass를 넣지 못한 요청도 `NotReady`가 되기 때문이다. 그래프에 넣었는데 실행되지 않은 pass(`executed == false`)도 `NotReady`이고 막는다. 아무것도 그리지 않았으므로 다시 해도 된다.
- **취소한 요청.** 보내지 않았으면 줄에서 뺀다. 보냈으면 `done`만 버리고 결과가 올 때까지 남는다. 그렸으면 쓰기를 끝내고(내용 번호가 오른다), `NotReady`면 그때 뺀다.
- **잃은 통지.** 다시 보내지 않는다. 그렸는지 알 수 없어서, Additive를 두 번 그릴 수 있다. 대상을 쓴 것으로 치고 쓰기를 끝낸 뒤 요청은 `Destroyed`로 끝난다.
- **모양이 바뀜.** 요청은 부를 때의 대상의 판을 기억한다. 보낼 때와 결과를 받을 때 견주고, 다르면 `StaleHandle`이다. 이때 쓰기를 끝내지 않는다. 새 판은 아직 아무도 쓰지 않았다.
- **그래프.** 장면의 그래프에서 view보다 먼저, 요청마다 raster pass 하나다. 장면을 읽는 다른 준비(cone tracing의 voxel 만들기, 라이트맵이나 grass map)보다도 앞이다. 뒤에 두면 그 pass들이 앞 프레임의 내용을 읽는다. 대상은 `ImportTexture`로 넣고 load는 Load다. 같은 handle의 import는 하나로 묶이므로(5.3절) 뒤 요청과 view가 결과를 읽는다. `Clear`는 mip과 층을 모두 지운다. view가 없는 packet도 그린다.
- **mip.** `autoGenerateMips`인 대상은 같은 대상에 이어지는 요청 묶음이 끝날 때마다 `AddGenerateMipsPass`를 넣는다. 다른 대상에 그리는 다음 요청이 새 mip을 읽는다.
- **결과.** 요청마다 통지 하나다. 표시는 `EncodeRenderTargetDrawTag`로 만든다. grass map과 읽기의 표시와 섞이지 않는다.
- **값 사본.** 런타임 머티리얼의 사본은 줄이 부모마다 모아 둔다. 요청이 끝나면 사본의 값을 모두 지운다(`ClearAll`). 지우지 않으면 사본이 읽던 render target의 사용자로 남는다. 다음 요청이 `CopyValues`로 다시 채운다. 120 프레임 동안 쓰지 않은 사본은 놓는다. 머티리얼에 없는 값의 Warning은 원본 머티리얼로 한 번만 남기고, 사본에서는 남기지 않는다.
- 요청이 끝날 때까지 줄이 대상과 머티리얼의 사용자다. 그래서 그리기를 부른 뒤 곧바로 대상을 놓아도 그림은 그려진다. 읽는 쪽이 없으면 그 뒤에 지워진다.
- 렌더 세션이 크게 고치는 파일(`RendererGpu`, `Renderer`, `RendererShaderParameters.h` 등)에는 호출과 멤버만 더한다. 구현은 `RendererTargetDraws.cpp`에 둔다.

### 7.5 단계와 시험

| 단계 | 내용 |
| --- | --- |
| RT6a | 정점 입력, pass 타입, 용도와 쿠킹, 7.3절의 판정 |
| RT6b | 줄, packet, 그래프 pass, 결과 |
| RT6c | 화면 자체 시험 |

RT6a의 시험:

- 셰이더 컴파일: 블렌드와 영역마다, 백엔드 넷. 받지 않는 영역은 만들지 않는다.
- 이 용도만 켠 Surface 머티리얼은 메시 pass가 없고 판정이 "그린다"이다. UserInterface와 이 용도를 함께 켠 것도 같다.
- 이 용도를 켠 부모의 지형 조합은 사각형을 쿠킹하지 않는다. 다른 정점 입력에 새 타입이 붙지 않는다.

RT6b의 시험:

- 순서: 세 packet이 떠 있을 때 첫 번호가 `NotReady`(새 번호를 그 사이에 더함), 그 번호를 취소, 장면 기록 실패, 실행되지 않은 그래프, 거부된 packet.
- 취소: 보낸 요청이 그려진 경우(내용 번호가 오르고 `done`은 없다)와 돌아온 경우. 통지를 잃은 Additive는 두 번 그리지 않는다.
- 대상: 보낸 뒤 결과 전에 모양을 바꿈, 두 World가 한 에셋에 그림, 그린 직후 놓음(120 프레임을 기다리지 않고 사용자가 0), 연결을 뗌.
- 자기를 읽는 머티리얼: 에셋, 런타임 값, 모양을 바꾼 직후.
- 값: 한 틱에 scalar와 텍스처가 모두 다른 두 그림, 읽는 중인 텍스처나 실패한 텍스처로 다시 채운 사본, 없는 값을 가진 머티리얼로 여러 번 그려도 Warning 하나.
- 결과가 오지 않은 동안의 `Upload`는 `Busy`, `done` 안에서 부른 `DrawMaterial`, view가 없는 packet의 시간, mip 묶음의 수.

RT6c의 시험(픽셀 값):

- 상수, 가로와 세로가 다른 대상의 비대칭 무늬, UV 채널 1 이상, 텍스처, UI 머티리얼과 UI 채널 2–4.
- 블렌드마다 0도 1도 아닌 알파 위에 그린 색과 알파. UI Additive는 a = 0.5로 본다.
- Masked가 버린 픽셀, 65504를 넘는 값, sRGB 대상의 블렌드, 양면과 Fresnel, WPO로 옮긴 사각형.
- 물체 위치와 바운드 노드. GPU Scene의 0번 행에 단위가 아닌 물체를 둔다. 행을 읽는 자리가 남아 있으면 드러난다.
- 앞 그림과 그 낮은 mip을 읽는 두 번째 그림, 같은 프레임의 view가 읽는 값.

## 8. 에디터

- 텍스처 편집기가 이 타입도 연다. 압축 결과 대신 GPU 텍스처를 그대로 보인다. 처음에는 clear 색이다. mip, 층, 면, 노출은 지금 조작 그대로다. 정수 형식은 미리 보기 셰이더가 이미 따로 읽는다.
- 창을 열 때 알파 채널은 끈다. 장면을 담은 대상의 알파는 덮은 정도가 아니라서 그림이 투명하게 보인다(UE `InitTextureEditor`).
- 세부의 정보 행에는 가져온 크기와 원본 형식이 없다(원본이 없다).
- 콘텐츠 브라우저의 미리 보기 그림은 텍스처와 같은 길로 그린다(UE `UTextureThumbnailRenderer`도 같다). 에디터의 GPU 텍스처이므로 보통은 clear 색이다. 크기는 글로 쓰지 않는다.
- **정적 텍스처로 바꾸기.** 8.1절.
- **파일로 내보내기.** 8.2절.

### 8.1 정적 텍스처로 바꾸기

콘텐츠 브라우저에서 render target을 고르고 오른쪽 단추 메뉴의 "Create Static Texture"를 누르면 같은 폴더에 `<이름>_Tex`를 만든다. 이름이 차 있으면 다음 빈 이름을 쓴다. 여럿을 골랐으면 하나씩 만든다. 종류가 다른 render target을 함께 골라도 된다: 종류 넷을 묶는 추상 종류(`RenderTargetTexture`, `AssetKindDesc::isAbstract`)의 메뉴에 항목이 있고 종류 넷의 메뉴가 물려받는다. 되돌리기 한 번에 하나가 없어진다(에셋 만들기의 규칙 그대로다).

- 타입은 2D → `Texture2D`, 배열 → `Texture2DArray`, cube → `TextureCube`, volume → `VolumeTexture`다.
- 내용은 그 순간 GPU에 있는 값이다. 에셋을 고친 뒤 저장하지 않았으면 고친 모양의 것이고, 아무도 그리지 않았으면 clear 색이다.
- 이미지(층, 면, 깊이)는 한 틱에 모두 요청한다. 프레임을 나누면 레벨이 프레임마다 그리는 대상에서 층마다 다른 때의 값이 섞인다. 그래서 읽는 동안 텍스처 하나 크기의 CPU 메모리를 더 쓴다.
- 요청은 몇 프레임 뒤에 끝난다. 그동안 셸이 프레임을 계속 돌리게 하고, 끝나면 에셋을 만든다. 프로젝트를 바꾸거나 에디터를 끝내면 남은 요청은 버린다.
- mip 0만 옮기고 새 텍스처는 mip을 만들지 않는다(`NoMipmaps`). UE의 메뉴도 `CTF_AllowMips` 없이 만들어 mip이 하나다. 필요하면 텍스처 편집기에서 켠다. 필터, 주소, 텍스처 그룹은 옮기지 않고 새 텍스처의 기본값이다(UE `ConstructTexture`도 같다).
- 텍스처 빌드가 받지 않는 크기(268,435,456 texel, 모든 층을 더한 수)를 넘으면 읽기 전에 `CapacityExceeded`로 끝난다. 읽으면 모든 이미지가 메모리에 오르기 때문이다.
- 엔진 콘텐츠의 폴더에는 만들 수 없다. 읽기 전에 알린다.

원본 형식은 값을 잃지 않는 것으로 고른다. 압축 설정은 UE와 같다(`UTextureRenderTarget::UpdateTexture`: R16f와 R32f는 HalfFloat, 그 밖의 float는 HDR, 나머지는 Default).

| render target | 원본 형식 | 압축 | sRGB |
| --- | --- | --- | --- |
| R8 | G8 | Default | 끔 |
| RG8 | RGBA8(B 0, A 255) | Default | 끔 |
| RGBA8 | RGBA8 | Default | 끔 |
| RGBA8Srgb | RGBA8 | Default | 켬 |
| R16Float | R16F | HalfFloat | 끔 |
| RG16Float | RGBA16F(B 0, A 1) | HDR | 끔 |
| RGBA16Float | RGBA16F | HDR | 끔 |
| R32Float | R32F | HalfFloat | 끔 |
| RG32Float | RGBA32F(B 0, A 1) | HDR | 끔 |
| RGBA32Float | RGBA32F | HDR | 끔 |
| RGB10A2 | RGBA16 | Default | 끔 |
| R32Sint, R32Uint | 받지 않는다 | | |

R8은 원본이 회색 하나라서 텍스처의 색 채널 셋이 모두 R이고 알파는 1이다. render target은 R에만 값이 있다. UE도 같다.
RGB10A2는 채널을 `round(v * 65535 / 1023)`(알파는 `v * 21845`)으로 넓힌다.

### 8.2 파일로 내보내기

같은 메뉴의 "Export to File..."이다. 하나를 골랐고 앞의 내보내기(읽기부터 저장 창까지)가 끝났을 때 켜진다. 2D render target에만 있다. UE는 cube를 `.hdr`로도 쓰는데, Rocks에는 HDR 인코더가 없다. 배열, cube, volume은 정적 텍스처로 바꾼다.

- R8, RG8, RGBA8, RGBA8Srgb는 8 bit PNG, RGB10A2는 16 bit PNG다. R8은 회색 PNG이고 RG8은 B 0, A 255를 채운다. 값은 그대로 쓴다: sRGB 형식은 이미 인코딩된 byte이고, 선형 형식은 선형 값이 그대로 들어간다(UE의 파일 내보내기도 감마를 바꾸지 않는다).
- float는 EXR이다. 채널은 있는 것만 쓴다(R, RG, RGBA). 16 bit는 half, 32 bit는 float이고 압축은 Zip이다. UE는 RGBA16f와 RGBA32f만 EXR로 쓰고 나머지 float를 8 bit PNG로 줄인다. Rocks는 줄이지 않는다.
- 파일 형식은 render target의 형식이 정하고 사용자는 고르지 않는다. 대화상자의 필터는 그 하나다. 다른 확장자를 써도 확장자를 바꾸지 않고 그 이름에 쓴다.
- 먼저 읽고 나서 대화상자를 연다. 형식을 알아야 필터를 정할 수 있고, 항목을 누른 때의 내용이 파일이 된다. 파일은 다 쓴 뒤에 이름을 바꿔 넣으므로 실패해도 있던 파일이 남는다.
- 대화상자의 부모 창은 메뉴를 연 브라우저의 창이다. 그 창을 알도록 에셋 문맥 메뉴의 문맥(`AssetContextMenuContext`)에 메뉴를 연 요소를 더한다.

### 8.3 막힌 경우와 알림

- 정수 형식은 읽기 전에 받지 않는다고 알린다. 메뉴를 열 때는 에셋을 읽지 않으므로 항목은 켜져 있다.
- 끝나면 만든 에셋 이름이나 파일 이름을 알린다. 실패하면 까닭과 Output Log 링크를 알린다. 실패는 셸이 장면을 그리지 않음(`NotReady`), 렌더 캐시가 만들지 못함(그 오류), 에셋 만들기와 파일 쓰기의 오류다.
- 전용 서버와 명령줄 도구에는 이 메뉴가 없다.

## 9. 지형(TN15의 render target 몫)

5장과 6장이 있으면 지형 쪽은 다음이다. 세부는 지형 문서에 새 장으로 적는다.

| 기능 | 방식 |
| --- | --- |
| 높이와 weight 내보내기(에디터) | 병합된 CPU 값을 대상 형식으로 바꿔 `UploadRenderTarget`으로 올린다. 형식은 UE의 것에 G16 자리의 `R32Float`을 더한다. R16Float은 정수 높이를 2048 위에서 잃으므로 받지 않는다. RGBA16f도 R만 쓰면 똑같이 잃는다. 그래서 RGBA16f의 기본은 R·G에 8 bit씩 나눠 담기이고, R만 쓰기를 고르면 값을 잃는다고 알린다. weight 내보내기는 UE에서 없앤 것이지만 파일 내보내기와 짝이 맞게 한다 |
| 높이와 weight 가져오기(에디터) | 읽어 온 값을 고른 edit layer에 한 Transaction으로 쓴다. 자리는 지형의 최소 좌표부터다(UE의 끝 좌표 문제를 따르지 않는다). 지형보다 작으면 높이는 겹치는 만큼, weight는 거절이다(UE와 같다) |
| 실행 중 그리기(`RenderHeightmap`, `RenderWeightmap(s)`) | GPU에 있는 heightmap과 weightmap을 그래프 pass로 대상에 그린다. 회전한 영역과 여러 weight를 UE처럼 받는다 |
| 텍스처 패치의 render target 소스(15.10절에서 미룬 것) | 병합이 CPU에서 되므로, 내용이 바뀌면 읽어 온 값을 패치 이미지로 쓴다. 내용의 번호는 `FinishRenderTargetWrite`가 올린다 |

## 10. 단계

| 단계 | 내용 | 시험 |
| --- | --- | --- |
| RT1 | 에셋 타입 다섯, 형식, 값 검사, 쿠킹(샘플러 포함), 만들기 명령과 메뉴 | 필드와 쿠킹 왕복, 묶음 설정에서 푼 샘플러, 거절하는 값마다 하나(차원마다 크기 한계), 빌드 단계 건너뛰기, 텍스처 참조 칸에 넣기 |
| RT2 | 캐시의 만들기, `ClearRenderTexture`, 판 규칙(5.2절), `WriteTarget`, 머티리얼 쿠킹과 샘플링, 텍스처 편집기, 굽는 쪽의 오류 | 네 백엔드: 형식마다 모든 mip과 층의 clear 값, 형식마다 storage와 mip 지원, 크기 한계. 판: 저장과 크기 바꾸기가 겹침(두 순서), 틱마다 크기 바꾸기, 같은 desc의 편집이 내용을 지킴, 크기 바꾸기 실패, 실패한 저장 뒤의 크기 바꾸기, 만드는 중인 판에 저장이 들어감, 놓았다가 다시 잡기, 옛 packet의 handle, `Update` 전에 받은 handle, 크기를 바꾸는 동안 새 머티리얼, 만드는 중의 종료. 샘플러 종류(선형, sRGB), 정수 형식의 쿠킹 오류, 화면 확인 |
| RT3 | 쓰기, 올리기, 끝내기(내용 번호), 읽어 오기 | 네 백엔드: 사각형, mip, 층, 면, 깊이마다 올린 값이 그대로 돌아옴, volume 한 장의 크기. 한 틱에 그래프 쓰기·끝내기·읽기, 크기를 바꾼 틱의 쓰기, 내용 번호가 두 가지 머티리얼에 닿음, 취소, 읽는 중의 종료와 장치 손실 |
| RT4 | `AddGenerateMipsPass`, 필터, 그래프 밖 쓰기의 mip 작업, 같은 handle의 import를 하나로 묶기 | 짝수 크기는 UE 식의 값, 홀수 크기는 면적 평균, Nearest, 같은 프레임의 뒤 pass가 새 mip을 읽음, `UpToDate`면 그대로. 따로 import한 쓰는 쪽(compute queue와 graphics queue)과 읽는 쪽 사이의 전이와 기다림, 한 pass가 읽으면서 쓰면 거절 |
| RT5a | 실행 중 저장소, 런타임 머티리얼 연결 | 사용자 수, 다른 저장소의 번호, World 없는 저장소, 크기와 형식을 바꾸기 앞뒤의 머티리얼, 전용 서버의 `Unsupported` |
| RT5b1 | 정적 텍스처와 파일(8.1–8.3절) | 형식마다 texel 값과 원본 설정, PNG와 EXR을 다시 읽은 값, 차원마다 이미지 순서, 요청이 한 틱에 모두 나감, 읽는 중에 닫음, 같은 이름, 정수 형식 |
| RT5b2 | UI 브러시 | 크기 바꾸기 앞뒤의 UI 브러시 |
| RT6 | 머티리얼로 그리기. RT6a–RT6c로 나눈다 | 7.5절 |
| TN15r1–r3 | 9장: 에디터 가져오기·내보내기, 실행 중 그리기, 패치 소스 | 내보내고 가져오면 높이가 같음(R·G에 나눈 형식과 R32Float, RGBA32Float), R만 쓴 RGBA16f의 경고, 최소 좌표가 0이 아닌 지형, 회전한 영역 |

순서는 RT1 → RT2 → RT3 → TN15r1 → RT4 → RT5a → TN15r2 → TN15r3 → RT5b1 → RT5b2 → RT6이다. Plume(PU10)은 RT1–RT5a를(UE처럼 포트의 기본 대상이 실행 중에 만든 render target이다), scene capture(CM9)는 RT1–RT2를 기다린다.

## 11. 리뷰에서 정한 것

1. 캐시 하나에 만들기 길을 더해도 `Shutdown`은 그대로 맞다. 판 규칙은 그대로면 깨지므로 5.2절의 규칙 일곱을 더했다.
2. 실행 중 저장소는 World에 매지 않는다(6장).
3. 저장하지 않은 값은 RocksStrata 50장의 편집본으로 이미 온다(5.2절).

## 12. 개정

- 개정 1(2026-12-26): 첫 판. Plume(정수 형식, storage 표시, mip, 크기 바꾸기, 읽어 오기)과 Components(2D와 cube, clear 색, 실행 중 만들기, 여러 view의 쓰기)의 요구, Rendering의 조언(용도 조합, import한 자원)을 반영했다.
- 개정 2(2026-12-26): 리뷰 반영. 판 규칙과 `WriteTarget`의 수명, 쓰기·mip·읽기의 순서, 내용 번호, 올리기를 장치 함수로 넓힘, 쿠킹 결과의 샘플러, 타입을 보는 코드의 목록(4.4절), World에 매이지 않은 저장소. UE 사실 정정: `TargetGamma`, 파일 내보내기, 배열·cube·volume의 기본값, mip 주소. 결정 RTD9, RTD10을 더했다.
- 개정 3(2026-12-26): Plume의 답을 반영했다. 실행 중에 형식도 바꾼다(`Reshape`), 게임 lane에서 모양을 묻는 함수, 정수 형식의 원자 능력, mip 필터 인자를 넓힐 자리, RT5를 a와 b로 나눔. 쿠킹한 샘플러의 자리(`platformData.sampler`)를 정했다.
- 개정 4(2026-12-26): RT1 코드를 썼다. 함께 쓸 수 없는 조합을 어디서 막는지 바로잡았다: 편집은 범위와 `srgb`만 정리하고, 쿠킹과 만들기가 오류를 낸다. 메모리 경고 줄은 텍스처 편집기의 세부 배치와 함께 RT2로 옮겼다.
- 개정 5(2026-12-26): RT1 리뷰 반영. `HideFields`를 Inspector가 읽지 않던 것(EditorMetadata 2.12절의 소비 쪽이 없었다)과, 에디터의 저장이 설정 정리 hook을 부르지 않던 것을 고쳤다. 저장 직전의 정리는 모든 에셋 타입에 걸린다(MaterialEditor 5.4절). 만들기 메뉴는 UE처럼 2D만 바로 보이고 나머지 셋은 "Render Target" 제목 아래에 모인다(RocksStrata 33.12절 10). 5.1절에 `Device::SetTextureSampler`를 더했다.
- 개정 6(2026-12-26): RT2의 캐시 코드를 썼다. 다시 저장한 에셋은 다음 판의 자리가 아니라 따로 읽고, lease는 판이 아니라 항목이 갖는다(5.2절 4). `refreshing`은 다시 저장한 경우에만 참이다. 버린 판이 놓기 대기 줄에 들어간 수를 `PublishNext`가 알린다. RT4 전의 `autoGenerateMips`는 만들되 Error를 남긴다.
- 개정 7(2026-12-26): RT2의 나머지를 썼다. 머티리얼 쿠킹은 render target을 차원이 같은 텍스처로 받고, sRGB와 주소는 필드에서 읽는다(`ReadRenderTargetAddress` — 에디터 객체의 `platformData.sampler`는 기본값이다). 정수 형식은 `MaterialTextureFacts::integerFormat`으로 번역이 거절하고, 쿠킹 뒤에 형식이 바뀐 경우는 `ReadsAsFloat`로 렌더 캐시가 빈 텍스처와 Error로 막는다. 텍스처 편집기와 미리 보기 그림이 네 타입을 받는다. 미리 보기 그림에 크기 글을 넣지 않기로 했다(UE도 없다). 굽는 쪽의 이유(IGN034 5)를 더했다. GLES의 float 렌더 타깃은 ES 3.2 core라 확인할 것이 없다.
- 개정 8(2026-12-26): RT2 리뷰 반영과 RT3의 장치 계층. 정수 형식의 clear를 백엔드의 float → 정수 바꾸기에 맡기면 범위 밖의 값과 NaN이 백엔드마다 달라 `ResolveClearColor`를 두었다. 실행 중 모양만 실패했는데 `refreshFailed`가 참이라 지형 풀이 멈추던 것과, 저장이 실패한 뒤에 만든 판이 `refreshing`이 아니던 것을 고쳤다(5.2절 6). 샘플러를 장치에 넘기지 못하면 다음 갱신에 다시 한다. 정수 형식의 텍스처를 알리는 Error는 그 형식인 동안 머티리얼의 칸마다 하나다. 편집기의 미리보기가 정수 cube를 면이 층인 2D 배열 view로 보인다. 메모리 경고 줄은 함께 쓸 수 없는 설정에서도 크기를 보인다. 장치의 `UpdateTextureRegion`과 `RequestReadback`이 render target의 mip과 층을 받고, lane의 읽기를 취소할 수 있다.
- 개정 9(2026-12-26): RT3의 나머지를 썼다. 올리기, 지우기, 쓰기의 끝(내용 번호), 읽어 오기(`RenderTargetReadQueue`), `RenderTargetToLinear`다. packet이 없는 틱의 읽기는 연결이 아니라 캐시의 `Update`가 올린다(연결이 없는 호스트에서도 된다). 머티리얼이 읽는 render target을 그래프에 선언하는 일을 RT6에서 RT4로 옮겼다: mip pass와 Plume의 async compute 쓰기가 같은 프레임에 읽히려면 먼저 있어야 한다.
- 개정 10(2026-12-26): RT3 리뷰 반영. 크래시와 수명 결함은 없었다. 내용 번호가 광원의 텍스처(rect light 소스, sky light와 반사 capture의 지정 cube)에도 닿게 했다. 잔디 맵은 따라가지 않는다고 적었다. 거부된 packet은 읽기를 올리지 않고, 버린 통지와 크기가 다른 결과도 요청을 끝낸다(5.5절). 교체에 실패해 내용을 놓은 머티리얼은 값 갱신을 조용히 지나친다(프레임마다 Error를 남기던 것). 장치: Vulkan의 staging 올리기가 다른 백엔드처럼 render target과 깊이를 거절하고, GLES의 읽기가 기록 중을 먼저 본다. Metal의 volume·배열 복사에 이미지 간격을 준다(Mac에서 확인하지 않았다).
- 개정 11(2026-12-27): RT4의 설계를 고쳤다. 렌더러는 머티리얼 텍스처를 이미 pass마다 선언한다. 개정 9가 틀렸다. 모자란 것은 같은 handle을 따로 import한 쓰는 쪽과 읽는 쪽을 잇는 일이라, 그래프가 import를 하나로 묶는다. 그래프 밖 쓰기의 mip은 packet이 아니라 lane 작업이 만든다(5.4절). 무게가 0인 texel을 읽지 않게 했다.
- 개정 12(2026-12-27): RT5a의 설계를 정했다. 실행 중 render target의 GPU 텍스처는 따로 두지 않고 `TextureRenderCache`의 항목으로 한다. 5장의 규칙이 한 벌로 끝난다. World의 창구 `RenderTargetScene`을 더했고, 머티리얼의 값이 저장소의 사용자가 된다. UE 소스를 확인해 샘플러의 기본 주소를 Clamp에서 Wrap으로 고쳤다(2D와 배열).
- 개정 13(2026-12-27): RT4 리뷰 반영. GPU 쪽 결함은 없었다. 그래프 밖의 mip 만들기가 전이를 장치의 암묵 전이에 맡기던 것을 명시로 바꿨다. import를 묶으면서 자기 출력을 읽는 후처리 머티리얼과 sprite가 view 전체를 실패시키게 된 것을 막았다(5.3절). mip이 있는 render target도 view의 출력이 된다. 실패를 대상마다 따로 기억한다.
- 개정 14(2026-12-27): RT5a 리뷰 반영. 수명 결함은 없었다. World의 창구가 같은 캐시를 쓰는 다른 World의 번호를 받던 것을 막았다. 떼었다가 곧바로 다시 붙이면 옛 내용이 남을 수 있던 것을 clear 색으로 되돌린다. 쓰기 전에 모양을 바꾸면 GPU 텍스처를 만들지 않고 장치가 할 수 있는지만 본다. 캐시가 닫힌 뒤의 번호는 `NotFound`가 아니라 `ShuttingDown`이다. 할당에 실패해 만들지 못한 것은 에셋처럼 모양이 바뀔 때까지 다시 하지 않는다(그대로 둠).
- 개정 15(2026-12-27): RT5b를 둘로 나눴다. UI 브러시는 UI의 코드와 닿아서 뒤로 둔다. 정적 텍스처와 파일 내보내기의 세부를 8.1–8.3절에 정했다. 이미지는 한 틱에 모두 요청한다. 파일 내보내기는 2D만이다.
- 개정 16(2026-12-27): RT5b1 리뷰 반영. 수명 결함은 없었다. 종류를 섞어 고르면 항목이 없던 것을 추상 종류의 메뉴로 고쳤다. 텍스처로 빌드할 수 없는 크기와 정수 형식, 엔진 폴더를 읽기 전에 막는다. 정적 텍스처의 mip을 UE처럼 끄고, 이 문서가 UE의 mip을 잘못 적은 것을 바로잡았다. 내보내기는 한 번에 하나다. 드라이브의 루트에 저장하면 폴더를 잘못 기억하던 것을 고쳤다.
- 개정 17(2026-12-27): 7장(머티리얼로 그리기)의 세부를 적었다. 요청을 줄에 넣어 순서대로 그리고, 런타임 머티리얼은 부른 때의 값으로 그린다. 용도는 머티리얼의 Usage로 켠다. 알파는 UE와 달리 덮은 정도다. 단계를 RT6a–RT6c로 나눴다.
- 개정 18(2026-12-27): RT6 설계 리뷰 반영. `NotReady`가 섞이면 뒤 요청이 먼저 그려질 수 있던 순서 규칙을 고쳤다(보낸 것이 다 돌아온 뒤에 다시 보낸다). 보낸 요청의 취소와 잃은 통지를 정했다: 다시 그리지 않는다. UserInterface의 공급과 UV 채널을 따로 적었다. 이 머티리얼을 막는 자리 일곱을 적었다(7.3절). 다시 쓰는 사본이 앞 요청의 텍스처로 그리지 않게 한다. 블렌드 상태를 명시했고, Thin Translucent는 투과를 따르며 Colored Transmittance는 아직 받지 않는다. 시간은 부른 때의 값이다.
