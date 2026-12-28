# 범위·UE 사실·결정

[Render target 텍스처 설계](README.ko.md)의 일부.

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
| RTD16 | 여러 쓰기와 읽기를 잇는 묶음(`BeginGroup`·`EndGroup`)을 창구에 둔다. 요청마다 순서를 적는 목록을 따로 만들지 않는다 | 묶음 안에서 부르는 스크립트가 보통의 그리기 함수를 그대로 쓴다 |
