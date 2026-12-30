# 가상 텍스처 — 4. 공용 기반: GPU 자원과 피드백

[목차](README.ko.md)

## 4.1 먼저 필요한 것

아래 층에 없던 것 넷이다. 셋은 단계 VT0에서, 복사로만 채우는 텍스처는 VT2에서 더했다. 각 모듈의 문서에도 기록한다.

### 텍스처의 일부 복사(Graphics)

`CommandContext::CopyTexture`는 텍스처 전체만 복사한다. 사각형 하나를 옮기는 명령을 더했다(VT0a, 구현함).

```cpp
struct TextureCopyRegion {
    uint32 sourceMip = 0;
    uint32 sourceSlice = 0;
    IntVec2 sourceOffset;
    uint32 destinationMip = 0;
    uint32 destinationSlice = 0;
    IntVec2 destinationOffset;
    IntVec2 size;      // 원본의 texel 단위
};
virtual Result<void> CopyTextureRegion(TextureHandle destination, TextureHandle source,
                                       const TextureCopyRegion& region) noexcept = 0;
```

- 두 형식이 같거나, sRGB 짝이거나, **원본의 정수 texel 하나와 대상의 압축 블록 하나가 같은 byte**일 때 된다: `RG32Uint` 또는 `RGBA16Uint` → 8 byte 블록(BC1·BC4·ETC2 RGB·EAC R11), `RGBA32Uint` → 16 byte 블록(BC2·BC3·BC5·BC6H·BC7·ETC2 RGBA·EAC RG11·ASTC). 이때 대상의 위치는 블록의 배수이고, 덮는 크기는 원본 texel 수 × 블록 크기다. 블록을 texel로 꺼내는 반대 방향은 쓰는 곳이 없어 받지 않는다.
- 정수 texel을 옮기는 블록은 대상 mip 안에 온전히 들어가야 한다. 블록보다 작은 mip은 대상이 될 수 없다. 끝이 잘린 블록의 규칙이 backend마다 달라 넓은 쪽을 약속하지 않는다. 풀은 mip이 없고 타일이 블록의 배수라 걸리지 않는다.
- 압축 형식끼리는 위치가 블록의 배수이고, 크기는 블록의 배수이거나 원본과 대상 모두 mip 끝에 닿아야 한다.
- 3D, MSAA, 깊이, 같은 텍스처, view, 지금 패스의 attachment(다른 mip이어도)는 `InvalidArgument`다. 되돌린 handle은 `StaleHandle`이다. 규칙은 `CheckTextureCopyRegion` 하나이고 모든 backend가 부른다.
- D3D12는 `CopyTextureRegion`, D3D11은 `CopySubresourceRegion`, Vulkan은 `vkCmdCopyImage`, GLES는 `glCopyImageSubData`를 쓴다. Metal은 형식이 다르면 버퍼를 거친다. GLES는 `RG32Uint`를 저장 이미지로 쓸 수 없어 64 bit 블록에 `RGBA16Uint`를 쓴다.
- cap은 `DeviceFeatures::textureRegionCopyReinterpret`이고 지금은 다섯 backend 모두 참이다. 거짓인 장치에서 정수 texel → 블록은 `Unsupported`이고 풀을 압축하지 않는다. OpenGL은 형식 짝마다 다르다: ES 3.2를 만들지 못해 데스크톱 GL로 돌면 ETC2·EAC·ASTC가 복사 호환 표에 없어 `Unsupported`이고(BC는 된다), BGRA 저장소와 그 sRGB 짝도 그렇다.
- 렌더 그래프의 도우미는 `AddCopyTextureRegionPass`(`RenderGraph/CopyTextureRegionPass.h`)다. 원본은 복사 읽기, 대상은 복사 쓰기로 선언하고, 대상의 나머지 내용은 남는다. 한 pass가 사각형 여럿을 옮긴다.
- 시험: `TextureCopyRegion_*`(규칙), `CopyTextureRegionPass_*`(그래프), Sandbox `TextureCopyRegionSelfTest`(실제 장치, 10.2절).

