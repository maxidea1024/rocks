#include <IgnisCore/Atlas/PackLightmapAtlases.h>

#include <Base/Checked.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Lightmap/BakedAllocationLayers.h>

#include "AtlasRectPacker.h"
#include "RoundUpToPowerOfTwo.h"

namespace rocks::ignis {

namespace PackLightmapAtlases_cpp {

constexpr uint32 Alignment = 4;
constexpr uint32 MinMaxWidth = 8;
// 이보다 긴 변이 있어야 테두리가 있다.
constexpr uint32 MaxSizeWithoutBorder = 2;

uint32 Align(uint32 size) noexcept {
    return (size + Alignment - 1) / Alignment * Alignment;
}

// 담을 순서를 정하는 값이다.
struct Item {
    uint64 texels = 0;
    uint32 width = 0;
    uint32 request = 0;
};

class Packer {
public:
    Packer(Span<const LightmapAtlasRequest> requests, uint32 maxWidth,
           LightmapAtlasLayout& out) noexcept
        : requests_(requests), maxWidth_(maxWidth), out_(out),
          packers_(out.atlases.GetAllocator()) {
    }

    ErrorCode Run() noexcept {
        out_.atlases.Clear();
        out_.placements.Clear();
        Array<Item> items(out_.atlases.GetAllocator());
        if (!out_.placements.TryResize(requests_.Size()) || !items.TryReserve(requests_.Size())) {
            return ErrorCode::OutOfMemory;
        }

        for (usize index = 0; index < requests_.Size(); ++index) {
            const LightmapAtlasRequest& request = requests_[index];
            if (request.layers == 0) {
                continue;
            }

            if (!IsValid(request) || !HasSameLayers(request, items)) {
                return ErrorCode::InvalidArgument;
            }

            (void)items.TryPushBack(
                Item{static_cast<uint64>(Align(request.width)) * Align(request.height),
                     Align(request.width), static_cast<uint32>(index)});
        }

        algo::Sort(items.View(), [](const Item& left, const Item& right) noexcept {
            if (left.texels != right.texels) {
                return left.texels > right.texels;
            }

            return left.width != right.width ? left.width > right.width
                                             : left.request < right.request;
        });
        for (const Item& item : items) {
            if (const ErrorCode error = Place(item.request); error != ErrorCode::None) {
                return error;
            }
        }

        for (usize atlas = 0; atlas < packers_.Size(); ++atlas) {
            out_.atlases[atlas].width = packers_[atlas].Width();
            out_.atlases[atlas].height = packers_[atlas].Height();
        }

        return ErrorCode::None;
    }

private:
    static bool IsValid(const LightmapAtlasRequest& request) noexcept {
        return request.width != 0 && request.height != 0 && request.width <= LightmapAtlasMaxSize &&
               request.height <= LightmapAtlasMaxSize / 2;
    }

    // 하늘과 LQ 설정은 장면에 하나라 라이트맵 층은 모든 할당이 같다.
    bool HasSameLayers(const LightmapAtlasRequest& request,
                       const Array<Item>& items) const noexcept {
        return items.IsEmpty() ||
               ((requests_[items[0].request].layers ^ request.layers) & ~BakedShadowLayers) == 0;
    }

    ErrorCode TryPlace(uint32 request, uint32 atlas, bool& isPlaced) noexcept {
        AtlasRectPacker::Position position;
        const LightmapAtlasRequest& source = requests_[request];
        if (const ErrorCode error =
                packers_[atlas].Add(Align(source.width), Align(source.height), position);
            error != ErrorCode::None) {
            return error;
        }

        isPlaced = position.isFound;
        if (isPlaced) {
            out_.atlases[atlas].layers |= source.layers;
            out_.placements[request] = LightmapAtlasPlacement{atlas, position.x, position.y};
        }

        return ErrorCode::None;
    }

    ErrorCode Place(uint32 request) noexcept {
        const LightmapAtlasRequest& source = requests_[request];
        for (uint32 atlas = 0; atlas < packers_.Size(); ++atlas) {
            if (out_.atlases[atlas].level != source.level ||
                out_.atlases[atlas].group != source.group) {
                continue;
            }

            bool isPlaced = false;
            if (const ErrorCode error = TryPlace(request, atlas, isPlaced);
                error != ErrorCode::None || isPlaced) {
                return error;
            }
        }

        // 보통 크기에 들어가지 않는 할당은 자신이 들어가는 크기로 만든다.
        const uint32 width = Align(source.width);
        const uint32 height = Align(source.height);
        uint32 maxWidth = maxWidth_;
        if (width > maxWidth_ || height > maxWidth_ / 2) {
            maxWidth = RoundUpToPowerOfTwo(math::Max(width, height * 2));
        }

        const uint32 atlas = static_cast<uint32>(packers_.Size());
        if (!packers_.TryEmplaceBack(maxWidth, maxWidth / 2, out_.atlases.GetAllocator()) ||
            !out_.atlases.TryPushBack(
                LightmapAtlasSize{.level = source.level, .group = source.group})) {
            return ErrorCode::OutOfMemory;
        }

        bool isPlaced = false;
        return TryPlace(request, atlas, isPlaced);
    }

    Span<const LightmapAtlasRequest> requests_;
    uint32 maxWidth_;
    LightmapAtlasLayout& out_;
    Array<AtlasRectPacker> packers_;
};

} // namespace PackLightmapAtlases_cpp

ErrorCode PackLightmapAtlases(Span<const LightmapAtlasRequest> requests, uint32 maxWidth,
                              LightmapAtlasLayout& out) noexcept {
    using namespace PackLightmapAtlases_cpp;
    if (maxWidth < MinMaxWidth || maxWidth > LightmapAtlasMaxSize || !IsPowerOfTwo(maxWidth) ||
        requests.Size() >= BakeNoIndex) {
        return ErrorCode::InvalidArgument;
    }

    return Packer(requests, maxWidth, out).Run();
}

Vec4 LightmapCoordinateScaleBias(uint32 width, uint32 height,
                                 const LightmapAtlasPlacement& placement,
                                 const LightmapAtlasSize& atlas) noexcept {
    using namespace PackLightmapAtlases_cpp;
    const uint32 border = width > MaxSizeWithoutBorder && height > MaxSizeWithoutBorder ? 1u : 0u;
    const auto atlasWidth = static_cast<float>(atlas.width);
    const auto atlasHeight = static_cast<float>(atlas.height);
    return Vec4(static_cast<float>(width - 2 * border) / atlasWidth,
                static_cast<float>(height - 2 * border) / atlasHeight,
                static_cast<float>(placement.x + border) / atlasWidth,
                static_cast<float>(placement.y + border) / atlasHeight);
}

} // namespace rocks::ignis
