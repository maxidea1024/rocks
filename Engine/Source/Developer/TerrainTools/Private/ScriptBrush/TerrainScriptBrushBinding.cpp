// 스크립트 brush를 지형에 붙이기와 검사(Docs/Design/Terrain 18.9절 — UE
// ALandscape::AddBrushToLayer, RemoveBrush).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "../World/TerrainEditLayerOpsShared.h"
#include "../World/TerrainOwnerUnder.h"
#include "../World/TerrainWorldNames.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushChange.h>
#include <World/EntityRef.h>
#include <World/World.h>

namespace rocks {

StringView TerrainScriptBrushProblemReason(TerrainScriptBrushProblem problem) noexcept {
    switch (problem) {
    case TerrainScriptBrushProblem::Unbound:
        return "it is not assigned to a terrain edit layer";
    case TerrainScriptBrushProblem::TerrainMissing:
        return "its terrain is not loaded or was deleted";
    case TerrainScriptBrushProblem::OtherLevel:
        return "it is not in the level of its terrain; move it to that level";
    case TerrainScriptBrushProblem::LayerMissing:
        return "its terrain does not have its edit layer";
    case TerrainScriptBrushProblem::LayerRefusesBrushes:
        return "its edit layer does not accept script brushes";
    case TerrainScriptBrushProblem::PaintLayerMissing:
        return "it changes a paint layer that its terrain does not have";
    case TerrainScriptBrushProblem::None:
        break;
    }

    return {};
}

namespace {

using ProblemResult = Result<TerrainScriptBrushProblem>;

// brush 하나에서 붙이기에 쓰는 값이다.
struct ScriptBrushFacts {
    ObjectHandle level{};
    // 가리키는 지형의 주인이다. World에 등록된 지형이 아니면 null이다.
    ObjectHandle terrain{};
    bool namesTerrain = false;
    bool isVisible = false;
    Guid editLayer{};
    int32 order = 0;
    Vec3d location{};
    // 바꾸는 칠 layer의 이름이다.
    Array<String> paintLayers{TerrainAllocator()};
};

// 주인이 owner인 지형의 색인이다. 없으면 null이다.
const TerrainInfo* ScriptBrushInfoOf(const TerrainWorldSubsystem& subsystem,
                                     ObjectHandle owner) noexcept {
    for (usize index = 0; !owner.IsNull() && index < subsystem.InfoCount(); ++index) {
        if (subsystem.InfoAt(index).Owner() == owner) {
            return &subsystem.InfoAt(index);
        }
    }

    return nullptr;
}

Result<void> ScriptBrushCopyLayers(const TerrainBrush& brush, Array<String>& out) noexcept {
    if (!brush.AffectsWeights()) {
        return Result<void>::Success();
    }

    for (const String& layer : brush.AffectedLayers()) {
        String name(TerrainAllocator());
        if (auto copied = name.TryAssign(layer.View()); !copied) {
            return copied;
        }

        if (auto added = out.TryPushBack(Move(name)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<ScriptBrushFacts> ScriptBrushReadFacts(World& world, const TerrainWorldSubsystem& subsystem,
                                              ObjectHandle brush) noexcept {
    using FactsResult = Result<ScriptBrushFacts>;
    ScriptBrushFacts facts;
    EntityRef terrain(TerrainAllocator());
    auto read = world.With<TerrainBrush>(brush, [&](TerrainBrush& value) noexcept -> Result<void> {
        facts.namesTerrain = !value.TerrainRef().IsNull();
        facts.isVisible = value.IsBrushVisible();
        facts.editLayer = value.EditLayer();
        facts.order = value.Order();
        facts.location = value.ActorLocation();
        auto ref = value.TerrainRef().ToRef(TerrainAllocator());
        if (!ref) {
            return Result<void>::Failure(ref.Error());
        }

        terrain = Move(ref.Value());
        return ScriptBrushCopyLayers(value, facts.paintLayers);
    });
    if (!read) {
        return FactsResult::Failure(read.Error());
    }

    auto level = world.GetActorLevel(brush);
    if (!level) {
        return FactsResult::Failure(level.Error());
    }

    facts.level = level.Value();
    if (facts.namesTerrain) {
        const ObjectHandle resolved = world.Resolve(terrain, facts.level);
        facts.terrain =
            ScriptBrushInfoOf(subsystem, resolved) != nullptr ? resolved : ObjectHandle{};
    }

    return FactsResult::Success(Move(facts));
}

// 정의 에셋이 있는 칠 layer가 names 모두에 있는지다.
bool ScriptBrushHasPaintLayers(World& world, const TerrainInfo& info,
                               const Array<String>& names) noexcept {
    const NamePool* const pool = world.Objects().Names();
    for (const String& text : names) {
        auto name = pool != nullptr ? pool->TryFind(text.View())
                                    : Result<Name>::Failure(ErrorCode::NotFound);
        const TerrainInfoLayer* const found =
            name && !name.Value().IsNone() ? info.FindLayer(name.Value()) : nullptr;
        if (found == nullptr || found->layerInfo.IsNull()) {
            return false;
        }
    }

    return true;
}

// 레벨 level의 brush가 지형 terrain의 edit layer에 붙을 수 있는지 본다. layer가 0이면 brush를 받는
// 첫 layer의 GUID를 넣는다.
ProblemResult ScriptBrushCheckLayer(World& world, ObjectHandle level, ObjectHandle terrain,
                                    Guid& layer) noexcept {
    auto own = world.GetActorLevel(terrain);
    if (!own) {
        return ProblemResult::Failure(own.Error());
    }

    if (own.Value() != level) {
        return ProblemResult::Success(TerrainScriptBrushProblem::OtherLevel);
    }

    TerrainLayerOpsStack stack;
    if (auto read = TerrainLayerOpsRead(world, terrain, stack); !read) {
        return ProblemResult::Failure(read.Error());
    }

    const bool picksFirst = layer == Guid{};
    bool isFound = false;
    for (usize index = 0; index < stack.layers.Size(); ++index) {
        if (!picksFirst && stack.guids[index] != layer) {
            continue;
        }

        isFound = true;
        auto accepts =
            world.With<TerrainEditLayer>(stack.layers[index], [](TerrainEditLayer& value) noexcept {
                return value.SupportsScriptBrushes();
            });
        if (!accepts) {
            return ProblemResult::Failure(accepts.Error());
        }

        if (accepts.Value()) {
            layer = stack.guids[index];
            return ProblemResult::Success(TerrainScriptBrushProblem::None);
        }
    }

    return ProblemResult::Success(isFound || picksFirst
                                      ? TerrainScriptBrushProblem::LayerRefusesBrushes
                                      : TerrainScriptBrushProblem::LayerMissing);
}

// layer의 맨 뒤에 brush를 두는 순서다. 이미 맨 뒤면 지금 값이다.
Result<int32> ScriptBrushLastOrder(World& world, const TerrainWorldSubsystem& subsystem,
                                   ObjectHandle brush, const ScriptBrushFacts& facts,
                                   ObjectHandle terrain, const Guid& layer) noexcept {
    bool hasOther = false;
    int32 last = 0;
    for (const ObjectHandle other : subsystem.Brushes()) {
        if (other == brush) {
            continue;
        }

        auto read = ScriptBrushReadFacts(world, subsystem, other);
        if (!read) {
            return Result<int32>::Failure(read.Error());
        }

        const ScriptBrushFacts& value = read.Value();
        if (value.terrain == terrain && value.editLayer == layer) {
            last = !hasOther || value.order > last ? value.order : last;
            hasOther = true;
        }
    }

    const bool isThere = facts.terrain == terrain && facts.editLayer == layer;
    if (isThere && (!hasOther || facts.order > last)) {
        return Result<int32>::Success(facts.order);
    }

    if (!hasOther) {
        return Result<int32>::Success(0);
    }

    // 순서를 다시 매기는 조작(TerrainScriptBrushOrder::Move)이 0부터 시작하므로 여기까지 오지
    // 않는다.
    return last == NumericLimits<int32>::Max() ? Result<int32>::Failure(ErrorCode::Overflow)
                                               : Result<int32>::Success(last + 1);
}

} // namespace

ProblemResult TerrainScriptBrushBinding::Check(World& world, ObjectHandle brush) noexcept {
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return ProblemResult::Failure(ErrorCode::NotFound);
    }

    auto facts = ScriptBrushReadFacts(world, *subsystem, brush);
    if (!facts) {
        return ProblemResult::Failure(facts.Error());
    }

    const ScriptBrushFacts& value = facts.Value();
    if (!value.namesTerrain || value.editLayer == Guid{}) {
        return ProblemResult::Success(value.isVisible ? TerrainScriptBrushProblem::Unbound
                                                      : TerrainScriptBrushProblem::None);
    }

    const TerrainInfo* const info = ScriptBrushInfoOf(*subsystem, value.terrain);
    if (info == nullptr) {
        return ProblemResult::Success(TerrainScriptBrushProblem::TerrainMissing);
    }

    Guid layer = value.editLayer;
    auto checked = ScriptBrushCheckLayer(world, value.level, value.terrain, layer);
    if (!checked || checked.Value() != TerrainScriptBrushProblem::None) {
        return checked;
    }

    return ProblemResult::Success(ScriptBrushHasPaintLayers(world, *info, value.paintLayers)
                                      ? TerrainScriptBrushProblem::None
                                      : TerrainScriptBrushProblem::PaintLayerMissing);
}

Result<ObjectHandle> TerrainScriptBrushBinding::FindTerrain(World& world,
                                                            ObjectHandle brush) noexcept {
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    auto facts = ScriptBrushReadFacts(world, *subsystem, brush);
    return facts ? Result<ObjectHandle>::Success(facts.Value().terrain)
                 : Result<ObjectHandle>::Failure(facts.Error());
}

ProblemResult TerrainScriptBrushBinding::Bind(World& world, ObjectHandle brush,
                                              const TerrainScriptBrushPlace& place) noexcept {
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return ProblemResult::Failure(ErrorCode::NotFound);
    }

    auto facts = ScriptBrushReadFacts(world, *subsystem, brush);
    if (!facts) {
        return ProblemResult::Failure(facts.Error());
    }

    const ScriptBrushFacts& value = facts.Value();
    const bool isGiven = !place.terrain.IsNull();
    const ObjectHandle terrain =
        isGiven ? place.terrain : TerrainOwnerUnder(world, *subsystem, value.location, value.level);
    if (ScriptBrushInfoOf(*subsystem, terrain) == nullptr) {
        return ProblemResult::Success(TerrainScriptBrushProblem::TerrainMissing);
    }

    Guid layer = isGiven ? place.layer : Guid{};
    auto checked = ScriptBrushCheckLayer(world, value.level, terrain, layer);
    if (!checked || checked.Value() != TerrainScriptBrushProblem::None) {
        return checked;
    }

    auto order = ScriptBrushLastOrder(world, *subsystem, brush, value, terrain, layer);
    if (!order) {
        return ProblemResult::Failure(order.Error());
    }

    TerrainScriptBrushChange change;
    change.terrain = terrain;
    change.editLayer = layer;
    change.order = order.Value();
    auto written = WriteTerrainScriptBrush(world, brush, change);
    return written ? ProblemResult::Success(TerrainScriptBrushProblem::None)
                   : ProblemResult::Failure(written.Error());
}

Result<void> TerrainScriptBrushBinding::Detach(World& world, ObjectHandle brush) noexcept {
    TerrainScriptBrushChange change;
    change.terrain = ObjectHandle{};
    change.editLayer = Guid{};
    change.order = 0;
    return WriteTerrainScriptBrush(world, brush, change);
}

Result<void> TerrainScriptBrushBinding::Rebind(World& world, ObjectHandle oldTerrain,
                                               Span<const Guid> oldLayers, ObjectHandle newTerrain,
                                               Span<const Guid> newLayers) noexcept {
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (oldLayers.Size() != newLayers.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto fail = [&](ObjectHandle brush, ErrorCode error) noexcept {
        Log::Error(LogTerrainTools,
                   "The terrain brush '{Brush}' could not be moved to the new terrain: {Error}",
                   TerrainWorldObjectName(world, brush).View(), ErrorCodeName(error));
        return Result<void>::Failure(error);
    };

    // 쓰기는 등록 목록을 바꾸지 않는다.
    for (const ObjectHandle brush : subsystem->Brushes()) {
        auto facts = ScriptBrushReadFacts(world, *subsystem, brush);
        if (!facts) {
            return fail(brush, facts.Error());
        }

        if (oldTerrain.IsNull() || facts.Value().terrain != oldTerrain) {
            continue;
        }

        TerrainScriptBrushChange change;
        change.terrain = newTerrain;
        for (usize index = 0; index < oldLayers.Size(); ++index) {
            if (facts.Value().editLayer == oldLayers[index]) {
                change.editLayer = newLayers[index];
            }
        }

        if (auto written = WriteTerrainScriptBrush(world, brush, change); !written) {
            return fail(brush, written.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