### 복사로만 채우는 텍스처(Graphics)

풀은 블록 압축 형식이라 렌더 타깃도 저장 이미지도 될 수 없고, `TextureUsage::Sampled`는 만들 때 픽셀 전체를 받는다. `TextureUsage::CopyDestination`을 더했다(VT2, 구현함 — [RenderBase 4.4절](../RenderBase/04-Prerequisites.ko.md)). 초기 픽셀이 없고, 셰이더가 읽고, 복사로만 채운다. 압축하지 않는 풀도 같은 용도로 만든다. 그리는 쪽의 길이 하나가 된다.

### 머티리얼에 따라 필요한 셰이더 기능(ShaderCore)

픽셀 셰이더가 저장 이미지를 쓰려면 셰이더 타입이 `requiredFeatures`에 `ShaderFeaturePixelStorage`를 적어야 한다. 그러면 그 기능이 없는 형식에서 타입 전체가 빠진다. base pass는 빠지면 안 된다.

`ShaderTypeDesc`에 `materialFeatures`를 더했다(VT0b, 구현함 — [ShaderSystem 16.5절](../ShaderSystem/16-LaterStages/16.05-MaterialBundles.ko.md) SSD105). (머티리얼 사실, 정점 입력, permutation, 형식 사실) → 기능 bit인 함수이고, 없으면 0이다. 조합을 늘어놓을 때 결과를 조합에 기록하고, 컴파일 job과 라이브러리 항목이 모두 그 기록을 읽는다. 실행 중의 확인(`ShaderSet::RuntimeFeaturesSupported`)은 항목의 값을 본다. base pass 계열은 "머티리얼이 피드백을 쓰고 형식이 픽셀 저장을 지원함"일 때만 이 bit를 낸다.

피드백을 쓰는 셰이더에는 쓰지 않는 permutation을 함께 둔다. 이 차원은 가상 텍스처를 읽는 머티리얼에만 있다. 쓰지 않는 쪽을 고르는 경우는 둘이다. 셰이더 형식은 지원하지만 장치가 지원하지 않을 때 물체가 사라지지 않게 하는 길이다.

- 장치에 `pixelStores`가 없다.
- 픽셀 단계의 저장 이미지 수가 장치의 상한을 넘는다. layered base pass는 이미 하나를 쓴다. 색 대상과 합해서 세는 장치에서는 그 합도 본다(7.8절).

### GPU 블록 압축(셰이더)

`Compute/BlockCompressionBc.rsh`(BC1, BC3, BC4, BC5)와 `BlockCompressionEtc.rsh`(ETC2 RGB, ETC2 RGBA, EAC R11, EAC RG11)다([엔진 셰이더 4.21절](../EngineShaders/04-Areas/04.21-ComputeUtilities.ko.md)). 두 파일 모두 YCoCg로 바꿔 넣는 함수가 있고, 변환과 되돌리기는 `Color/ScaledYCoCg.rsh`에 있다.

- 입력은 4×4 texel(`float3`나 `float` 배열)이고 출력은 메모리에 놓이는 차례의 `uint2`(8 byte)나 `uint4`(16 byte)다. 8 byte 블록은 `SplitBlockWords`로 나눠 `RGBA16Uint`에, 16 byte 블록은 `RGBA32Uint`에 적는다. OpenGL ES에 `RG32Uint` 저장 이미지가 없어서다.
- 값은 텍스처에 저장되는 값이다. sRGB 형식에 넣을 색은 부르는 쪽이 먼저 sRGB로 바꾼다.
- 색 블록(BC): 주성분 축의 양 끝에서 시작해 최소제곱으로 두 번 고친다. 한 색 블록은 두 끝점을 1:2로 섞은 색에서 찾는다. 네 색 모드만 쓴다.
- 색 블록(ETC2): individual과 differential을 나누는 방향마다, 그리고 planar를 계산해 오차가 가장 작은 것을 쓴다. T와 H 방식은 만들지 않는다.
- 채널 블록(BC4, EAC): 값의 범위를 감싸는 끝점과 가장 가까운 index다. EAC는 표 열여섯과 배율 둘을 모두 해 본다. 8 bit로 정확한 한 값은 BC4와 ETC2 알파에서 그대로 남고, EAC R11은 11 bit로 반올림한다.
- YCoCg: 블록마다 색차의 배율 1, 2, 4를 골라 b에 넣는다. ETC2에서는 planar만 쓴다. ETC1 방식은 세 채널에 같은 값을 더해 배율을 깨뜨리기 때문이다.

