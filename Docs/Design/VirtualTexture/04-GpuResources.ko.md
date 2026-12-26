# 가상 텍스처 — 4. 공용 기반: GPU 자원과 피드백

[목차](README.ko.md)

## 4.1 먼저 필요한 것

지금 아래 층에 없는 것 셋이다. 이 문서의 단계 VT0에서 더하고, 각 모듈의 문서에 기록한다.

### 텍스처의 일부 복사(Graphics)

지금은 `CommandContext::CopyTexture`가 텍스처 전체만 복사한다. 다음을 더한다.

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

- 두 형식이 같거나, **원본의 한 texel과 대상의 한 블록이 같은 byte**일 때 된다: `RG32Uint` ↔ BC1·BC4·ETC2 RGB·EAC R11, `RGBA32Uint` ↔ BC3·BC5·ETC2 RGBA·EAC RG11. 이때 대상의 위치는 블록의 배수이고, 덮는 크기는 원본 texel 수 × 블록 크기다.
- D3D12는 `CopyTextureRegion`, D3D11은 `CopySubresourceRegion`, Vulkan은 `vkCmdCopyImage`, GLES는 `glCopyImageSubData`(3.2 또는 확장)를 쓴다. Metal은 블록 형식으로 바로 옮길 수 없어 버퍼를 거친다. backend마다의 규칙은 VT0에서 문서와 실제 장치로 확인한다.
- 지원하지 않는 장치는 cap `textureRegionCopyReinterpret`가 거짓이다. 그런 장치에서는 풀을 압축하지 않는다.
- 렌더 그래프에 같은 일을 하는 pass 도우미를 둔다. 원본은 읽기, 대상은 일부 쓰기로 선언한다. 대상의 나머지 내용은 남는다.

### 머티리얼에 따라 필요한 셰이더 기능(ShaderCore)

픽셀 셰이더가 저장 이미지를 쓰려면 셰이더 타입이 `requiredFeatures`에 `ShaderFeaturePixelStorage`를 적어야 한다. 그러면 그 기능이 없는 형식에서 타입 전체가 빠진다. base pass는 빠지면 안 된다.

`ShaderTypeDesc`에 `materialFeatures`를 더한다. (타입, permutation, 머티리얼 사실, 형식 사실) → 기능 bit인 함수이고, 없으면 0이다. 컴파일러는 `requiredFeatures`와 합쳐 그 셰이더 하나에 적용한다. 실행 중에는 이미 셰이더마다 기록된 기능을 본다(`ShaderSet::RuntimeFeaturesSupported`). base pass 계열은 "머티리얼이 피드백을 쓰고 형식이 픽셀 저장을 지원함"일 때만 이 bit를 낸다.

형식이 지원하지만 장치가 지원하지 않는 경우(`pixelStores` 거짓)를 위해, 피드백을 쓰는 셰이더에는 쓰지 않는 permutation을 함께 둔다. 이 차원은 피드백을 쓰는 머티리얼에만 있다.

### GPU 블록 압축(셰이더)

`Compute/BlockCompressionBc.rsh`와 `BlockCompressionEtc.rsh`를 쓴다(EngineShaders 4.21절에 자리가 있다). BC1, BC3, BC4, BC5가 먼저다. ETC2와 EAC는 같은 단계의 둘째 묶음이다. 입력은 4×4 texel, 출력은 `uint2` 또는 `uint4`다. 품질 기준은 CPU 디코더로 풀어 원본과 잰 PSNR이고, 한 색인 블록은 양자화 오차 안에서 정확해야 한다.

## 4.2 페이지 테이블 텍스처

- 공간마다 `R32Uint` 2D 텍스처 하나이고 mip은 level 수와 같다. 크기는 타일 수를 2의 제곱으로 올린 것이다.
- 고치기는 mip마다 pass 하나다. 3.3절의 목록을 인스턴스 사각형으로 그린다. 블렌드가 없고 인스턴스 순서가 곧 쓰는 순서다. compute shader는 겹치는 사각형의 순서를 지키지 못하므로 쓰지 않는다.
- 고칠 것이 없는 mip은 pass를 만들지 않는다.
- 만든 프레임에 모든 mip을 0으로 지운다.

## 4.3 풀 텍스처

- layer마다 2D 텍스처 하나이고 mip이 없다. 타일 간격은 타일 크기 + 테두리 × 2다.
- 형식은 2.4절이고, sRGB로 읽는 layer는 sRGB 형식으로 만든다. 복사 원본은 블록과 같은 크기의 정수 형식이라 색 변환이 없다.
- 풀은 처음 쓰는 가상 텍스처가 생길 때 만들고, 쓰는 것이 모두 없어진 뒤 60프레임이 지나면 지운다. 크기 CVar가 바뀌면 새로 만들고 비운다.
- 내용은 프레임을 넘어 남으므로 그래프에는 바깥 텍스처로 들인다.

## 4.4 피드백

- view마다 저장 이미지 하나다. 크기는 ⌈렌더 폭 ÷ 칸⌉ × (⌈렌더 높이 ÷ 칸⌉ × 2)이고, 위쪽 절반은 불투명, 아래쪽 절반은 투명이다.
- 프레임마다 "비었음"으로 지운다.
- 픽셀은 자기가 칸에서 고른 자리일 때만 쓴다. 자리는 프레임마다 바뀌고, 칸의 픽셀을 한 번씩 모두 지난다(8 bit Bayer 순서). view의 history를 버린 프레임에도 이어진다.
- 머티리얼이 가상 텍스처를 여러 번 읽으면 (픽셀, 프레임)으로 하나를 고른다. n번 읽으면 하나가 뽑힐 확률은 1/n이다.
- **깊이.** 피드백을 쓰는 pass는 이른 깊이 시험을 켠다. 깊이 pass가 먼저 돈 불투명과 masked는 보이는 픽셀만 남는다. 픽셀 깊이를 고치는 머티리얼은 켤 수 없어 가려진 픽셀도 쓴다. 결과는 쓸데없는 요청이고, 그림은 틀리지 않는다.
- 쓰는 pass: 불투명 base pass(보통, Polyte, 지형), 투명, 단층 물. 그림자, 깊이, velocity, 거리장, capture와 light 함수는 읽기만 하고 쓰지 않는다.
- D3D11에서 저장 이미지의 자리는 render target 뒤에 온다. `BasePass/LayeredGBufferPass.rsf`가 이미 쓰는 규칙을 따른다.
- **readback.** 지금의 `ReadbackRing`을 쓴다. 준비된 것 가운데 가장 새로운 것만 처리하고 앞의 것은 버린다. 요청에 프레임 번호를 붙인다(3.4절 2).
- 가상 텍스처를 하나도 쓰지 않는 프레임에는 이미지를 만들지 않는다. 셰이더에는 1×1 대체 이미지를 묶고 칸 크기를 0으로 준다.

## 4.5 통계

`VirtualTextureStatistics`: 요청 수, 있음과 없음, 만든 타일, 다시 그린 타일, 임시 타일, 버린 요청, 풀마다 쓰는 타일과 잠근 타일과 mip bias, 피드백의 지연 프레임. `render.virtual_texture.stats`를 켜면 화면에 글자로 보인다.

**자리 잡음.** 최근 피드백에서 없는 페이지가 없고, 다시 그릴 것과 임시 타일이 없으면 자리 잡은 것이다. 화면 자체 시험과 캡처는 시간을 재지 않고 이 값을 기다린다.
