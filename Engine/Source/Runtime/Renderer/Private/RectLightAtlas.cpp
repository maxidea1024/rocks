#include <Renderer/RectLightAtlas.h>

#include <Core/Math/MathUtility.h>

#include "PowerOfTwo.h"

namespace rocks::render {
namespace {

// mip bias 상한이다(원 텍스처가 4096² atlas에도 안 들어가는 수 — 슬롯이 1 px이 되면 더 줄지
// 않는다).
constexpr uint32 RectLightAtlasMaxMipBias = 16;

int32 RectAtlasDivideRoundUp(int32 value, int32 divisor) noexcept {
    return (value + divisor - 1) / divisor;
}

// UE ToMIP(DivideAndRoundUp)다.
IntVec2 RectAtlasToMip(IntVec2 size, uint32 mip) noexcept {
    const int32 divisor = 1 << mip;
    return IntVec2(RectAtlasDivideRoundUp(size.x, divisor),
                   RectAtlasDivideRoundUp(size.y, divisor));
}

bool SameSource(const RectLightAtlasSource& a, const RectLightAtlasSource& b) noexcept {
    return a.texture == b.texture && a.scaleOffset[0] == b.scaleOffset[0] &&
           a.scaleOffset[1] == b.scaleOffset[1] && a.scaleOffset[2] == b.scaleOffset[2] &&
           a.scaleOffset[3] == b.scaleOffset[3];
}

int32 AlignUp(int32 value, int32 alignment) noexcept {
    return (value + alignment - 1) / alignment * alignment;
}

// 높이 내림차순(같으면 원천 순) shelf 배치다. 원점은 슬롯 최대 mip 배수로 맞춘다(UE
// ComputeAlignedRect — mip마다 슬롯 사각형이 texel 경계에 놓인다). 다 들어가면 참이다.
bool PackShelves(Span<const usize> order, Array<RectLightAtlasSlot>& slots, int32 side) noexcept {
    int32 x = 0;
    int32 rowTop = 0;
    int32 rowBottom = 0;
    for (const usize index : order) {
        RectLightAtlasSlot& slot = slots[index];
        const int32 alignment = 1 << slot.maxMip;
        if (slot.size.x > side || slot.size.y > side) {
            return false;
        }

        int32 left = AlignUp(x, alignment);
        if (left + slot.size.x > side) {
            rowTop = rowBottom;
            left = 0;
        }

        const int32 top = AlignUp(rowTop, alignment);
        if (top + slot.size.y > side) {
            return false;
        }

        slot.origin = IntVec2(left, top);
        x = left + slot.size.x;
        rowBottom = math::Max(rowBottom, top + slot.size.y);
    }

    return true;
}

} // namespace

IntVec2 RectLightAtlasSourceResolution(const RectLightAtlasSource& source) noexcept {
    // 배율 0은 1 px이다(UE는 0 크기에서 비가 NaN — 그 퇴화 입력의 정의).
    const float scaledX = math::Max(source.scaleOffset[0] * static_cast<float>(source.width), 1.0f);
    const float scaledY =
        math::Max(source.scaleOffset[1] * static_cast<float>(source.height), 1.0f);
    IntVec2 out(static_cast<int32>(scaledX), static_cast<int32>(scaledY));
    const float ratioYX = scaledY / scaledX;
    const float ratioXY = scaledX / scaledY;
    const float threshold = static_cast<float>(RectLightAtlasMaxTextureRatio);
    if (ratioYX > threshold) {
        out.x = static_cast<int32>(static_cast<float>(out.x) * (ratioYX / threshold));
    } else if (ratioXY > threshold) {
        out.y = static_cast<int32>(static_cast<float>(out.y) * (ratioXY / threshold));
    }

    return out;
}

uint32 RectLightAtlasSlotMaxMip(IntVec2 size) noexcept {
    const uint32 maxMip = FloorLog2(static_cast<uint32>(math::Max(math::Min(size.x, size.y), 1)));
    return maxMip > 0 ? maxMip - 1 : 0;
}

IntVec2 RectLightAtlasAlignSlot(IntVec2 size) noexcept {
    const uint32 maxMip = RectLightAtlasSlotMaxMip(size);
    const IntVec2 mip = RectAtlasToMip(size, maxMip);
    return IntVec2(mip.x << maxMip, mip.y << maxMip);
}

Result<uint32> AddRectLightAtlasSource(Array<RectLightAtlasSource>& sources,
                                       const RectLightAtlasSource& source) noexcept {
    for (usize index = 0; index < sources.Size(); ++index) {
        if (SameSource(sources[index], source)) {
            sources[index].contentRevision =
                math::Max(sources[index].contentRevision, source.contentRevision);
            return Result<uint32>::Success(static_cast<uint32>(index));
        }
    }

    if (auto pushed = sources.TryPushBack(source); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(sources.Size() - 1));
}

bool BuildRectLightAtlasLayout(Span<const RectLightAtlasSource> sources, uint32 maxResolution,
                               RectLightAtlasLayout& out) noexcept {
    out.resolution = 0;
    out.mipCount = 0;
    out.mipBias = 0;
    out.slots.Clear();
    if (sources.IsEmpty()) {
        return true;
    }

    if (!out.slots.TryResize(sources.Size())) {
        return false;
    }

    Array<usize> order(out.slots.GetAllocator());
    if (!order.TryResize(sources.Size())) {
        return false;
    }

    for (uint32 bias = 0; bias <= RectLightAtlasMaxMipBias; ++bias) {
        int32 largest = 1;
        for (usize index = 0; index < sources.Size(); ++index) {
            RectLightAtlasSlot& slot = out.slots[index];
            slot.source = sources[index];
            slot.size = RectLightAtlasAlignSlot(
                RectAtlasToMip(RectLightAtlasSourceResolution(sources[index]), bias));
            slot.maxMip = RectLightAtlasSlotMaxMip(slot.size);
            largest = math::Max(largest, math::Max(slot.size.x, slot.size.y));
            order[index] = index;
        }

        // 높이 내림차순, 같으면 원천 순(삽입 정렬 — 슬롯 수는 광원 texture 수)이다.
        for (usize i = 1; i < order.Size(); ++i) {
            for (usize j = i; j > 0 && out.slots[order[j]].size.y > out.slots[order[j - 1]].size.y;
                 --j) {
                const usize swapped = order[j];
                order[j] = order[j - 1];
                order[j - 1] = swapped;
            }
        }

        uint32 side = 1;
        while (side < static_cast<uint32>(largest)) {
            side <<= 1;
        }

        for (; side <= maxResolution; side <<= 1) {
            if (PackShelves(order.View(), out.slots, static_cast<int32>(side))) {
                out.resolution = side;
                out.mipCount = FloorLog2(side);
                out.mipBias = bias;
                return true;
            }
        }
    }

    out.slots.Clear();
    return false;
}

RectLightAtlasSlotUv RectLightAtlasSlotUvOf(const RectLightAtlasLayout& layout,
                                            uint32 slot) noexcept {
    RectLightAtlasSlotUv uv;
    if (layout.resolution == 0 || slot >= layout.slots.Size()) {
        return uv;
    }

    const RectLightAtlasSlot& entry = layout.slots[slot];
    const float inverse = 1.0f / static_cast<float>(layout.resolution);
    uv.uvOffset[0] = static_cast<float>(entry.origin.x) * inverse;
    uv.uvOffset[1] = static_cast<float>(entry.origin.y) * inverse;
    uv.uvScale[0] = static_cast<float>(entry.size.x) * inverse;
    uv.uvScale[1] = static_cast<float>(entry.size.y) * inverse;
    uv.maxMip = static_cast<float>(entry.maxMip);
    return uv;
}

bool SameRectLightAtlasLayout(const RectLightAtlasLayout& a,
                              const RectLightAtlasLayout& b) noexcept {
    if (a.resolution != b.resolution || a.mipBias != b.mipBias ||
        a.slots.Size() != b.slots.Size()) {
        return false;
    }

    for (usize index = 0; index < a.slots.Size(); ++index) {
        const RectLightAtlasSlot& left = a.slots[index];
        const RectLightAtlasSlot& right = b.slots[index];
        if (!SameSource(left.source, right.source) || left.source.mips != right.source.mips ||
            left.source.contentRevision != right.source.contentRevision ||
            !(left.source.swizzle == right.source.swizzle) || !(left.origin == right.origin) ||
            !(left.size == right.size)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::render
