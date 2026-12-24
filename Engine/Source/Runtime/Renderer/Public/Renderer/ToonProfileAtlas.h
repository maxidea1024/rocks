#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderData/RenderIds.h>
#include <Renderer/RenderToonProfileTable.h>

// toon profile atlas의 배치와 CPU 값이다(Docs/Design/ToonShading 5절). slice 하나가 profile 표 행
// 하나다. 행·열 번호는 Engine/Shaders/Shared/ToonProfileLayout.h에 있다. GPU 채우기는
// ToonProfileAtlasGpu.h다.
//
// 사용 예:
//   const uint32 width = render::ResolveToonProfileResolution(desc.toonProfileResolution);
//   render::ToonPatternAvailability patterns{diffuseReady, specularReady, hatchingReady};
//   render::BuildToonProfileRows(table.Row(slice), patterns, width, rows);
namespace rocks::render {

inline constexpr graphics::PixelFormat ToonProfileAtlasFormat = graphics::PixelFormat::RGBA16Float;
inline constexpr uint32 DefaultToonProfileResolution = 64;
inline constexpr uint32 MaxToonProfileResolution = 256;
// ramp 넷과 숫자 값 행 하나다.
inline constexpr uint32 ToonProfileRowCount = 5;

// atlas 폭으로 쓸 수 있는 값(64·128·256)으로 올린다. 범위 밖은 가까운 끝이다.
ROCKS_RENDERER_API uint32 ResolveToonProfileResolution(uint32 requested) noexcept;

// slice 하나의 높이(5 + 2N)다.
constexpr uint32 ToonProfileAtlasHeight(uint32 resolution) noexcept {
    return ToonProfileRowCount + 2 * resolution;
}

// slice 하나의 half 값 수와, 그 가운데 앞 다섯 행의 값 수다(texel마다 넷).
constexpr usize ToonProfileSliceValues(uint32 resolution) noexcept {
    return usize{resolution} * ToonProfileAtlasHeight(resolution) * 4;
}

constexpr usize ToonProfileRowValues(uint32 resolution) noexcept {
    return usize{resolution} * ToonProfileRowCount * 4;
}

// 패턴 texture 셋을 이번에 읽을 수 있는가다. 읽을 수 없는 패턴은 세기를 0으로 쓴다.
struct ToonPatternAvailability {
    bool diffuseOffset = false;
    bool specularOffset = false;
    bool hatching = false;
};

// profile 하나의 앞 다섯 행을 out에 쓴다(행 우선, half RGBA). 음수·유한하지 않은 값은 0이고 half
// 최댓값을 넘으면 자른다. 오류: InvalidArgument(resolution이 64·128·256이 아님, out 크기가
// ToonProfileRowValues(resolution)가 아님, ramp 표본 수가 다름).
ROCKS_RENDERER_API Result<void> BuildToonProfileRows(const RenderToonProfileRow& profile,
                                                     const ToonPatternAvailability& patterns,
                                                     uint32 resolution, Span<uint16> out) noexcept;

// 패턴 texture를 타일 폭(테두리 제외)으로 줄여 읽을 밉이다. 타일보다 작은 texture는 0이고 마지막
// 밉을 넘지 않는다.
ROCKS_RENDERER_API float ToonPatternMip(const RenderToonProfileTexture& pattern,
                                        uint32 resolution) noexcept;

// slice 하나가 읽는 패턴 texture다(읽을 수 없으면 null).
struct ToonProfileAtlasSource {
    RenderTextureRef diffuseOffset;
    RenderTextureRef specularOffset;
    RenderTextureRef hatching;

    bool HasTexture() const noexcept {
        return !diffuseOffset.IsNull() || !specularOffset.IsNull() || !hatching.IsNull();
    }

    bool operator==(const ToonProfileAtlasSource&) const noexcept = default;
};

// 만들어 둔 atlas가 담은 내용이다. 같으면 다시 만들지 않는다.
struct ToonProfileAtlasLayout {
    explicit ToonProfileAtlasLayout(Allocator& allocator) noexcept : sources(allocator) {
    }

    // 0이면 아직 만들지 않은 배치다.
    uint32 resolution = 0;
    // profile 표의 변경 번호다.
    uint64 revision = 0;
    // slice마다의 패턴 texture다(수가 slice 수다).
    Array<ToonProfileAtlasSource> sources;

    void Clear() noexcept {
        resolution = 0;
        revision = 0;
        sources.Clear();
    }
};

} // namespace rocks::render
