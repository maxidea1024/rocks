#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>

namespace rocks::render {

// 요청과 페이지 테이블 항목의 bit 배치다. 셰이더의 Shared/VirtualTextureLayout.h와 같은 값이고 뜻도
// 그 파일에 있다. 그 헤더는 Renderer 밖에서 넣을 수 없으므로 여기에 값을 둔다.
inline constexpr uint32 VirtualTextureRequestCoordinateBits = 12;
inline constexpr uint32 VirtualTextureRequestCoordinateMask = 0xFFFu;
inline constexpr uint32 VirtualTextureRequestLevelShift = 24;
inline constexpr uint32 VirtualTextureRequestLevelMask = 0xFu;
inline constexpr uint32 VirtualTextureRequestSpaceShift = 28;
inline constexpr uint32 VirtualTextureRequestLevelBias = 3;
inline constexpr uint32 VirtualTextureRequestNone = NumericLimits<uint32>::Max();
inline constexpr uint32 VirtualTextureEntryTileBits = 10;
inline constexpr uint32 VirtualTextureEntryTileMask = 0x3FFu;
inline constexpr uint32 VirtualTextureEntryLevelShift = 20;
inline constexpr uint32 VirtualTextureEntryLevelMask = 0xFu;
inline constexpr uint32 VirtualTextureFeedbackColumns = 5;
inline constexpr uint32 VirtualTextureFeedbackOpaqueColumn = 0;

// 한 축의 페이지 수와 level의 상한이다. 요청의 bit 수가 정한다.
inline constexpr uint32 VirtualTextureMaxPagesPerAxis = 1u << VirtualTextureRequestCoordinateBits;
inline constexpr uint32 VirtualTextureMaxLevel = VirtualTextureRequestCoordinateBits;
// 장면 하나의 공간 수다.
inline constexpr uint32 VirtualTextureSpaceCount = 16;

static_assert(VirtualTextureMaxLevel + VirtualTextureRequestLevelBias ==
              VirtualTextureRequestLevelMask);

// 가상 텍스처, 풀, 미리 부르기의 id다(slot + generation). VirtualTextureSystem이 발급한다.
struct VirtualTextureId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const VirtualTextureId&) const noexcept = default;
};

struct VirtualTexturePoolId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const VirtualTexturePoolId&) const noexcept = default;
};

struct VirtualTexturePreloadId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const VirtualTexturePreloadId&) const noexcept = default;
};

// 가상 텍스처의 페이지 하나다. x와 y는 그 level의 페이지 좌표이고, level 0이 가장 자세하다.
struct VirtualTexturePage {
    uint32 level = 0;
    uint32 x = 0;
    uint32 y = 0;

    // level단계 거친 조상이다. level은 이 페이지의 level 이상이다.
    constexpr VirtualTexturePage AncestorAt(uint32 ancestorLevel) const noexcept {
        const uint32 shift = ancestorLevel - level;
        return VirtualTexturePage{ancestorLevel, x >> shift, y >> shift};
    }

    // level, y, x 순서의 정렬 키다(28 bit). 가상 텍스처 안에서 유일하다.
    constexpr uint32 Key() const noexcept {
        return (level << VirtualTextureRequestLevelShift) |
               (y << VirtualTextureRequestCoordinateBits) | x;
    }

    static constexpr VirtualTexturePage FromKey(uint32 key) noexcept {
        return VirtualTexturePage{
            (key >> VirtualTextureRequestLevelShift) & VirtualTextureRequestLevelMask,
            key & VirtualTextureRequestCoordinateMask,
            (key >> VirtualTextureRequestCoordinateBits) & VirtualTextureRequestCoordinateMask};
    }

    constexpr bool operator==(const VirtualTexturePage&) const noexcept = default;
};

// 피드백 칸 하나다. 셰이더가 적는 값과 같은 배치다(Shared/VirtualTextureLayout.h).
struct VirtualTextureRequest {
    uint32 space = 0;
    VirtualTexturePage page;

    constexpr bool operator==(const VirtualTextureRequest&) const noexcept = default;
};

constexpr uint32 EncodeVirtualTextureRequest(const VirtualTextureRequest& request) noexcept {
    return request.page.x | (request.page.y << VirtualTextureRequestCoordinateBits) |
           ((request.page.level + VirtualTextureRequestLevelBias)
            << VirtualTextureRequestLevelShift) |
           (request.space << VirtualTextureRequestSpaceShift);
}

// 있는 것보다 더 자세한 level을 원한 요청은 level 0으로 본다. value는 VirtualTextureRequestNone이
// 아니다.
constexpr VirtualTextureRequest DecodeVirtualTextureRequest(uint32 value) noexcept {
    const uint32 level =
        (value >> VirtualTextureRequestLevelShift) & VirtualTextureRequestLevelMask;
    VirtualTextureRequest request;
    request.space = value >> VirtualTextureRequestSpaceShift;
    request.page.level =
        level < VirtualTextureRequestLevelBias ? 0 : level - VirtualTextureRequestLevelBias;
    request.page.x = value & VirtualTextureRequestCoordinateMask;
    request.page.y =
        (value >> VirtualTextureRequestCoordinateBits) & VirtualTextureRequestCoordinateMask;
    return request;
}

// 페이지 테이블 한 칸의 값이다. (tileX, tileY)는 (0, 0)이 아니다.
constexpr uint32 EncodeVirtualTextureEntry(uint32 tileX, uint32 tileY, uint32 level) noexcept {
    return tileX | (tileY << VirtualTextureEntryTileBits) |
           (level << VirtualTextureEntryLevelShift);
}

} // namespace rocks::render
