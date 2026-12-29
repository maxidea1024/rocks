#pragma once

#include <Core/Result.h>
#include <Graphics/Device.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/GenerateMips.h>
#include <RenderBase/RenderHandle.h>
#include <Texture/RenderTargetTexture.h>

// render target 설정(RenderTargetTextureDesc)을 장치 텍스처 설정으로 바꾼다
// (Docs/Design/RenderTargetTexture 4.2·5.1절). 에셋의 render target(TextureRenderCache)과
// 실행 중에 만든 render target이 함께 쓴다.
//
// 사용 예(게임 lane):
//   auto made = MakeRenderTargetDeviceDesc(desc, device);
//   if (!made) { /* 장치가 못 한다 — 다른 형식이나 크기로 바꾸지 않는다 */ }
//
// 스레드: 순수 변환이라 어느 스레드에서나 부를 수 있다(장치 능력은 바뀌지 않는 값이다).
namespace rocks {

// desc를 이 장치의 텍스처 설정으로 바꾼다. 용도는 RenderTarget이고(늘 샘플링할 수 있다)
// supportsStorage면 Storage를 더한다. mip이 둘 이상이고 형식과 장치가 compute 쓰기를 받으면
// supportsStorage가 거짓이어도 Storage를 더한다(mip을 compute로 만든다 — UE GetCreateFlags. 밖에서
// UAV로 쓰는 것은 여전히 거절한다).
// 오류: CheckRenderTargetDesc 위반과 모르는 샘플러 값 InvalidArgument, 장치가 형식·용도·차원을
// 못 하거나(정수 형식에 supportsStorage면 원자 연산도 본다) 크기가 한계를 넘으면
// UnsupportedCapability.
ROCKS_WORLDINTEGRATION_API Result<graphics::TextureDesc>
MakeRenderTargetDeviceDesc(const RenderTargetTextureDesc& desc,
                           const graphics::Device& device) noexcept;

// desc의 필터가 이 장치에서 그대로 되는지다. 거짓이면 장치 계층이 가장 가까운 점으로 읽는다(GLES의
// 32 bit float — GL_OES_texture_float_linear 없음). 정수 형식은 필터가 뜻이 없어 늘 참이다.
ROCKS_WORLDINTEGRATION_API bool CanFilterRenderTarget(const RenderTargetTextureDesc& desc,
                                                      const graphics::Device& device) noexcept;

// 쓰는 쪽이 이번 프레임에 쓸 render target이다(TextureRenderCache::WriteTarget).
struct RenderTargetWriteTarget {
    render::RenderHandle handle;
    graphics::TextureDimension dimension = graphics::TextureDimension::Texture2D;
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    uint32 width = 0;
    uint32 height = 0;
    // volume의 깊이다(그 밖은 1).
    uint32 depth = 1;
    // 배열의 층 수, cube의 면 수(6)다(그 밖은 1).
    uint32 slices = 1;
    uint32 mips = 1;
    // 정수 형식이다. 머티리얼로 그리거나 float 텍스처로 읽지 못한다.
    bool isInteger = false;
    // 이 장치가 이 형식에 블렌드하며 그릴 수 있다.
    bool supportsBlend = false;
    // compute가 쓸 수 있는가다. 거짓인데 UAV로 쓰려고 하면 쓰는 쪽이 Unsupported로 끝낸다.
    bool supportsStorage = false;
    // 이 GPU 텍스처의 번호다. 앞서 받은 값과 다르면 새 텍스처이고 내용은 clear 색이다.
    uint64 version = 0;
    // 이 GPU 텍스처에 쓴 적이 있다(FinishRenderTargetWrite). 거짓이면 내용은 clear 색이다.
    bool isWritten = false;
    // 마지막으로 쓰기를 끝낸 때의 내용 번호다(TextureRenderInfo::contentRevision). 앞서 본 값과
    // 다르면 그 뒤에 누가 썼다.
    uint64 contentRevision = 0;
    // 쓴 뒤에 mip을 다시 만들어야 하는가다(에셋이 자동 생성을 켰고 mip이 둘 이상이다). 그래프로
    // 쓰는 쪽은 desc와 mipsFilter로 AddGenerateMipsPass를 넣는다.
    bool autoGenerateMips = false;
    render::MipGenerationFilter mipsFilter = render::MipGenerationFilter::Average;
    // 장치 텍스처를 만든 설정이다. supportsStorage가 거짓이어도 usage에 Storage가 있을 수
    // 있다(mip을 compute로 만든다).
    graphics::TextureDesc desc;
};

// 쓰기를 끝낸 뒤의 mip이다(TextureRenderCache::FinishRenderTargetWrite).
enum class RenderTargetMips : uint8 {
    // mip 0만 새 내용이다. 에셋이 자동 생성을 켰으면 lane에서 나머지를 만든다.
    Rebuild,
    // 쓴 쪽이 나머지도 새로 썼다(그래프 안의 AddGenerateMipsPass, mip마다 올리기).
    UpToDate
};

// 에셋의 mip 필터다(UE와 같다: Nearest만 가장 가까운 점이고 나머지는 평균이다).
ROCKS_WORLDINTEGRATION_API render::MipGenerationFilter
RenderTargetMipFilter(TextureFilter filter) noexcept;

} // namespace rocks
