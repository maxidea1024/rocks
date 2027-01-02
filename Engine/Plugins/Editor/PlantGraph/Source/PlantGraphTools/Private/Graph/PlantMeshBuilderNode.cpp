// Mesh Builder 노드(Docs/Design/Foliage 17장).
#include "PlantMeshBuilderNode.h"

#include "PlantSurfaceNodes.h"

#include <Core/Move.h>
#include <PlantGraph/Nodes/PlantMeshBuilderSettings.generated.h>
#include <PlantGraphTools/Body/PlantBodyBuilding.h>

namespace rocks::plant {

namespace {

// 시트를 쓴다고 적었는데 시트나 띠가 없으면 경고한다. 오류: 할당 실패.
Result<void> WarnOfMissingBark(const PlantMeshBuilderSettings& settings,
                               const PlantBarkSheet* sheet, PlantNodeCall& call) noexcept {
    bool needsSheet = settings.displacement.NeedsBarkSheet();
    const Array<PlantMaterialLayer>& layers = settings.materials.layers;
    for (usize at = 0; at < layers.Size(); ++at) {
        needsSheet = needsSheet || layers[at].usesBarkSheet;
        if (sheet == nullptr || !layers[at].usesBarkSheet || at < sheet->slices.Size()) {
            continue;
        }

        if (auto warned =
                call.warnings.TryPushBack({.kind = PlantGraphProblemKind::MissingBarkStrip,
                                           .count = static_cast<uint32>(at) + 1});
            !warned) {
            return warned;
        }
    }

    return needsSheet && sheet == nullptr
               ? call.warnings.TryPushBack({.kind = PlantGraphProblemKind::MissingBarkSheet})
               : Result<void>::Success();
}

} // namespace

Result<void> PlantMeshBuilderWork::Load(const PlantSettingsSource& source) noexcept {
    if (auto loaded = LoadPlantSettings(source, settings_); !loaded) {
        return loaded;
    }

    return (source.connectedPins >> MeshBuilderDisplacementPin & 1) != 0
               ? Result<void>::Success()
               : TakePlantHeights(source, settings_.displacement, assets_.heights);
}

Result<PlantValue> PlantMeshBuilderWork::Run(PlantNodeCall& call) const noexcept {
    PlantMeshBuilderSettings applied(call.allocator);
    PlantBodyAssets assets = assets_;
    auto done = applied.TryCopyFrom(settings_);
    if (done) {
        done = WarnOfSrgbHeights(assets.heights.Get(), call);
    }

    const PlantSkeleton* skeleton = nullptr;
    for (const PlantNodeInput& input : call.inputs) {
        if (input.value.Is(PlantPinType::Skeleton)) {
            skeleton = &input.value.Skeleton();
        } else if (done) {
            done = input.value.BodyLayer().ApplyTo(applied, assets);
        }
    }

    if (done) {
        done = WarnOfMissingBark(applied, assets.sheet.Get(), call);
    }

    PlantBody body(call.allocator);
    if (done) {
        done =
            BuildPlantBody(applied, *skeleton, call.scheduler, body, call.cancel, assets.Surface());
        call.fault = done ? PlantSkeletonFault::None : FaultOfPlantWork(done.Error());
    }

    return done ? PlantValue::FromBody(call.allocator, Move(body), call.fault)
                : Result<PlantValue>::Failure(done.Error());
}

Result<void> ApplyPlantLayer(const PlantMeshDetailSettings& from,
                             PlantMeshBuilderSettings& to) noexcept {
    return to.details.TryCopyFrom(from);
}

Result<void> ApplyPlantLayer(const PlantBranchRadiusSettings& from,
                             PlantMeshBuilderSettings& to) noexcept {
    return to.radius.TryCopyFrom(from);
}

Result<void> ApplyPlantLayer(const PlantShapingSettings& from,
                             PlantMeshBuilderSettings& to) noexcept {
    return to.shaping.TryCopyFrom(from);
}

Result<void> ApplyPlantLayer(const PlantProfileDetailSettings& from,
                             PlantMeshBuilderSettings& to) noexcept {
    return to.profile.TryCopyFrom(from);
}

} // namespace rocks::plant
