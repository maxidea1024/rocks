#include <Renderer/RadiaCardLevel.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::render {

namespace {

uint32 RadiaAspectBias(float longer, float shorter) noexcept {
    // 비를 반올림한 정수의 log2다.
    constexpr float MaxAspect = 1048576.0f;
    const float aspect = shorter > 0.0f ? math::Min(longer / shorter, MaxAspect) : MaxAspect;
    const uint32 rounded = math::Max(static_cast<uint32>(aspect + 0.5f), 1u);
    const uint32 log2 = 31u - platform::PlatformMath::CountLeadingZeros32(rounded);
    return math::Min(log2, RadiaCardLevelCount - 1);
}

float RadiaPageBorder(uint32 pages) noexcept {
    return 0.5f * static_cast<float>(RadiaPhysicalPageSize - RadiaVirtualPageSize) /
           (static_cast<float>(pages) * static_cast<float>(RadiaPhysicalPageSize));
}

} // namespace

RadiaCardLevelBias RadiaCardLevelBiasOf(float halfWidth, float halfHeight) noexcept {
    RadiaCardLevelBias bias;
    if (halfWidth >= halfHeight) {
        bias.y = RadiaAspectBias(halfWidth, halfHeight);
    } else {
        bias.x = RadiaAspectBias(halfHeight, halfWidth);
    }

    return bias;
}

RadiaCardLevel RadiaCardLevelOf(uint32 level, RadiaCardLevelBias bias) noexcept {
    const auto lowered = [level](uint32 amount) noexcept {
        return level > RadiaMinCardLevel + amount ? level - amount : RadiaMinCardLevel;
    };
    RadiaCardLevel out;
    out.levelX = lowered(bias.x);
    out.levelY = lowered(bias.y);
    if (out.levelX > RadiaSharedPageLevel || out.levelY > RadiaSharedPageLevel) {
        // 페이지를 여럿 쓰면 두 축 모두 페이지의 배수다.
        out.levelX = math::Max(out.levelX, RadiaSharedPageLevel);
        out.levelY = math::Max(out.levelY, RadiaSharedPageLevel);
        out.pagesX = 1u << (out.levelX - RadiaSharedPageLevel);
        out.pagesY = 1u << (out.levelY - RadiaSharedPageLevel);
        out.pageWidth = RadiaPhysicalPageSize;
        out.pageHeight = RadiaPhysicalPageSize;
    } else {
        out.pagesX = 1;
        out.pagesY = 1;
        out.pageWidth = 1u << out.levelX;
        out.pageHeight = 1u << out.levelY;
    }

    return out;
}

RadiaCardRect RadiaCardPageRect(const RadiaCardLevel& level, uint32 page) noexcept {
    const uint32 x = page % level.pagesX;
    const uint32 y = page / level.pagesX;
    const float width = static_cast<float>(level.pagesX);
    const float height = static_cast<float>(level.pagesY);
    RadiaCardRect rect;
    rect.minX = static_cast<float>(x) / width;
    rect.minY = static_cast<float>(y) / height;
    rect.maxX = static_cast<float>(x + 1) / width;
    rect.maxY = static_cast<float>(y + 1) / height;
    rect.minX -= x > 0 ? RadiaPageBorder(level.pagesX) : 0.0f;
    rect.minY -= y > 0 ? RadiaPageBorder(level.pagesY) : 0.0f;
    rect.maxX += x + 1 < level.pagesX ? RadiaPageBorder(level.pagesX) : 0.0f;
    rect.maxY += y + 1 < level.pagesY ? RadiaPageBorder(level.pagesY) : 0.0f;
    return rect;
}

} // namespace rocks::render