잰 PSNR(dB)이다. D3D11 참조 장치(WARP)에서 압축하고 CPU 디코더로 풀었다. "화면"은 지형 스크린샷 둘(1920×1080), "한 색"은 무작위 색 4096 블록이다.

| 종류 | 한 색 | 화면 |
|---|---|---|
| BC1, BC3의 색 | 51.3 | 35.0–35.6 |
| BC3 YCoCg | 50.8 | 40.5–41.2 |
| BC4, BC5, BC3의 알파 | 오차 없음 | 40.4–41.8 |
| ETC2 RGB, RGBA의 색 | 47.9 | 34.9–35.6 |
| ETC2 YCoCg | 48.9 | 39.2–40.0 |
| EAC R11, RG11 | 77 | 41.5–42.4 |
| ETC2의 알파 | 오차 없음 | 42.1–42.7 |

약점: 멀리 떨어진 두 색이 texel마다 섞인 블록은 BC가 42 dB이고 ETC2가 16 dB다. T와 H 방식이 맡는 경우다.

## 4.2 페이지 테이블 텍스처

- 공간마다 `R32Uint` 2D 텍스처 하나이고 mip은 level 수와 같다. 크기는 타일 수를 2의 제곱으로 올린 것이다. adaptive는 11.2절의 정사각형이다.
- 고치기는 mip마다 pass 하나다. 3.3절의 목록을 인스턴스 사각형으로 그린다. 블렌드가 없고 인스턴스 순서가 곧 쓰는 순서다. compute shader는 겹치는 사각형의 순서를 지키지 못하므로 쓰지 않는다.
- 고칠 것이 없는 mip은 pass를 만들지 않는다.
- 만든 프레임에 모든 mip을 0으로 지운다.
- 목록 하나를 `R32Uint` 버퍼로 올리고 mip마다 앞쪽 `CountForMip`개를 그린다. 거친 페이지가 앞이라 mip이 올라갈수록 짧아진다. 정점 셰이더가 페이지와 mip으로 사각형을 구한다. 짧은 축 밖으로 나가는 부분은 viewport가 자른다.

## 4.3 풀 텍스처

- layer마다 2D 텍스처 하나이고 mip이 없다. 타일 간격은 타일 크기 + 테두리 × 2다.
- 타일은 정사각형에 가깝게 놓는다. 수는 설정한 크기에 드는 만큼이고, 텍스처 한 변의 한도, 항목의 자리 수(한 축 1024개), 고치기 목록이 typed 버퍼 하나에 드는 양(타일마다 고치기 넷)을 넘지 않는다.
- 형식은 2.4절이고, sRGB로 읽는 layer는 sRGB 형식으로 만든다. 복사 원본은 블록과 같은 크기의 정수 형식이라 색 변환이 없다.
- 용도는 `CopyDestination`이다(4.1절). 압축하지 않는 풀도 같다.
- 풀은 처음 쓰는 가상 텍스처가 생길 때 만들고(텍스처는 첫 타일을 그리는 프레임에), 쓰는 것이 모두 없어진 뒤 60프레임이 지나면 지운다. 크기 CVar가 바뀌면 새로 만들고 비운다. 잠글 페이지가 새 크기에 들어가지 않으면 옛 크기를 그대로 두고 Error를 한 번 남긴다.
- 내용은 프레임을 넘어 남으므로 그래프에는 바깥 텍스처로 들인다.

## 4.4 피드백

