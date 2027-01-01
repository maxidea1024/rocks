// 단면과 변위를 거는 노드(Docs/Design/Foliage 20장).
#include "PlantSurfaceNodes.h"

#include "PlantHashPart.h"

#include <PlantGraph/Body/PlantDisplacementSettings.generated.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.generated.h>
#include <PlantGraph/Nodes/PlantProfileNodeSettings.generated.h>
#include <PlantGraphTools/Surface/PlantBarkLayout.h>

namespace rocks::plant {

namespace {

Result<void> FailSurface(const PlantSettingsSource& source, ErrorCode error,
                         uint32 strip = 0) noexcept {
    if (source.problem != nullptr) {
        source.problem->kind = PlantGraphProblemKind::BadSurface;
        source.problem->count = strip;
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

PlantGraphProblemKind ProblemOfBark(PlantBarkFault fault) noexcept {
    switch (fault) {
    case PlantBarkFault::EmptyStrip:
        return PlantGraphProblemKind::BarkEmptyStrip;
    case PlantBarkFault::RepeatedChannel:
        return PlantGraphProblemKind::BarkRepeatedChannel;
    case PlantBarkFault::UnnamedChannel:
        return PlantGraphProblemKind::BarkUnnamedChannel;
    case PlantBarkFault::TooNarrow:
        return PlantGraphProblemKind::BarkTooNarrow;
    case PlantBarkFault::TooWide:
        return PlantGraphProblemKind::BarkTooWide;
    default:
        return PlantGraphProblemKind::BarkNoStrips;
    }
}

Result<void> FailBark(const PlantSettingsSource& source, const PlantBarkProblem& problem) noexcept {
    if (source.problem != nullptr) {
        source.problem->kind = ProblemOfBark(problem.fault);
        source.problem->count = problem.fault == PlantBarkFault::NoStrips ? 0 : problem.strip + 1;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 비율이 이보다 다르면 늘어난 것이 눈에 띈다.
constexpr double WidestStretch = 1.01;

bool HaveSameShape(const PlantImageSize& left, const PlantImageSize& right) noexcept {
    const double a = static_cast<double>(left.width) * right.height;
    const double b = static_cast<double>(right.width) * left.height;
    return a <= b * WidestStretch && b <= a * WidestStretch;
}

class PlantBarkSheetLayer final : public PlantBodyLayer {
public:
    explicit PlantBarkSheetLayer(SharedPtr<const PlantBarkSheet> sheet) noexcept
        : sheet_(Move(sheet)) {
    }

    PlantPinType Type() const noexcept override {
        return PlantPinType::BarkSheet;
    }

    Result<void> ApplyTo(PlantMeshBuilderSettings& /*settings*/,
                         PlantBodyAssets& assets) const noexcept override {
        assets.sheet = sheet_;
        return Result<void>::Success();
    }

private:
    SharedPtr<const PlantBarkSheet> sheet_;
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
    if (!settings.NeedsTexture()) {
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

Result<void> PlantBarkSheetWork::ReadStrip(const PlantSettingsSource& source,
                                           const PlantBarkStrip& strip, uint32 number,
                                           PlantBarkSlice& slice, PlantImageSize& size) noexcept {
    bool isMixed = false;
    for (usize at = 0; at < strip.textures.Size(); ++at) {
        const PlantBarkTexture& texture = strip.textures[at];
        if (texture.texture.IsNull()) {
            return FailSurface(source, ErrorCode::NotFound, number);
        }

        auto found = source.surfaces->FindSize(texture.texture);
        if (!found) {
            return FailSurface(source, found.Error(), number);
        }

        size = at == 0 ? found.Value() : size;
        isMixed = isMixed || !HaveSameShape(size, found.Value());
        if (texture.channel != PlantBarkChannel::Displacement) {
            continue;
        }

        auto heights = source.surfaces->FindHeights(texture.texture);
        if (!heights) {
            return FailSurface(source, heights.Error(), number);
        }

        slice.heights = Move(heights.Value());
        if (slice.heights->IsSrgb()) {
            if (auto warned = warnings_.TryPushBack(
                    {.kind = PlantGraphProblemKind::SrgbHeights, .count = number});
                !warned) {
                return warned;
            }
        }
    }

    return isMixed ? warnings_.TryPushBack(
                         {.kind = PlantGraphProblemKind::BarkMixedShapes, .count = number})
                   : Result<void>::Success();
}

Result<void> PlantBarkSheetWork::Load(const PlantSettingsSource& source) noexcept {
    PlantBarkSheetSettings settings(source.allocator);
    if (auto loaded = LoadPlantSettings(source, settings); !loaded) {
        return loaded;
    }

    PlantBarkProblem problem = CheckPlantBark(settings);
    if (problem.fault != PlantBarkFault::None) {
        return FailBark(source, problem);
    }

    if (source.surfaces == nullptr) {
        return FailSurface(source, ErrorCode::Unsupported);
    }

    auto sheet = SharedPtr<PlantBarkSheet>::TryMake(allocator_, allocator_);
    if (!sheet) {
        return Result<void>::Failure(sheet.Error());
    }

    Array<PlantBarkSlice>& slices = sheet.Value()->slices;
    Array<PlantImageSize> sizes(allocator_);
    auto made = slices.TryResize(settings.strips.Size());
    if (made) {
        made = sizes.TryResize(settings.strips.Size());
    }

    if (made && !settings.material.IsNull()) {
        made = sheet.Value()->material.TryAssign(settings.material.asset,
                                                 settings.material.objectPath.View());
    }

    for (usize at = 0; made && at < slices.Size(); ++at) {
        made = ReadStrip(source, settings.strips[at], static_cast<uint32>(at) + 1, slices[at],
                         sizes[at]);
    }

    if (!made) {
        return made;
    }

    Array<PlantBarkArea> areas(allocator_);
    if (auto placed = PlacePlantBark(settings, sizes.View(), areas, problem); !placed) {
        return problem.fault != PlantBarkFault::None ? FailBark(source, problem) : Move(placed);
    }

    ContentHasher hasher;
    for (usize at = 0; at < slices.Size(); ++at) {
        const PlantBarkStrip& strip = settings.strips[at];
        PlantBarkSlice& slice = slices[at];
        slice.uRange = areas[at].RangeIn(PixelsOf(settings.resolution));
        slice.tilesAround = static_cast<float>(strip.tilesAround);
        slice.tilesAlong = static_cast<float>(strip.tilesAlong);
        slice.vPerTurn =
            static_cast<float>(static_cast<double>(strip.tilesAround) * sizes[at].width /
                               (static_cast<double>(sizes[at].height) * strip.tilesAlong));
        const uint32 size[] = {sizes[at].width, sizes[at].height, slice.heights ? 1u : 0u};
        HashPlantPart(hasher, AsBytes(Span<const uint32>(size)));
        if (slice.heights) {
            hasher.Update(Span<const uint8>(slice.heights->Hash().bytes));
        }
    }

    hash_ = hasher.Finish();
    sheet_ = Move(sheet.Value());
    return Result<void>::Success();
}

Result<PlantValue> PlantBarkSheetWork::Run(PlantNodeCall& call) const noexcept {
    if (auto warned = call.warnings.TryAppend(warnings_.View()); !warned) {
        return Result<PlantValue>::Failure(warned.Error());
    }

    auto layer = SharedPtr<PlantBarkSheetLayer>::TryMake(call.allocator, sheet_);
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
