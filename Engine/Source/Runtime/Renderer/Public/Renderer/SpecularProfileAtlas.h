#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderData/RenderIds.h>
#include <Renderer/ProfileAtlasResolution.h>
#include <Renderer/RenderSpecularProfileTable.h>

// specular profile atlas의 배치와 CPU 값이다(Docs/Design/LayeredSurface 12.3절). slice 하나가
// profile 표 행 하나다. 행 번호는 Engine/Shaders/Shared/SpecularProfileLayout.h에 있다. GPU
// 채우기는 SpecularProfileAtlasGpu.h다.
namespace rocks::render {

inline constexpr graphics::PixelFormat SpecularProfileAtlasFormat =
    graphics::PixelFormat::RGBA16Float;
inline constexpr uint32 DefaultSpecularProfileResolution = 64;

// slice 하나의 높이(표 둘과 찾는 방식 행 — 2N + 1)다.
constexpr uint32 SpecularProfileAtlasHeight(uint32 resolution) noexcept {
    return 2 * resolution + 1;
}

// slice 하나의 half 값 수(texel마다 넷)다.
constexpr usize SpecularProfileSliceValues(uint32 resolution) noexcept {
    return usize{resolution} * SpecularProfileAtlasHeight(resolution) * 4;
}

// profile 하나가 곡선 텍스처에서 쓰는 half 값 수다(두 행 × 표본 수 × 넷).
inline constexpr usize SpecularProfileCurveValues = usize{RenderSpecularProfileSamples} * 2 * 4;

// 흰 profile의 slice 하나를 out에 쓴다. 오류: InvalidArgument(resolution이 64·128·256이 아님, out
// 크기가 SpecularProfileSliceValues(resolution)가 아님).
ROCKS_RENDERER_API Result<void> BuildWhiteSpecularProfile(uint32 resolution,
                                                          Span<uint16> out) noexcept;

// profile의 두 곡선 행을 out에 쓴다(첫째 각도, 둘째 각도, half RGBA). 음수·유한하지 않은 값은 0이고
// half 최댓값을 넘으면 자른다. 오류: InvalidArgument(out 크기가 SpecularProfileCurveValues가 아님,
// 표본 수가 다름).
ROCKS_RENDERER_API Result<void> BuildSpecularProfileCurves(const RenderSpecularProfileRow& profile,
                                                           Span<uint16> out) noexcept;

// 원본 텍스처를 표 폭으로 줄여 읽을 밉이다. 표보다 작은 텍스처는 0이고 마지막 밉을 넘지 않는다.
ROCKS_RENDERER_API float SpecularProfileMip(const RenderProfileTexture& texture,
                                            uint32 resolution) noexcept;

// 만들어 둔 atlas가 담은 내용이다. 같으면 다시 만들지 않는다.
struct SpecularProfileAtlasLayout {
    explicit SpecularProfileAtlasLayout(Allocator& allocator) noexcept : textures(allocator) {
    }

    // 0이면 아직 만들지 않은 배치다.
    uint32 resolution = 0;
    // profile 표의 변경 번호다.
    uint64 revision = 0;
    // slice마다 읽은 텍스처다(없으면 null, 수가 slice 수다).
    Array<RenderTextureRef> textures;

    void Clear() noexcept {
        resolution = 0;
        revision = 0;
        textures.Clear();
    }
};

} // namespace rocks::render