- 장면마다 저장 이미지 하나이고 view들이 줄을 나눠 갖는다(Radia 피드백과 같은 모양). 화면 타일 하나는 옆으로 다섯 칸이다: 불투명 하나, 덧그리는 것 넷. view의 크기는 프레임마다의 렌더 크기다.
- 덧그리는 것은 물, 데칼, 투명이다. 물체의 행 번호와 프레임을 섞은 hash로 넷 가운데 하나를 고른다. 겹친 것들이 프레임마다 다른 자리로 흩어지므로 어느 것도 늘 지지 않는다.
- 프레임마다 "비었음"으로 지운다. 모든 bit가 1인 정수는 float의 clear 값으로 나타낼 수 없어 compute로 지운다(`ClearWritableTexture`).
- 픽셀은 자기가 칸에서 고른 자리일 때만 쓴다. 자리는 프레임마다 바뀌고, 칸² 프레임 동안 칸의 픽셀을 한 번씩 모두 지난다. 순서는 칸의 크기로 만든다(프레임 번호의 bit를 뒤집은 Morton 순서 — UE `SampleVirtualTextureFeedbackSequence`). view의 history를 버린 프레임에도 이어진다.
- 머티리얼이 가상 텍스처를 여러 번 읽으면 (픽셀, 프레임)으로 하나를 고른다. n번 읽으면 하나가 뽑힐 확률은 1/n이다.
- **깊이.** 이른 깊이 시험은 깊이 쓰기도 앞당긴다. 깊이를 쓰는 pass에서 켜면 잘라 낸 픽셀이 깊이를 남겨 뒤가 뚫린다. 그래서 규칙은 다음과 같다.
  - 자르지 않는 머티리얼은 이른 깊이 시험을 켠다. 자르는 머티리얼도 켜되, 그런 것이 있는 view는 깊이 pass를 반드시 돌리고 base pass가 깊이를 쓰지 않는다(`layeredView`가 하는 것과 같다).
  - 물은 깊이를 쓴다. 자르는 물 머티리얼은 켜지 않는다.
  - 픽셀 깊이를 고치는 머티리얼도 켤 수 없다.
  - 켜지 못한 것은 가려진 픽셀도 적는다. 보이는 면의 요청을 덮지 않도록 덧그리는 칸에 적는다. 머티리얼마다의 표는 7.8절이다.
- 쓰는 pass: 불투명 base pass(보통, Polyte, 지형), 물, 데칼, 투명. 광원 함수, 볼륨, 후처리 머티리얼, UI는 UE와 달리 쓰지 않는다. 읽을 수는 있고, 다른 pass가 부른 페이지나 가장 거친 페이지를 본다. 이런 곳에서만 읽는 가상 텍스처는 미리 부르기로 채운다. 그림자, 깊이, velocity, capture도 쓰지 않는다.
- D3D11에서 저장 이미지는 render target과 번호를 나눠 갖는다. 판은 `register(u7)`에 둔다(7.8절).
- 칸의 자리와 바퀴 번호는 CPU가 구해 셰이더 상수로 준다(`VirtualTextureFeedbackOffset`).
- **readback.** 지금의 `SizedReadbackRing`을 쓴다. 준비된 것을 모두 합쳐 처리한다. 프레임마다 다른 픽셀을 보므로 하나를 버리면 그 요청을 잃는다. 판마다 프레임 번호를 붙인다(3.4절 2).
- 판의 용도는 `RenderTarget | Storage`다. 장치의 readback이 렌더 타깃만 읽는다.
- 화면이 아주 커서 판이 장치의 텍스처 한도를 넘으면 그 프레임만 칸의 크기를 두 배씩 올린다(64까지).
- 가상 텍스처를 하나도 쓰지 않는 프레임에는 이미지를 만들지 않는다. 셰이더에는 1×1 대체 이미지를 묶고 칸 크기를 0으로 준다.

## 4.5 렌더러의 클래스

