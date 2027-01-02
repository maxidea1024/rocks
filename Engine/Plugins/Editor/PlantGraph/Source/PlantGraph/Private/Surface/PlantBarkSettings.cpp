// Bark Sheet 설정의 복사와 검증이다(Docs/Design/Foliage 20.5절). 범위는 선언의 Min과 Max와 같다.
#include <Core/Move.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.h>

namespace rocks::plant {

namespace {

template <class Item>
Result<void> CopyBarkItems(const Array<Item>& from, Array<Item>& to) noexcept {
    Array<Item> copies(to.GetAllocator());
    for (const Item& item : from) {
        Item copy(to.GetAllocator());
        auto copied = copy.TryCopyFrom(item);
        if (copied) {
            copied = copies.TryPushBack(Move(copy));
        }

        if (!copied) {
            return copied;
        }
    }

    to = Move(copies);
    return Result<void>::Success();
}

} // namespace

Result<void> PlantBarkTexture::TryCopyFrom(const PlantBarkTexture& other) noexcept {
    if (auto copied = customName.TryAssign(other.customName.View()); !copied) {
        return copied;
    }

    channel = other.channel;
    return texture.TryAssign(other.texture);
}

Result<void> PlantBarkStrip::TryCopyFrom(const PlantBarkStrip& other) noexcept {
    if (auto copied = CopyBarkItems(other.textures, textures); !copied) {
        return copied;
    }

    width = other.width;
    padding = other.padding;
    tilesAround = other.tilesAround;
    tilesAlong = other.tilesAlong;
    return Result<void>::Success();
}

Result<void> PlantBarkStrip::Validate(const PlantBarkStrip& strip) noexcept {
    // NaN은 어느 비교에도 들지 않는다.
    const bool isValid = strip.width >= 0.001f && strip.width <= 100.0f && strip.padding >= 0.0f &&
                         strip.padding <= 0.45f && strip.tilesAround >= 1 &&
                         strip.tilesAround <= 64 && strip.tilesAlong >= 1 && strip.tilesAlong <= 64;
    if (!isValid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PlantBarkTexture& texture : strip.textures) {
        if (auto valid = PlantBarkTexture::Validate(texture); !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantBarkSheetSettings::TryCopyFrom(const PlantBarkSheetSettings& other) noexcept {
    if (auto copied = folder.TryAssign(other.folder.View()); !copied) {
        return copied;
    }

    if (auto copied = assetName.TryAssign(other.assetName.View()); !copied) {
        return copied;
    }

    if (auto copied = material.TryAssign(other.material); !copied) {
        return copied;
    }

    resolution = other.resolution;
    return CopyBarkItems(other.strips, strips);
}

Result<void> PlantBarkSheetSettings::Validate(const PlantBarkSheetSettings& settings) noexcept {
    for (const PlantBarkStrip& strip : settings.strips) {
        if (auto valid = PlantBarkStrip::Validate(strip); !valid) {
            return valid;
        }
    }

    return settings.resolution <= PlantBarkResolution::Size16384
               ? settings.material.Validate()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::plant
