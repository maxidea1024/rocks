#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RadiaSettings.h>
#include <Renderer/ReadbackRing.h>

// surface cache 되먹임이다(Docs/Design/Renderer 37.5l절 — UE LumenSurfaceCacheFeedback). 화면의
// 광선이 읽은 카드의 자리를 타일마다 하나씩 판에 적고, CPU가 몇 프레임 뒤에 읽어 고해상도 페이지를
// 요청한다. 셰이더 쪽은 Radia/RadiaSurfaceFeedback.rsh다.
//
// 사용 예:
//   const uint32 tile = RadiaFeedbackTileSizeOf(settings);
//   if (tile != 0) {
//       const IntVec2 tiles = RadiaFeedbackTilesOf(view.renderSize, tile);
//       const IntVec2 jitter = RadiaFeedbackJitter(frame, tile);
//   }
//   ... // 판을 읽은 뒤
//   (void)pages.Count(bytes, surfaceCache);
//   for (const RadiaFeedbackPage& page : pages.Pages()) { ... }
namespace rocks::render {

class RadiaSurfaceCache;

// 칸 하나의 texel 수(RGBA8)와 byte 수, 판의 형식이다.
inline constexpr uint32 RadiaFeedbackTexels = 2;
inline constexpr usize RadiaFeedbackElementBytes = usize{RadiaFeedbackTexels} * 4;
inline constexpr graphics::PixelFormat RadiaFeedbackFormat = graphics::PixelFormat::RGBA8Unorm;

// 타일 한 변의 픽셀 수(2의 거듭제곱)다. 되먹임을 끄거나 surface cache를 멈췄으면 0이다.
ROCKS_RENDERER_API uint32 RadiaFeedbackTileSizeOf(const RadiaSettings& settings) noexcept;

// 화면을 덮는 타일 수다. tileSize는 1 이상이다.
ROCKS_RENDERER_API IntVec2 RadiaFeedbackTilesOf(IntVec2 renderSize, uint32 tileSize) noexcept;

// 이 프레임에 적는 픽셀의 타일 안 자리다. tileSize²프레임에 모든 픽셀을 한 번씩 지난다. tileSize는
// 2의 거듭제곱이다.
ROCKS_RENDERER_API IntVec2 RadiaFeedbackJitter(uint64 frame, uint32 tileSize) noexcept;

// 칸 하나다. 위치는 카드 평면([0, 1))을 256으로 나눈 칸이다.
struct RadiaFeedbackElement {
    uint32 card = 0;
    uint32 level = 0;
    uint32 u = 0;
    uint32 v = 0;
};

// 판의 칸(RadiaFeedbackElementBytes)을 읽는다. 빈 칸이면 거짓이다.
ROCKS_RENDERER_API bool DecodeRadiaFeedbackElement(Span<const uint8> bytes,
                                                   RadiaFeedbackElement& out) noexcept;

// 화면이 원한 페이지 하나와 그것을 원한 칸의 수다.
struct RadiaFeedbackPage {
    uint32 card = 0;
    uint32 level = 0;
    // 단계 안의 번호다.
    uint32 page = 0;
    uint32 hits = 0;
};

// 판의 칸을 페이지마다 센다. 버퍼를 프레임 사이에 다시 쓴다.
class ROCKS_RENDERER_API RadiaFeedbackPages {
public:
    explicit RadiaFeedbackPages(Allocator& allocator) noexcept
        : pages_(allocator), pageOfKey_(allocator) {
    }

    // 자리가 있는 카드의, 늘 있는 단계보다 고운 페이지만 센다. 순서는 처음 나온 순서다. 오류: 할당
    // 실패(목록이 빈다).
    Result<void> Count(Span<const uint8> board, const RadiaSurfaceCache& cache) noexcept;

    Span<const RadiaFeedbackPage> Pages() const noexcept {
        return pages_.View();
    }

private:
    Result<void> Add(const RadiaFeedbackPage& page) noexcept;

    Array<RadiaFeedbackPage> pages_;
    HashMap<uint64, uint32> pageOfKey_;
};

// view 하나가 적는 판의 자리다. 그것을 만든 그래프의 pass를 넣는 동안만 쓴다.
struct RadiaFeedbackBinding {
    // 늘 있다. tileSize가 0이면 아무것도 적지 않는다.
    GraphTexture board;
    uint32 tileSize = 0;
    IntVec2 jitter{0, 0};
    uint32 firstRow = 0;
};

// 장면 하나의 readback 상태다. 판의 크기는 프레임마다 다를 수 있다.
struct RadiaFeedbackReadback {
    ReadbackRing ring;
    usize bytes[ReadbackRingSize] = {};
    // 읽기나 요청이 실패했다고 알렸는가(한 번)다.
    bool failureReported = false;

    usize OldestBytes() const noexcept {
        return bytes[(ring.writeIndex + ReadbackRingSize - ring.pending) % ReadbackRingSize];
    }

    void Push(graphics::ReadbackHandle handle, usize size) noexcept {
        bytes[ring.writeIndex] = size;
        ring.Push(handle);
    }
};

} // namespace rocks::render