`VirtualTextureGpu`(`Renderer/VirtualTextureGpu.h`)가 `VirtualTextureSystem`과 이 장의 텍스처를 갖는다. 렌더러 하나에 하나이고 모든 장면이 함께 쓴다. 프레임의 순서는 다음과 같다. `BeginFrame`과 `Complete`는 프레임에 한 번이고, 2–5는 장면 하나의 것을 끝까지 하고 다음 장면으로 간다. 렌더러가 장면을 하나씩 끝까지 기록하기 때문이다.

1. `BeginFrame`: 잃은 텍스처를 확인하고, 풀의 크기를 설정에 맞추고, 오래 빈 풀을 지운다. 앞 프레임의 피드백 판에 readback을 요청하고, 끝난 readback을 읽어 `AddFeedback`에 넘긴다.
2. `Update(장면)`: 그릴 타일을 고른다.
3. `AddPasses(장면)`: 그 장면의 생산자마다 타일을 그리게 하고, 페이지 테이블을 고친다.
4. `PrepareFeedback(장면)`: 판을 만들고 지운다.
5. 그리는 pass는 `Binding`과 `Feedback`으로 묶을 것을 얻는다.
6. `Complete`: 그래프의 성공과 실패를 알린다. 실패하면 그 프레임에 만든 텍스처의 handle을 버리고 다음에 다시 만든다.

- **새로 만든 텍스처는 쓰는 pass를 더한 뒤에 내보낸다**(`KeepLayers`). 아무도 쓰지 않은 텍스처를 내보내면 그래프 전체가 실패해, 가상 텍스처만의 실패로 화면을 잃는다. 풀의 layer는 채우는 pass를 더한 뒤에, 페이지 테이블은 지우는 pass를 더한 뒤에 내보낸다. 페이지를 나중에 그리는 생산자(6.7절)의 것은 `AddStorePasses`가 내보낸다. 쓰지 못한 layer는 내보내지 않고 다음 프레임에 다시 만든다. 쓴 pass가 있는지는 그래프에 묻는다(`RenderGraph::IsProduced`).
- 그래프의 검증 오류는 남아서 그 그래프를 실패시킨다. 그래서 잃은 풀 텍스처는 그래프에 들이기 전에 거절한다(`NotReady`).

- 풀은 모든 장면이 함께 쓰므로 뒤의 장면이 앞 장면의 타일을 가져갈 수 있다. 앞 장면의 테이블은 이미 고쳤으므로 그 변경은 다음 프레임에 고친다. 이 프레임에 앞 장면이 그리는 pass는 뒤 장면이 타일을 덮기 전에 있으므로 옳은 그림을 읽는다.
- 생산자의 실패와 테이블 고치기의 실패는 `AddPasses`의 실패다. 부르는 쪽은 `Fail(장면)`을 부른다. 반쯤 그린 타일이 이어져 있으므로, 그 장면의 가상 텍스처는 이 프레임에 묶지 않고(`Binding`이 거짓), `Complete`가 그래프의 결과와 상관없이 그 장면만 실패로 다룬다. 다른 장면의 타일은 그대로 쓴다. 장면의 다른 pass는 그려도 된다.
- 그래프는 pass 안의 실패를 모른다. 테이블을 고치는 pass가 자원을 묶지 못하면 따로 적어 두고 `Complete`가 그 프레임의 모든 장면을 실패로 다룬다. 다음 프레임에 처음부터 다시 쓴다. 다시 쓰는 데 드는 것은 보통의 프레임과 같으므로 횟수를 막지 않고, 프레임마다 이어지는 Error는 처음 한 번만 남긴다(`PassFailureStreak`).
- 테이블을 고치는 파이프라인은 가상 텍스처를 만들기 전에 만든다(`OpenPipeline`). 장치가 거부하면 Error를 한 번 남기고, 셰이더를 다시 열 때까지 다시 만들지 않는다. 그런 장치에는 가상 텍스처를 만들지 않는다(5.5절).
- 새 타일을 고를 메모리가 없는 프레임에도 밀린 테이블 고치기는 한다. 고칠 것이 남았는데 이 프레임에 고치지 않은 테이블은 묶지 않는다. 이미 다른 페이지가 쓰는 타일을 가리킬 수 있다.
- 풀의 크기를 바꾸다 메모리가 모자라면 다음 프레임에 다시 시도한다. 잠근 페이지가 들어가지 않는 크기면 설정이 바뀔 때까지 옛 크기로 둔다.
- `render.virtual_texture.enabled`는 이 클래스가 모른다. 끄면 렌더러가 가상 텍스처를 더하지 않고, 있던 것은 놓는다(VT3).
- 준비되지 않은 가상 텍스처는 `Binding`이 거짓이다. 부르는 쪽이 1×1의 대체 자원을 묶는다.
- 피드백 고리가 차 있으면 그 판은 버린다. 다음 판이 다른 픽셀로 다시 적는다.

