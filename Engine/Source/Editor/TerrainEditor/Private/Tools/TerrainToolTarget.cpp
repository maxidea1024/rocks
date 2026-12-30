// 지형 도구의 대상(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainToolTarget.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/Query/TerrainRayHoles.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldRayHit.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/World/TerrainToolLayer.h>
#include <World/World.h>

namespace rocks {

TerrainToolTarget::TerrainToolTarget(World& world, TerrainEditorWorldService& service,
                                     editor::TransactionHistory& history) noexcept
    : world_(world), service_(service), history_(history) {
}

void TerrainToolTarget::SetTerrain(const Guid& terrainGuid) noexcept {
    if (terrainGuid_ == terrainGuid) {
        return;
    }

    layerChoices_.Set(terrainGuid_, layerGuid_);
    terrainGuid_ = terrainGuid;
    layerGuid_ = layerChoices_.Find(terrainGuid);
    paintLayer_ = Name{};
    candidates_.Clear();
    candidatesReady_ = false;
}

void TerrainToolTarget::ReleaseEditLayers(TerrainEditLayerChoices& choices) noexcept {
    layerChoices_.Set(terrainGuid_, layerGuid_);
    choices = Move(layerChoices_);
}

void TerrainToolTarget::AdoptEditLayers(TerrainEditLayerChoices&& choices) noexcept {
    layerChoices_ = Move(choices);
}

TerrainWorldSubsystem* TerrainToolTarget::Subsystem() const noexcept {
    return world_.GetSubsystem<TerrainWorldSubsystem>();
}

const TerrainInfo* TerrainToolTarget::Info() const noexcept {
    const TerrainWorldSubsystem* subsystem = Subsystem();
    return subsystem != nullptr && !(terrainGuid_ == Guid{}) ? subsystem->FindInfo(terrainGuid_)
                                                             : nullptr;
}

TerrainSelection* TerrainToolTarget::Selection() const noexcept {
    TerrainWorldSubsystem* subsystem = Subsystem();
    return subsystem != nullptr && !(terrainGuid_ == Guid{})
               ? subsystem->FindSelection(terrainGuid_)
               : nullptr;
}

TerrainWorldDisplay* TerrainToolTarget::Display() const noexcept {
    return service_.FindDisplay(world_);
}

TerrainEditorMerge* TerrainToolTarget::Merge() const noexcept {
    return service_.Find(world_);
}

TerrainEditorSplineMeshUpdate* TerrainToolTarget::SplineMeshes() const noexcept {
    return service_.FindSplineMeshUpdate(world_);
}

bool TerrainToolTarget::HasOwner() const noexcept {
    const TerrainInfo* info = Info();
    return info != nullptr && !info->Owner().IsNull();
}

int32 TerrainToolTarget::ComponentSizeQuads() const noexcept {
    const TerrainInfo* info = Info();
    return info != nullptr ? info->ComponentSizeQuads() : 0;
}

Optional<int32> TerrainToolTarget::RegionGridSize() const noexcept {
    const TerrainInfo* info = Info();
    Optional<int32> size;
    if (info != nullptr) {
        // 주인이 없으면 비어 있다.
        (void)world_.With<Terrain>(info->Owner(), [&](const Terrain& owner) noexcept {
            size = owner.gridSizeInComponents;
        });
    }

    return size;
}

Optional<Transform> TerrainToolTarget::Frame() const noexcept {
    TerrainWorldSubsystem* subsystem = Subsystem();
    return Info() != nullptr ? subsystem->TerrainToWorld(terrainGuid_) : Optional<Transform>();
}

Optional<TerrainHeightRange> TerrainToolTarget::HeightRange() const noexcept {
    const Optional<Transform> frame = Frame();
    if (!frame) {
        return {};
    }

    const auto heightOf = [&frame](uint16 stored) noexcept {
        return frame->TransformPoint(Vec3d(0.0, 0.0, TerrainHeightCodec::ToLocalHeight(stored))).z;
    };
    const double low = heightOf(0);
    const double high = heightOf(static_cast<uint16>(TerrainHeightCodec::MaxValue));
    return TerrainHeightRange{.least = math::Min(low, high),
                              .middle = heightOf(static_cast<uint16>(TerrainHeightCodec::MidValue)),
                              .most = math::Max(low, high)};
}

Optional<double> TerrainToolTarget::StoredHeight(double worldHeight) const noexcept {
    const Optional<Transform> frame = Frame();
    if (!frame || frame->scale.z == 0.0) {
        return {};
    }

    const double local = (worldHeight - frame->translation.z) / frame->scale.z;
    const uint16 stored = TerrainHeightCodec::FromLocalHeight(static_cast<float>(local));
    return frame->TransformPoint(Vec3d(0.0, 0.0, TerrainHeightCodec::ToLocalHeight(stored))).z;
}

double TerrainToolTarget::VertexSpacing() const noexcept {
    const Optional<Transform> frame = Frame();
    return frame ? math::Abs(frame->scale.x) : 0.0;
}

Guid TerrainToolTarget::EditLayer() const noexcept {
    const ObjectHandle layer = EditLayerObject();
    if (layer.IsNull()) {
        return Guid{};
    }

    const auto guid = world_.With<TerrainEditLayer>(
        layer, [](TerrainEditLayer& value) noexcept { return value.guid; });
    return guid ? guid.Value() : Guid{};
}

ObjectHandle TerrainToolTarget::EditLayerObject() const noexcept {
    const TerrainInfo* info = Info();
    if (info == nullptr || info->Owner().IsNull()) {
        return ObjectHandle{};
    }

    ObjectHandle bottom{};
    for (usize index = 0;; ++index) {
        // 목록의 끝이거나 읽지 못하는 주인이면 null이다.
        const auto layer = world_.With<Terrain>(info->Owner(), [index](Terrain& owner) noexcept {
            return index < owner.editLayers.Size() ? owner.editLayers[index] : ObjectHandle{};
        });
        if (!layer || layer.Value().IsNull()) {
            return bottom;
        }

        const auto guid = world_.With<TerrainEditLayer>(
            layer.Value(), [](TerrainEditLayer& value) noexcept { return value.guid; });
        if (!guid) {
            return bottom;
        }

        if (guid.Value() == layerGuid_) {
            return layer.Value();
        }

        bottom = index == 0 ? layer.Value() : bottom;
    }
}

Result<TerrainEditLayerRefusal> TerrainToolTarget::CheckEditLayer() const noexcept {
    const Guid layer = EditLayer();
    return layer == Guid{} ? Result<TerrainEditLayerRefusal>::Failure(ErrorCode::NotFound)
                           : CheckTerrainToolLayer(world_, terrainGuid_, layer);
}

const TerrainInfoLayer* TerrainToolTarget::PaintLayer() const noexcept {
    const TerrainInfo* info = Info();
    const usize count = info != nullptr ? info->LayerCount() : 0;
    const TerrainInfoLayer* first = nullptr;
    for (usize index = 0; index < count; ++index) {
        const TerrainInfoLayer& layer = info->LayerAt(index);
        if (layer.layerInfo == EngineTerrainHoleLayerId) {
            continue;
        }

        if (layer.layerName == paintLayer_) {
            return &layer;
        }

        first = first == nullptr ? &layer : first;
    }

    return first;
}

bool TerrainToolTarget::HitsTerrain(const Guid& terrainGuid, const Ray<double>& ray) noexcept {
    TerrainWorldSubsystem* const subsystem = Subsystem();
    return subsystem != nullptr && ray.IsValid() &&
           subsystem
               ->RayCast(terrainGuid, ray.origin, ray.direction,
                         platform::PlatformMath::Infinity<double>(), TerrainRayHoles::Solid)
               .HasValue();
}

Optional<TerrainToolHit> TerrainToolTarget::HitSurface(const Ray<double>& ray) noexcept {
    TerrainWorldSubsystem* subsystem = Subsystem();
    if (Info() == nullptr || !ray.IsValid()) {
        return {};
    }

    // 구멍을 지나가면 구멍 위에서 붓이 사라져 다시 메울 수 없다.
    const auto hit =
        subsystem->RayCast(terrainGuid_, ray.origin, ray.direction,
                           platform::PlatformMath::Infinity<double>(), TerrainRayHoles::Solid);
    if (!hit) {
        return {};
    }

    const Optional<Transform> frame = subsystem->TerrainToWorld(terrainGuid_);
    if (!frame) {
        return {};
    }

    const auto local = frame->TryInverseTransformPoint(hit->position);
    if (!local) {
        return {};
    }

    return TerrainToolHit{.position = Vec2d(local.Value().x, local.Value().y),
                          .height = local.Value().z,
                          .distance = hit->distance};
}

Optional<TerrainToolHit> TerrainToolTarget::HitAddable(const Ray<double>& ray) noexcept {
    const Optional<TerrainToolHit> surface = HitSurface(ray);
    if (Info() == nullptr || !ray.IsValid()) {
        return surface;
    }

    const Optional<Transform> frame = Subsystem()->TerrainToWorld(terrainGuid_);
    if (!frame) {
        return surface;
    }

    const auto origin = frame->TryInverseTransformPoint(ray.origin);
    const auto direction = frame->TryInverseTransformVector(ray.direction);
    if (!origin || !direction) {
        return surface;
    }

    const Optional<TerrainAddCandidateHit> cell =
        Candidates().RayCast(origin.Value(), direction.Value());
    if (!cell || (surface && surface->distance <= cell->distance)) {
        return surface;
    }

    return TerrainToolHit{.position = Vec2d(cell->position.x, cell->position.y),
                          .height = cell->position.z,
                          .distance = cell->distance};
}

Result<void> TerrainToolTarget::ComponentsAt(Span<const IntVec2> keys,
                                             Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    const TerrainInfo* info = Info();
    if (info == nullptr) {
        return Result<void>::Success();
    }

    for (const IntVec2 key : keys) {
        const ObjectHandle component = info->FindComponent(key);
        if (component.IsNull()) {
            continue;
        }

        if (auto pushed = out.TryPushBack(component); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

const TerrainAddCandidates& TerrainToolTarget::Candidates() noexcept {
    const TerrainInfo* info = Info();
    if (info == nullptr) {
        candidates_.Clear();
        candidatesReady_ = false;
        return candidates_;
    }

    if (candidatesReady_ && candidatesSerial_ == info->Serial() &&
        candidatesRevision_ == info->ComponentsRevision()) {
        return candidates_;
    }

    // 실패해도 같은 지형으로 다시 하지 않는다(칸이 바뀌거나 InvalidateCandidates 뒤에 한다).
    candidatesReady_ = true;
    candidatesSerial_ = info->Serial();
    candidatesRevision_ = info->ComponentsRevision();
    if (auto built = candidates_.Rebuild(world_, terrainGuid_); !built) {
        Log::Error(LogTerrainEditor,
                   "The cells that can be added to terrain {Terrain} could not be found: {Error}",
                   terrainGuid_, ErrorCodeName(built.Error()));
    }

    return candidates_;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
