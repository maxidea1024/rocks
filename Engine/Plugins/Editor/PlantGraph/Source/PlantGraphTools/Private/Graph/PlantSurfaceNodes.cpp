// 단면과 변위를 거는 노드(Docs/Design/Foliage 20장).
#include "PlantSurfaceNodes.h"

#include <PlantGraph/Body/PlantDisplacementSettings.generated.h>
#include <PlantGraph/Nodes/PlantProfileNodeSettings.generated.h>

namespace rocks::plant {

namespace {

Result<void> FailSurface(const PlantSettingsSource& source, ErrorCode error) noexcept {
    if (source.problem != nullptr) {
        *source.problem = PlantGraphProblemKind::BadSurface;
    }

    return Result<void>::Failure(error);
}

class PlantProfileLayer final : public PlantBodyLayer {
public:
    explicit PlantProfileLayer(SharedPtr<const PlantProfileShape> shape) noexcept
        : shape_(Move(shape)) {
    }

    PlantPinType Type() const noexcept override {
        return PlantPinType::PlantProfile;
    }

    Result<void> ApplyTo(PlantMeshBuilderSettings& /*settings*/,
                         PlantBodyAssets& assets) const noexcept override {
        assets.shape = shape_;
        return Result<void>::Success();
    }

private:
    SharedPtr<const PlantProfileShape> shape_;
};

class PlantDisplacementLayer final : public PlantBodyLayer {
public:
    PlantDisplacementLayer(Allocator& allocator, SharedPtr<const PlantHeightMap> heights) noexcept
        : settings(allocator), heights_(Move(heights)) {
    }

    PlantPinType Type() const noexcept override {
        return PlantPinType::Displacement;
    }

    Result<void> ApplyTo(PlantMeshBuilderSettings& to,
                         PlantBodyAssets& assets) const noexcept override {
        assets.heights = heights_;
        return to.displacement.TryCopyFrom(settings);
    }

    // 만들 때만 쓴다.
    PlantDisplacementSettings settings;

private:
    SharedPtr<const PlantHeightMap> heights_;
};

} // namespace

Result<void> TakePlantHeights(const PlantSettingsSource& source,
                              const PlantDisplacementSettings& settings,
                              SharedPtr<const PlantHeightMap>& heights) noexcept {
    heights = {};
    if (!settings.IsUsed()) {
        return Result<void>::Success();
    }

    if (source.surfaces == nullptr) {
        return FailSurface(source, ErrorCode::Unsupported);
    }

    auto found = source.surfaces->FindHeights(settings.texture);
    if (!found) {
        return FailSurface(source, found.Error());
    }

    heights = Move(found.Value());
    return Result<void>::Success();
}

Result<void> WarnOfSrgbHeights(const PlantHeightMap* heights, PlantNodeCall& call) noexcept {
    return heights != nullptr && heights->IsSrgb()
               ? call.warnings.TryPushBack({.kind = PlantGraphProblemKind::SrgbHeights})
               : Result<void>::Success();
}

Result<void> PlantProfileWork::Load(const PlantSettingsSource& source) noexcept {
    PlantProfileNodeSettings settings(source.allocator);
    if (auto loaded = LoadPlantSettings(source, settings); !loaded) {
        return loaded;
    }

    if (settings.profile.IsNull()) {
        return FailSurface(source, ErrorCode::NotFound);
    }

    if (source.surfaces == nullptr) {
        return FailSurface(source, ErrorCode::Unsupported);
    }

    auto found = source.surfaces->FindProfile(settings.profile);
    if (!found) {
        return FailSurface(source, found.Error());
    }

    shape_ = Move(found.Value());
    return Result<void>::Success();
}

Result<PlantValue> PlantProfileWork::Run(PlantNodeCall& call) const noexcept {
    auto layer = SharedPtr<PlantProfileLayer>::TryMake(call.allocator, shape_);
    return layer ? Result<PlantValue>::Success(
                       PlantValue::FromLayer(SharedPtr<const PlantBodyLayer>(Move(layer.Value()))))
                 : Result<PlantValue>::Failure(layer.Error());
}

Result<void> PlantDisplacementWork::Load(const PlantSettingsSource& source) noexcept {
    if (auto loaded = LoadPlantSettings(source, settings_); !loaded) {
        return loaded;
    }

    return TakePlantHeights(source, settings_, heights_);
}

Result<PlantValue> PlantDisplacementWork::Run(PlantNodeCall& call) const noexcept {
    if (auto warned = WarnOfSrgbHeights(heights_.Get(), call); !warned) {
        return Result<PlantValue>::Failure(warned.Error());
    }

    auto layer =
        SharedPtr<PlantDisplacementLayer>::TryMake(call.allocator, call.allocator, heights_);
    if (!layer) {
        return Result<PlantValue>::Failure(layer.Error());
    }

    if (auto copied = layer.Value()->settings.TryCopyFrom(settings_); !copied) {
        return Result<PlantValue>::Failure(copied.Error());
    }

    return Result<PlantValue>::Success(
        PlantValue::FromLayer(SharedPtr<const PlantBodyLayer>(Move(layer.Value()))));
}

} // namespace rocks::plant
