// 지형 패치를 지형에 붙이기와 검사(Docs/Design/Terrain 15.8절 — UE LandscapePatchComponent.cpp).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "../World/TerrainWorldNames.h"
#include "TerrainPatchChange.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Object/NativeClass.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainPatchLayer.generated.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSettings.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TerrainTools/Patch/TerrainPatchLayerEntry.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <World/EntityRef.h>
#include <World/World.h>

namespace rocks {

StringView TerrainPatchProblemReason(TerrainPatchProblem problem) noexcept {
    switch (problem) {
    case TerrainPatchProblem::Unbound:
        return "it is not assigned to a terrain and an edit layer";
    case TerrainPatchProblem::TerrainMissing:
        return "its terrain is not loaded or was deleted";
    case TerrainPatchProblem::OtherTerrain:
        return "its edit layer belongs to another terrain";
    case TerrainPatchProblem::LayerMissing:
        return "its terrain does not have its edit layer";
    case TerrainPatchProblem::NotPatchLayer:
        return "its edit layer is not a patch layer";
    case TerrainPatchProblem::PaintLayerMissing:
        return "one of its weight patches names a paint layer that its terrain does not have";
    case TerrainPatchProblem::None:
        break;
    }

    return {};
}

namespace {

enum class PatchLayerKind : uint8 {
    Missing,
    Other,
    Patch
};

// 패치 하나에서 붙이기에 쓰는 값이다.
struct PatchBindingFacts {
    bool isEnabled = false;
    // 가리키는 지형이 있는지다. 찾지 못했을 수 있다.
    bool namesTerrain = false;
    // 가리키는 지형의 주인이다. World에 등록된 지형이 아니면 null이다.
    ObjectHandle terrain{};
    Guid editLayer{};
    Vec3d location{};
    // 텍스처를 고른 weight 패치의 칠 layer 이름이다. 구멍은 뺀다.
    Array<Name> paintLayers{TerrainAllocator()};
};

// 값이 있는 weight 패치의 칠 layer 이름을 모은다.
Result<void> PatchReadPaintLayers(const TerrainPatchComponent& patch, Array<Name>& out) noexcept {
    const TerrainTexturePatch* const texture = patch.AsTexture();
    if (texture == nullptr) {
        return Result<void>::Success();
    }

    for (const TerrainWeightPatch& weight : texture->WeightPatches()) {
        if (weight.editVisibility || weight.source == TerrainPatchSourceKind::None ||
            (weight.source == TerrainPatchSourceKind::TextureAsset &&
             weight.texture.asset.IsNull())) {
            continue;
        }

        if (auto added = out.TryPushBack(weight.layerName); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 주인이 owner인 지형에 정의 에셋이 있는 칠 layer가 names 모두에 있는지다.
bool PatchHasPaintLayers(const TerrainWorldSubsystem& subsystem, ObjectHandle owner,
                         Span<const Name> names) noexcept {
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        const TerrainInfo& info = subsystem.InfoAt(index);
        for (usize name = 0; info.Owner() == owner && name < names.Size(); ++name) {
            const TerrainInfoLayer* const found =
                names[name].IsNone() ? nullptr : info.FindLayer(names[name]);
            if (found == nullptr || found->layerInfo.IsNull()) {
                return false;
            }
        }
    }

    return true;
}

// edit layer가 있는 지형이다.
struct PatchLayerPlace {
    ObjectHandle terrain{};
    PatchLayerKind kind = PatchLayerKind::Missing;
};

bool PatchIsTerrainOwner(const TerrainWorldSubsystem& subsystem, ObjectHandle object) noexcept {
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        if (!object.IsNull() && subsystem.InfoAt(index).Owner() == object) {
            return true;
        }
    }

    return false;
}

Result<PatchBindingFacts> PatchReadFacts(World& world, const TerrainWorldSubsystem& subsystem,
                                         ObjectHandle patch) noexcept {
    using FactsResult = Result<PatchBindingFacts>;
    PatchBindingFacts facts;
    EntityRef terrain(TerrainAllocator());
    auto read = world.With<TerrainPatchComponent>(
        patch, [&](TerrainPatchComponent& component) noexcept -> Result<void> {
            facts.isEnabled = component.IsPatchEnabled();
            facts.namesTerrain = !component.TerrainRef().IsNull();
            facts.editLayer = component.EditLayer();
            facts.location = component.WorldLocation();
            auto ref = component.TerrainRef().ToRef(TerrainAllocator());
            if (!ref) {
                return Result<void>::Failure(ref.Error());
            }

            terrain = Move(ref.Value());
            return PatchReadPaintLayers(component, facts.paintLayers);
        });
    if (!read) {
        return FactsResult::Failure(read.Error());
    }

    if (facts.namesTerrain) {
        auto level = world.GetActorLevel(world.GetOwningActor(patch));
        if (!level) {
            return FactsResult::Failure(level.Error());
        }

        const ObjectHandle resolved = world.Resolve(terrain, level.Value());
        facts.terrain = PatchIsTerrainOwner(subsystem, resolved) ? resolved : ObjectHandle{};
    }

    return FactsResult::Success(Move(facts));
}

// 주인 owner의 edit layer마다 visit(GUID, 패치 layer인지)를 부른다. 참을 돌려주면 멈춘다.
template <class Visit>
Result<void> PatchForEachLayer(World& world, ObjectHandle owner, Visit&& visit) noexcept {
    return world.With<Terrain>(owner, [&](Terrain& terrain) noexcept -> Result<void> {
        for (usize index = 0; index < terrain.editLayers.Size(); ++index) {
            const ObjectHandle handle = terrain.editLayers[index];
            Guid guid;
            if (auto read = world.With<TerrainEditLayer>(
                    handle, [&](TerrainEditLayer& layer) noexcept { guid = layer.guid; });
                !read) {
                return Result<void>::Failure(read.Error());
            }

            const bool isPatch =
                world.With<TerrainPatchLayer>(handle, [](TerrainPatchLayer&) noexcept {}).IsOk();
            if (visit(guid, isPatch)) {
                break;
            }
        }

        return Result<void>::Success();
    });
}

Result<PatchLayerKind> PatchFindLayer(World& world, ObjectHandle owner,
                                      const Guid& layer) noexcept {
    PatchLayerKind kind = PatchLayerKind::Missing;
    auto read = PatchForEachLayer(world, owner, [&](const Guid& guid, bool isPatch) noexcept {
        if (guid != layer) {
            return false;
        }

        kind = isPatch ? PatchLayerKind::Patch : PatchLayerKind::Other;
        return true;
    });
    return read ? Result<PatchLayerKind>::Success(kind)
                : Result<PatchLayerKind>::Failure(read.Error());
}

// layer가 있는 지형을 찾는다. preferred(null이어도 된다)를 먼저 본다.
Result<PatchLayerPlace> PatchFindLayerPlace(World& world, const TerrainWorldSubsystem& subsystem,
                                            const Guid& layer, ObjectHandle preferred) noexcept {
    using PlaceResult = Result<PatchLayerPlace>;
    if (layer == Guid{}) {
        return PlaceResult::Success(PatchLayerPlace{});
    }

    if (!preferred.IsNull()) {
        auto kind = PatchFindLayer(world, preferred, layer);
        if (!kind) {
            return PlaceResult::Failure(kind.Error());
        }

        if (kind.Value() != PatchLayerKind::Missing) {
            return PlaceResult::Success(PatchLayerPlace{preferred, kind.Value()});
        }
    }

    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        const ObjectHandle owner = subsystem.InfoAt(index).Owner();
        if (owner.IsNull() || owner == preferred) {
            continue;
        }

        auto kind = PatchFindLayer(world, owner, layer);
        if (!kind) {
            return PlaceResult::Failure(kind.Error());
        }

        if (kind.Value() != PatchLayerKind::Missing) {
            return PlaceResult::Success(PatchLayerPlace{owner, kind.Value()});
        }
    }

    return PlaceResult::Success(PatchLayerPlace{});
}

int32 PatchCell(double vertex, int32 quads) noexcept {
    // 지형의 칸 번호는 이보다 훨씬 작다.
    constexpr double CellLimit = 1.0e6;
    return static_cast<int32>(
        math::Clamp(math::Floor(vertex / static_cast<double>(quads)), -CellLimit, CellLimit));
}

// 패치의 원점 아래에 component가 있는 지형이다. 없으면 색인의 첫 지형, 지형이 없으면 null이다.
ObjectHandle PatchChooseTerrain(TerrainWorldSubsystem& subsystem, const Vec3d& location) noexcept {
    ObjectHandle first{};
    for (usize index = 0; index < subsystem.InfoCount(); ++index) {
        const TerrainInfo& info = subsystem.InfoAt(index);
        if (info.Owner().IsNull()) {
            continue;
        }

        if (first.IsNull()) {
            first = info.Owner();
        }

        const Optional<Transform> frame = subsystem.TerrainToWorld(info.TerrainGuid());
        if (!frame || info.ComponentSizeQuads() <= 0) {
            continue;
        }

        // 크기가 0인 지형은 원점 아래인지 알 수 없다.
        const auto local = frame->TryInverseTransformPoint(location);
        if (!local) {
            continue;
        }

        const IntVec2 key{PatchCell(local.Value().x, info.ComponentSizeQuads()),
                          PatchCell(local.Value().y, info.ComponentSizeQuads())};
        if (!info.FindComponent(key).IsNull()) {
            return info.Owner();
        }
    }

    return first;
}

// owner의 첫 패치 layer를 준다. 없으면 만든다.
Result<Guid> PatchLayerOf(World& world, ObjectHandle owner, const TerrainSettings& settings,
                          TerrainChangeSink& sink) noexcept {
    Guid found{};
    auto read = PatchForEachLayer(world, owner, [&](const Guid& guid, bool isPatch) noexcept {
        found = isPatch ? guid : Guid{};
        return isPatch;
    });
    if (!read) {
        return Result<Guid>::Failure(read.Error());
    }

    if (found != Guid{}) {
        return Result<Guid>::Success(found);
    }

    auto refusal =
        CanCreateTerrainEditLayer(world, owner, ObjectTypeIdOf<TerrainPatchLayer>(), settings);
    if (!refusal) {
        return Result<Guid>::Failure(refusal.Error());
    }

    if (refusal.Value() == TerrainEditLayerRefusal::MaxLayersReached) {
        return Result<Guid>::Failure(ErrorCode::CapacityExceeded);
    }

    return CreateTerrainEditLayer(world, owner, ObjectTypeIdOf<TerrainPatchLayer>(), NullOpt,
                                  settings, sink);
}

Result<void> PatchLogFailure(World& world, ObjectHandle patch, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools,
               "Terrain patch '{Patch}' of actor '{Actor}' could not be "
               "assigned to a terrain: {Error}",
               TerrainWorldObjectName(world, patch).View(),
               TerrainWorldObjectName(world, world.GetOwningActor(patch)).View(),
               ErrorCodeName(error));
    return Result<void>::Failure(error);
}

} // namespace

