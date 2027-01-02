// 편집 패키지의 원본에서 줄기의 단면과 높이 그림을 읽는다(Docs/Design/Foliage 20.4절).
#include "PlantAssetAccess.h"

#include <AssetRuntime/FilePackageBulkStore.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <PlantGraph/PlantProfile.generated.h>
#include <PlantGraphExport/PlantPackageSurfaces.h>
#include <Texture/Texture.generated.h>
#include <TextureTools/TextureLinearDecode.h>

namespace rocks::plant {

const PlantPackageSurfaces::Entry*
PlantPackageSurfaces::Known(const PlantPackageState& state) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.state == state) {
            return &entry;
        }
    }

    return nullptr;
}

Result<void> PlantPackageSurfaces::Remember(Entry&& entry) noexcept {
    for (Entry& known : entries_) {
        if (known.state.asset == entry.state.asset) {
            known = Move(entry);
            return Result<void>::Success();
        }
    }

    return entries_.TryPushBack(Move(entry));
}

Result<void> PlantPackageSurfaces::ReadHeights([[maybe_unused]] const Texture2D& texture,
                                               [[maybe_unused]] const EditorPackageInfo& package,
                                               [[maybe_unused]] PlantHeightMap& out) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    const TextureSource& source = texture.source;
    if (package.store == nullptr || source.format == TextureSourceFormat::Invalid) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto bytes = package.store->Read(source.bulk);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    Array<float> values(allocator_);
    if (auto decoded = DecodeTextureSourceChannel(source, bytes.Value(), values); !decoded) {
        return decoded;
    }

    const auto width = static_cast<uint32>(source.sizeX);
    const auto height = static_cast<uint32>(source.sizeY);
    const bool isSrgb = TextureSourceGammaOf(texture) != TextureSourceGamma::Linear;
    return out.Fill(width, height, Move(values), isSrgb);
#else
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<SharedPtr<const PlantHeightMap>>
PlantPackageSurfaces::FindHeights(const SoftObjectRef<Texture2D>& texture) noexcept {
    using Out = Result<SharedPtr<const PlantHeightMap>>;
    auto object = OpenPlantAsset(packages_, texture);
    if (!object) {
        return Out::Failure(object.Error());
    }

    const EditorPackageInfo& package = *packages_.Find(texture.asset);
    const PlantPackageState state = PlantPackageState::Of(package);
    if (const Entry* const known = Known(state); known != nullptr) {
        return Out::Success(known->heights);
    }

    auto made = SharedPtr<PlantHeightMap>::TryMake(allocator_, allocator_);
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto read =
            ReadPlantAsset<Texture2D>(packages_.Registry(), packages_.Access(), object.Value(),
                                      [&](const Texture2D& value) noexcept {
                                          return ReadHeights(value, package, *made.Value());
                                      });
        !read) {
        return Out::Failure(read.Error());
    }

    SharedPtr<const PlantHeightMap> heights(Move(made.Value()));
    auto kept = Remember({.state = state, .heights = heights, .shape = {}});
    return kept ? Out::Success(Move(heights)) : Out::Failure(kept.Error());
}

Result<PlantImageSize>
PlantPackageSurfaces::FindSize(const SoftObjectRef<Texture2D>& texture) noexcept {
    using Out = Result<PlantImageSize>;
    auto object = OpenPlantAsset(packages_, texture);
    if (!object) {
        return Out::Failure(object.Error());
    }

    PlantImageSize size;
    auto read = ReadPlantAsset<Texture2D>(packages_.Registry(), packages_.Access(), object.Value(),
                                          [&]([[maybe_unused]] const Texture2D& value) noexcept {
#if ROCKS_WITH_EDITOR_DATA
                                              size = {.width = value.source.sizeX,
                                                      .height = value.source.sizeY};
#endif
                                              return Result<void>::Success();
                                          });
    if (!read) {
        return Out::Failure(read.Error());
    }

    return size.width > 0 && size.height > 0 ? Out::Success(size)
                                             : Out::Failure(ErrorCode::NotFound);
}

Result<SharedPtr<const PlantProfileShape>>
PlantPackageSurfaces::FindProfile(const SoftObjectRef<PlantProfile>& profile) noexcept {
    using Out = Result<SharedPtr<const PlantProfileShape>>;
    auto object = OpenPlantAsset(packages_, profile);
    if (!object) {
        return Out::Failure(object.Error());
    }

    const PlantPackageState state = PlantPackageState::Of(*packages_.Find(profile.asset));
    if (const Entry* const known = Known(state); known != nullptr) {
        return Out::Success(known->shape);
    }

    auto made = SharedPtr<PlantProfileShape>::TryMake(allocator_, allocator_);
    if (!made) {
        return Out::Failure(made.Error());
    }

    Array<float> radii(allocator_);
    if (auto read =
            ReadPlantAsset<PlantProfile>(packages_.Registry(), packages_.Access(), object.Value(),
                                         [&]([[maybe_unused]] const PlantProfile& value) noexcept {
#if ROCKS_WITH_EDITOR_DATA
                                             return radii.TryAppend(value.radii.View());
#else
                return Result<void>::Success();
#endif
                                         });
        !read) {
        return Out::Failure(read.Error());
    }

    if (auto filled = made.Value()->Fill(Move(radii)); !filled) {
        return Out::Failure(filled.Error());
    }

    SharedPtr<const PlantProfileShape> shape(Move(made.Value()));
    auto kept = Remember({.state = state, .heights = {}, .shape = shape});
    return kept ? Out::Success(Move(shape)) : Out::Failure(kept.Error());
}

bool PlantPackageSurfaces::DropChanged() noexcept {
    const usize before = entries_.Size();
    for (usize at = entries_.Size(); at > 0; --at) {
        if (!entries_[at - 1].state.IsCurrent(packages_)) {
            (void)entries_.TryRemoveAt(at - 1);
        }
    }

    return entries_.Size() != before;
}

void PlantPackageSurfaces::Clear() noexcept {
    entries_.Clear();
}

} // namespace rocks::plant
