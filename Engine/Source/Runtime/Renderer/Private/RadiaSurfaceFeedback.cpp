#include <Renderer/RadiaSurfaceFeedback.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/RadiaCardLevel.h>
#include <Renderer/RadiaSurfaceCache.h>

#include "PowerOfTwo.h"

namespace rocks::render {

namespace {

constexpr uint32 RadiaFeedbackMaxTileSize = 256;
// 카드 평면의 위치를 적는 bit 수다. 한 축의 페이지 수(16까지)를 나누어떨어뜨린다.
constexpr uint32 RadiaFeedbackPositionBits = 8;

static_assert((1u << (RadiaMaxCardLevel - RadiaSharedPageLevel)) <=
              (1u << RadiaFeedbackPositionBits));

constexpr uint64 FeedbackKeyOf(const RadiaFeedbackPage& page) noexcept {
    return (uint64{page.card} << 32) | (uint64{page.level} << 24) | page.page;
}

// 칸의 위치를 덮는 페이지의 단계 안 번호다.
constexpr uint32 PageInLevelOf(const RadiaFeedbackElement& element,
                               const RadiaCardLevel& layout) noexcept {
    return ((element.v * layout.pagesY) >> RadiaFeedbackPositionBits) * layout.pagesX +
           ((element.u * layout.pagesX) >> RadiaFeedbackPositionBits);
}

} // namespace

uint32 RadiaFeedbackTileSizeOf(const RadiaSettings& settings) noexcept {
    if (!settings.feedback.enabled || settings.freeze) {
        return 0;
    }

    return RoundUpToPowerOfTwo(
        math::Clamp(settings.feedback.tileSize, 1u, RadiaFeedbackMaxTileSize));
}

IntVec2 RadiaFeedbackTilesOf(IntVec2 renderSize, uint32 tileSize) noexcept {
    const int32 side = static_cast<int32>(tileSize);
    return IntVec2((renderSize.x + side - 1) / side, (renderSize.y + side - 1) / side);
}

IntVec2 RadiaFeedbackJitter(uint64 frame, uint32 tileSize) noexcept {
    const uint32 sideBits = FloorLog2(tileSize);
    // 낮은 자리부터 뒤집은 Morton 번호라 잇따른 프레임의 픽셀이 서로 멀다. 프레임의 bit 2k는 x의,
    // 2k + 1은 y의 높은 자리부터 채운다.
    IntVec2 jitter(0, 0);
    for (uint32 bit = 0; bit < sideBits; ++bit) {
        const uint32 shift = sideBits - 1 - bit;
        jitter.x |= static_cast<int32>((frame >> (2 * bit)) & 1u) << shift;
        jitter.y |= static_cast<int32>((frame >> (2 * bit + 1)) & 1u) << shift;
    }

    return jitter;
}

bool DecodeRadiaFeedbackElement(Span<const uint8> bytes, RadiaFeedbackElement& out) noexcept {
    out.card = static_cast<uint32>(bytes[0]) | (static_cast<uint32>(bytes[1]) << 8) |
               (static_cast<uint32>(bytes[2]) << 16);
    out.level = bytes[3];
    out.u = bytes[4];
    out.v = bytes[5];
    return out.level != 0;
}

Result<void> RadiaFeedbackPages::Count(Span<const uint8> board,
                                       const RadiaSurfaceCache& cache) noexcept {
    Clear();
    for (usize offset = 0; offset + RadiaFeedbackElementBytes <= board.Size();
         offset += RadiaFeedbackElementBytes) {
        RadiaFeedbackElement element;
        if (!DecodeRadiaFeedbackElement(board.Slice(offset, RadiaFeedbackElementBytes), element) ||
            !cache.HasCard(element.card) || cache.BaseLevel(element.card) == 0) {
            continue;
        }

        if (auto added = AddRead(element, cache); !added) {
            Clear();
            return added;
        }

        const uint32 level = math::Clamp(element.level, RadiaMinCardLevel, RadiaMaxCardLevel);
        if (level <= cache.BaseLevel(element.card)) {
            continue;
        }

        const RadiaCardLevel layout = RadiaCardLevelOf(level, cache.LevelBias(element.card));
        RadiaFeedbackPage page;
        page.card = element.card;
        page.level = level;
        page.page = PageInLevelOf(element, layout);
        if (auto added = Add(page); !added) {
            Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

void RadiaFeedbackPages::Clear() noexcept {
    pages_.Clear();
    reads_.Clear();
    pageOfKey_.Clear();
}

Result<void> RadiaFeedbackPages::AddRead(const RadiaFeedbackElement& element,
                                         const RadiaSurfaceCache& cache) noexcept {
    // 셰이더(LocateRadiaCardPage)와 같이 가장 고운 단계의 페이지가 가리키는 표본 페이지다.
    const RadiaResidentLevel& finest = cache.Level(element.card, cache.FinestLevel(element.card));
    const RadiaSurfacePage& requested =
        cache.Page(finest.firstPage + PageInLevelOf(element, finest.layout));
    if (requested.sampleLevelX == 0 ||
        cache.Page(requested.samplePage).level <= cache.BaseLevel(element.card)) {
        return Result<void>::Success();
    }

    return reads_.TryPushBack(requested.samplePage);
}

Result<void> RadiaFeedbackPages::Add(const RadiaFeedbackPage& page) noexcept {
    auto entry = pageOfKey_.FindOrAdd(FeedbackKeyOf(page), static_cast<uint32>(pages_.Size()));
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    const uint32 index = *entry.Value().value;
    if (index == pages_.Size()) {
        if (auto pushed = pages_.TryPushBack(page); !pushed) {
            return pushed;
        }
    }

    ++pages_[index].hits;
    return Result<void>::Success();
}

} // namespace rocks::render