Result<ObjectHandle> TerrainPatchBinding::FindTerrain(World& world, ObjectHandle patch) noexcept {
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    auto facts = PatchReadFacts(world, *subsystem, patch);
    return facts ? Result<ObjectHandle>::Success(facts.Value().terrain)
                 : Result<ObjectHandle>::Failure(facts.Error());
}

Result<void> TerrainPatchBinding::ListLayers(World& world, ObjectHandle terrain,
                                             Array<TerrainPatchLayerEntry>& out) noexcept {
    return world.With<Terrain>(terrain, [&](Terrain& owner) noexcept -> Result<void> {
        for (usize index = 0; index < owner.editLayers.Size(); ++index) {
            const ObjectHandle handle = owner.editLayers[index];
            if (!world.With<TerrainPatchLayer>(handle, [](TerrainPatchLayer&) noexcept {})) {
                continue;
            }

            TerrainPatchLayerEntry entry;
            auto added =
                world.With<TerrainEditLayer>(handle, [&](TerrainEditLayer& layer) noexcept {
                    entry = {.guid = layer.guid, .name = layer.name};
                });
            if (added) {
                added = out.TryPushBack(entry);
            }

            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    });
}

Result<TerrainPatchProblem> TerrainPatchBinding::Check(World& world, ObjectHandle patch) noexcept {
    using CheckResult = Result<TerrainPatchProblem>;
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return CheckResult::Failure(ErrorCode::NotFound);
    }

    auto facts = PatchReadFacts(world, *subsystem, patch);
    if (!facts) {
        return CheckResult::Failure(facts.Error());
    }

    const PatchBindingFacts& value = facts.Value();
    if (!value.namesTerrain || value.editLayer == Guid{}) {
        return CheckResult::Success(value.isEnabled ? TerrainPatchProblem::Unbound
                                                    : TerrainPatchProblem::None);
    }

    auto place = PatchFindLayerPlace(world, *subsystem, value.editLayer, value.terrain);
    if (!place) {
        return CheckResult::Failure(place.Error());
    }

    if (place.Value().kind == PatchLayerKind::Missing) {
        return CheckResult::Success(value.terrain.IsNull() ? TerrainPatchProblem::TerrainMissing
                                                           : TerrainPatchProblem::LayerMissing);
    }

    if (place.Value().terrain != value.terrain) {
        return CheckResult::Success(TerrainPatchProblem::OtherTerrain);
    }

    if (place.Value().kind != PatchLayerKind::Patch) {
        return CheckResult::Success(TerrainPatchProblem::NotPatchLayer);
    }

    const bool isPainted = !value.isEnabled ||
                           PatchHasPaintLayers(*subsystem, value.terrain, value.paintLayers.View());
    return CheckResult::Success(isPainted ? TerrainPatchProblem::None
                                          : TerrainPatchProblem::PaintLayerMissing);
}