셰이더의 공통 함수는 `Engine/Shaders/Private/VirtualTexture/VirtualTextureCommon.rsh`(7.3절)와 `VirtualTextureFeedback.rsh`(4.4절)이고, 테이블을 고치는 셰이더는 `PageTableUpdate.rsf`다.

## 4.6 통계

`VirtualTextureStatistics`(요청한 페이지와 없던 페이지, 만들고 다시 그리고 이어 고친 타일, 버린 것과 미룬 것)와 `VirtualTexturePoolStatistics`(풀마다 쓰는 타일과 잠근 타일과 mip bias)다. `render.virtual_texture.stats`를 켜면 화면에 글자로 보인다(9.1.5절). adaptive인 것이 있으면 칸의 수, 테이블의 크기와 쓴 양, 키우고 줄이고 거절한 칸을 더한다.

**자리 잡음**(`RuntimeVirtualTextureGpu::IsSettled`). 다시 그릴 것과 임시 타일(6.6절)이 없고, 피드백이 한 바퀴(칸² 프레임) 도는 동안 없는 페이지가 한 번도 나오지 않으면 자리 잡은 것이다. 한 프레임은 픽셀의 1/256만 보므로 한 번 깨끗한 것으로는 모자란다. 그 사이에 이 장면의 타일이 빠지면 처음부터 다시 센다. 카메라를 옮긴 쪽은 다시 세기를 직접 부른다(`RestartCleanFeedback`). 머티리얼이 n번 읽으면 n바퀴, 두 level을 섞는 view는 그 두 배가 필요하다. 화면 자체 시험과 캡처는 시간을 재지 않고 이 값을 기다린다. 시험은 `feedback_tile_size`를 4로 낮춰 한 바퀴를 16프레임으로 줄인다. 화면이 커서 판이 장치의 한도를 넘으면 칸을 넓히므로 한 바퀴도 길어진다(`VirtualTextureGpu::FeedbackLap`).

**바뀔 때만 그리는 화면.** Realtime을 끈 에디터 viewport는 바뀔 때 한 번만 그린다. 필요한 페이지는 그린 화면의 피드백으로만 알 수 있으므로, 그대로 두면 흐린 페이지가 남는다. 그래서 렌더 lane이 그런 view(`ViewDesc::realtimeUpdate`가 거짓)를 자리 잡을 때까지 더 그리게 한다.

- `RuntimeVirtualTextureUnsettledViews`가 view마다 센다. 카메라나 장면이 바뀐 뒤 한 바퀴를 다 그렸고 장면이 자리 잡았으면 끝난다. 페이지가 하나도 그려지지 않은 채 두 바퀴가 지나면 그만둔다(풀이 모자라거나 머티리얼을 만들지 못한 장면). 다른 까닭으로 그 view를 다시 그리면 처음부터 센다.
- 결과는 게임 lane으로 돌아간다: `RendererLaneScenes::ViewsToRedraw` → `SceneLaneRenderer::TakeViewsToRedraw` → 셸의 `SceneViewRegistry::NotifyViewUnsettled`(그 view의 공급자에 `OnSceneChanged`). 답을 기다리는 동안 셸은 오래 쉬지 않는다(`LaneSceneRenderer::IsWaitingForViews`).
- 가상 텍스처가 없는 장면은 전과 같다. 게임 화면은 매 프레임 그리므로 상관없다.
