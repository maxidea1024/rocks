// 에셋에서 읽는 spline 감쇠 변조(Docs/Design/Terrain 8.12.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/PackageLoad.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Move.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/Layers/TerrainLayerInfo.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <TerrainTools/Spline/TerrainAssetSplineModulation.h>
#include <TerrainTools/Textures/TerrainTextureReading.h>
#include <TerrainTools/Textures/TerrainTextureStrips.h>
#include <Texture/Texture.generated.h>
#include <TextureTools/TextureLinearDecode.h>

namespace rocks {

namespace {

// layerInfo 패키지가 잃은 텍스처의 오류다. 잃은 텍스처가 없으면 None이다: 참조가 null인 것이
// "변조가 없다"는 뜻이다. layer info가 가리키는 텍스처는 변조뿐이다.
ErrorCode SplineModulationLostTexture(EditorPackageSet& set, const AssetId& layerInfo) noexcept {
    const EditorPackageInfo* const package = set.Find(layerInfo);
    if (package == nullptr) {
        return ErrorCode::None;
    }

    for (const PackageUnresolvedImport& missing : package->openUnresolved) {
        auto type = set.Registry().Types().Acquire(missing.type);
        if (type && type.Value().IsA(GeneratedType<Texture2D>::Id())) {
            return TerrainAssetClassError(missing.error);
        }
    }

    return ErrorCode::None;
}

// 형식에 channel이 있는지다. GA의 회색은 Red로 읽는다.
bool SplineModulationHasChannel(TextureSourceFormat format,
                                TerrainSplineModulationColorMask channel) noexcept {
    switch (format) {
    case TextureSourceFormat::G8:
    case TextureSourceFormat::G16:
    case TextureSourceFormat::R16F:
    case TextureSourceFormat::R32F:
        return channel == TerrainSplineModulationColorMask::Red;
    case TextureSourceFormat::GA8:
    case TextureSourceFormat::GA16:
        return channel == TerrainSplineModulationColorMask::Red ||
               channel == TerrainSplineModulationColorMask::Alpha;
    default:
        return true;
    }
}

float SplineModulationValue(const LinearColor& color,
                            TerrainSplineModulationColorMask channel) noexcept {
    switch (channel) {
    case TerrainSplineModulationColorMask::Green:
        return color.g;
    case TerrainSplineModulationColorMask::Blue:
        return color.b;
    case TerrainSplineModulationColorMask::Alpha:
        return color.a;
    case TerrainSplineModulationColorMask::Red:
        break;
    }

    return color.r;
}

} // namespace

Result<const TerrainSplineModulation*>
TerrainAssetSplineModulation::Find(const AssetId& layerInfo) noexcept {
    using Found = Result<const TerrainSplineModulation*>;
    if (!terrain::ConsoleSplineFalloffModulation()) {
        return Found::Success(nullptr);
    }

    Entry values;
    if (auto read = ReadValues(layerInfo, values); !read) {
        return Found::Failure(read.Error());
    }

    usize index = IndexOf(layerInfo);
    if (values.texture.IsNull()) {
        if (index < entries_.Size()) {
            (void)entries_.TryRemoveAtSwap(index);
        }

        return Found::Success(nullptr);
    }

    if (index == entries_.Size()) {
        auto made = UniquePtr<Entry>::TryMake(TerrainAllocator());
        if (!made) {
            return Found::Failure(made.Error());
        }

        if (auto added = entries_.TryPushBack(Move(made.Value())); !added) {
            return Found::Failure(added.Error());
        }
    }

    Entry& entry = *entries_[index];
    if (entry.isStale || entry.texture != values.texture || entry.channel != values.channel) {
        entry.modulation.samples.Reset();
    }

    entry.isStale = false;
    entry.layerInfo = layerInfo;
    entry.texture = values.texture;
    entry.channel = values.channel;
    entry.modulation.tiling = values.modulation.tiling;
    entry.modulation.bias = values.modulation.bias;
    entry.modulation.scale = values.modulation.scale;
    if (entry.modulation.samples.IsEmpty()) {
        if (auto read = ReadSamples(entry); !read) {
            entry.modulation.samples.Reset();
            return Found::Failure(read.Error());
        }
    }

    return Found::Success(&entry.modulation);
}

bool TerrainAssetSplineModulation::PackagesChanged(Span<const AssetId> packages) noexcept {
    bool isAnyStale = false;
    for (const UniquePtr<Entry>& entry : entries_) {
        bool isChanged = packages.IsEmpty();
        for (const AssetId& package : packages) {
            isChanged = isChanged || package == entry->texture;
        }

        // 갱신이 도는 동안 불릴 수도 있어 돌려준 값은 그대로 둔다. 이미 낡은 것도 알린다: 앞의
        // 바뀜을 읽지 못하고 실패한 갱신은 새 알림이 있어야 다시 돈다.
        if (isChanged) {
            entry->isStale = true;
            isAnyStale = true;
        }
    }

    return isAnyStale;
}

bool TerrainAssetSplineModulation::TakeSettingChange() noexcept {
    const bool isEnabled = terrain::ConsoleSplineFalloffModulation();
    const bool isChanged = isEnabled != wasEnabled_;
    wasEnabled_ = isEnabled;
    return isChanged;
}

Result<void> TerrainAssetSplineModulation::ReadValues(const AssetId& layerInfo,
                                                      Entry& entry) noexcept {
    auto opened = Open(layerInfo);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    EditorPackageSet& set = *opened.Value().set;
    ObjectAccessScope scope(set.Access());
    auto borrowed =
        set.Registry().Resolve<TerrainLayerInfo>(set.Access(), opened.Value().representative);
    if (!borrowed) {
        return Result<void>::Failure(TerrainAssetClassError(borrowed.Error()));
    }

    auto info = borrowed.Value().Get();
    if (!info) {
        return Result<void>::Failure(info.Error());
    }

    const TerrainLayerInfo& value = *info.Value();
    entry.channel = value.splineFalloffModulationColorMask;
    entry.modulation.tiling = value.splineFalloffModulationTiling;
    entry.modulation.bias = value.splineFalloffModulationBias;
    entry.modulation.scale = value.splineFalloffModulationScale;
    const ObjectHandle texture = value.splineFalloffModulationTexture.Handle();
    if (texture.IsNull()) {
        // 잃은 텍스처를 "없음"으로 보면 다른 감쇠로 칠한 결과가 저장된다.
        const ErrorCode lost = SplineModulationLostTexture(set, layerInfo);
        return lost == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(lost);
    }

    auto asset = set.Registry().Resolve<Texture2D>(set.Access(), texture);
    if (!asset) {
        return Result<void>::Failure(TerrainAssetClassError(asset.Error()));
    }

    auto pointer = asset.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    // 패키지의 대표 에셋만 id가 있다.
    entry.texture = pointer.Value()->Id();
    return entry.texture.IsNull() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                  : Result<void>::Success();
}

Result<void> TerrainAssetSplineModulation::ReadSamples(Entry& entry) noexcept {
    const auto decode = [&entry](const Texture2D& value,
                                 Span<const uint8> bulk) noexcept -> Result<void> {
        const TextureSource& source = value.source;
        if (!SplineModulationHasChannel(source.format, entry.channel)) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        Array<float>& samples = entry.modulation.samples;
        if (auto reserved = samples.TryReserve(usize{source.sizeX} * source.sizeY); !reserved) {
            return reserved;
        }

        const auto keep = [&](Span<const LinearColor> texels) noexcept {
            for (const LinearColor& texel : texels) {
                // 자리를 잡았으므로 실패하지 않는다.
                (void)samples.TryPushBack(SplineModulationValue(texel, entry.channel));
            }
        };
        entry.modulation.size =
            IntVec2(static_cast<int32>(source.sizeX), static_cast<int32>(source.sizeY));
        return DecodeTerrainTextureStrips(source, TextureSourceGammaOf(value), bulk, keep);
    };
    auto opened = Open(entry.texture);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const TerrainOpenedAsset& asset = opened.Value();
    return ReadTerrainTexture<Result<void>>(asset.set->Registry(), asset.set->Access(),
                                            asset.package, asset.representative, decode);
}

usize TerrainAssetSplineModulation::IndexOf(const AssetId& layerInfo) const noexcept {
    usize index = 0;
    while (index < entries_.Size() && entries_[index]->layerInfo != layerInfo) {
        ++index;
    }

    return index;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