Result<void> TerrainPatchBinding::Bind(World& world, ObjectHandle patch,
                                       const TerrainSettings& settings,
                                       TerrainChangeSink& sink) noexcept {
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto facts = PatchReadFacts(world, *subsystem, patch);
    if (!facts) {
        return Result<void>::Failure(facts.Error());
    }

    const PatchBindingFacts& value = facts.Value();
    auto place = PatchFindLayerPlace(world, *subsystem, value.editLayer, value.terrain);
    if (!place) {
        return PatchLogFailure(world, patch, place.Error());
    }

    // GUID의 layer가 패치 layer가 아니어도 그 지형에 붙인다(UE와 같다).
    ObjectHandle terrain = place.Value().terrain;
    Guid layer = value.editLayer;
    if (place.Value().kind != PatchLayerKind::Patch) {
        if (terrain.IsNull()) {
            terrain = value.terrain.IsNull() ? PatchChooseTerrain(*subsystem, value.location)
                                             : value.terrain;
        }

        if (terrain.IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto made = PatchLayerOf(world, terrain, settings, sink);
        if (!made) {
            return made.Error() == ErrorCode::CapacityExceeded
                       ? Result<void>::Failure(made.Error())
                       : PatchLogFailure(world, patch, made.Error());
        }

        layer = made.Value();
    }

    TerrainPatchChange change;
    change.terrain = terrain;
    change.editLayer = layer;
    auto written = WriteTerrainPatch(world, patch, change);
    return written ? Result<void>::Success() : PatchLogFailure(world, patch, written.Error());
}

Result<void> TerrainPatchBinding::Rebind(World& world, ObjectHandle oldTerrain,
                                         Span<const Guid> oldLayers, ObjectHandle newTerrain,
                                         Span<const Guid> newLayers) noexcept {
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (oldLayers.Size() != newLayers.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 쓰기는 등록 목록을 바꾸지 않는다.
    for (const ObjectHandle patch : subsystem->Patches()) {
        auto facts = PatchReadFacts(world, *subsystem, patch);
        if (!facts) {
            return PatchLogFailure(world, patch, facts.Error());
        }

        TerrainPatchChange change;
        for (usize index = 0; index < oldLayers.Size(); ++index) {
            if (facts.Value().editLayer == oldLayers[index]) {
                change.editLayer = newLayers[index];
                change.terrain = newTerrain;
            }
        }

        if (facts.Value().terrain == oldTerrain) {
            change.terrain = newTerrain;
        }

        if (change.terrain.IsNull()) {
            continue;
        }

        if (auto written = WriteTerrainPatch(world, patch, change); !written) {
            return PatchLogFailure(world, patch, written.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
