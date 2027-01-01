#include <Renderer/VirtualShadowSceneState.h>

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuInstanceGroups.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/TerrainDraws.h>
#include <Task/ParallelFor.h>

#include "OutwardFloat.h"

namespace rocks::render {

namespace virtual_shadow_scene_state {

// 행 하나를 견주는 일은 가볍다. 이보다 적게 나누면 나누는 비용이 더 크다.
constexpr usize MinBatchRows = 4096;

// 값 여럿을 하나로 섞는다(FNV-1a).
constexpr uint64 HashOffset = 0xCBF2'9CE4'8422'2325ull;
constexpr uint64 HashPrime = 0x0000'0100'0000'01B3ull;

uint64 Mix(uint64 hash, uint64 value) noexcept {
    return (hash ^ value) * HashPrime;
}

// 거리로 꺼지는 WPO만으로 달라지는 물체인가다. 스킨 메시는 WPO가 꺼져도 달라진다.
bool ChangesOnlyByOffset(const RenderScene& scene, uint32 row) noexcept {
    if (!scene.WorldOffsetStopsByDistance(row) || scene.AnimatesPixelShape(row)) {
        return false;
    }

    return scene.InstanceGroup(row) != nullptr ||
           scene.Kind(row) == RenderInstanceKind::StaticMesh ||
           scene.Kind(row) == RenderInstanceKind::SplineMesh;
}

// 머티리얼의 값이 바뀐 번호다. 거리로 자리를 자르는 묶음은 셰이더가 읽는 거리(배율을 곱한 것)를
// 섞는다. 거리를 바꾸면 그리는 자리가 달라지는데 ShapeFrame은 오르지 않는다.
uint32 ValueRevision(const RenderScene& scene, uint32 row) noexcept {
    const uint32 revision = static_cast<uint32>(scene.MaterialRevision(row));
    const RenderInstanceGroup* const group = scene.InstanceGroup(row);
    if (group == nullptr || !DependsOnViewDistance(group->Values())) {
        return revision;
    }

    const shader::ShaderFloat4 distances =
        InstanceGroupDistances(group->Values(), scene.ViewDistanceScale());
    uint64 hash = Mix(HashOffset, revision);
    hash = Mix(hash, platform::BitCast<uint32>(distances.x));
    hash = Mix(hash, platform::BitCast<uint32>(distances.y));
    hash = Mix(hash, platform::BitCast<uint32>(distances.z));
    hash = Mix(hash, platform::BitCast<uint32>(distances.w));
    return static_cast<uint32>(hash ^ (hash >> 32));
}

Box<double> BoxOf(const Vec3d& center, const Vec3& extent) noexcept {
    const Vec3d half(extent);
    return Box<double>(center - half, center + half);
}

} // namespace virtual_shadow_scene_state

using namespace virtual_shadow_scene_state;

VirtualShadowSceneState::VirtualShadowSceneState(Allocator& allocator) noexcept
    : rows_(allocator), terrains_(allocator), terrainLods_(allocator), changes_(allocator),
      touched_(allocator) {
}

uint32 VirtualShadowSceneState::SlotOf(uint64 key) const noexcept {
    for (uint32 slot = 0; slot < VirtualShadowViewSlots; ++slot) {
        if ((usedSlots_ >> slot & 1u) != 0 && slotKeys_[slot] == key) {
            return slot;
        }
    }

    return NoVirtualShadowViewSlot;
}

void VirtualShadowSceneState::ReportUndrawn(uint32 row) noexcept {
    if (row < rows_.Size() && (rows_[row].flags & (RowPresent | RowDeforms)) == RowPresent) {
        rows_[row].flags = static_cast<uint16>(rows_[row].flags | RowUndrawn);
    }
}

void VirtualShadowSceneState::ReportUndrawnTerrain(uint32 row) noexcept {
    if (row < terrains_.Size() && terrains_[row].present && terrains_[row].still) {
        terrains_[row].undrawn = true;
    }
}

void VirtualShadowSceneState::ReportUndrawnBins(const PolyteRowSource& polyte,
                                                Span<const uint32> bins) noexcept {
    if (bins.IsEmpty() || !polyte.IsActive()) {
        return;
    }

    constexpr uint32 Needed = RowPresent | RowPolyte;
    for (usize index = 0; index < rows_.Size(); ++index) {
        const uint32 row = static_cast<uint32>(index);
        if ((rows_[index].flags & Needed) != Needed || !polyte.Draws(row)) {
            continue;
        }

        for (const uint32 bin : polyte.BinsOf(row)) {
            if (algo::BinarySearch(bins, bin) != algo::NotFound) {
                ReportUndrawn(row);
                break;
            }
        }
    }
}

Result<void> VirtualShadowSceneState::AssignSlots(const VirtualShadowStateInputs& inputs) noexcept {
    uint32 kept = 0;
    const auto keep = [&](uint64 key) noexcept {
        const uint32 slot = SlotOf(key);
        kept |= slot != NoVirtualShadowViewSlot ? 1u << slot : 0u;
    };
    for (const VirtualShadowStateView& view : inputs.views) {
        keep(view.key);
    }

    for (const uint64 key : inputs.idleViews) {
        keep(key);
    }

    usedSlots_ = kept;
    activeSlots_ = 0;
    freshSlots_ = 0;
    directionalSlots_ = 0;
    movedShifts_ = 0;
    for (const VirtualShadowStateView& view : inputs.views) {
        uint32 slot = SlotOf(view.key);
        for (uint32 free = 0; slot == NoVirtualShadowViewSlot && free < VirtualShadowViewSlots;
             ++free) {
            if ((usedSlots_ >> free & 1u) == 0) {
                slot = free;
                freshSlots_ |= 1u << free;
            }
        }

        if (slot == NoVirtualShadowViewSlot) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        usedSlots_ |= 1u << slot;
        activeSlots_ |= 1u << slot;
        slotKeys_[slot] = view.key;
        slotViews_[slot] = view.view;
        directionalSlots_ |=
            view.worldOffsetShift != VirtualShadowNoDirectionalShift ? 1u << slot : 0u;
        int32& shift = slotShifts_[slot];
        if ((freshSlots_ >> slot & 1u) != 0) {
            shift = view.worldOffsetShift;
        } else if (view.worldOffsetShift != VirtualShadowNoDirectionalShift &&
                   view.worldOffsetShift != shift) {
            // 방향광을 처음 읽는 화면에는 그려 둔 것이 없다.
            movedShifts_ |= shift != VirtualShadowNoDirectionalShift ? 1u << slot : 0u;
            shift = view.worldOffsetShift;
        }
    }

    return Result<void>::Success();
}

// 목록에 있는 행의 지금 값이다. lastChange와 changes, RowStill은 known의 것이다.
VirtualShadowSceneState::Row
VirtualShadowSceneState::ReadRow(const VirtualShadowStateInputs& inputs, uint32 row,
                                 const Row& known) const noexcept {
    const RenderScene& scene = *inputs.scene;
    const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
    Row now;
    SetBox(now, bounds);
    now.generation = scene.Generation(row);
    now.shapeFrame = scene.ShadowShapeFrame(row);
    now.valueRevision = ValueRevision(scene, row);
    now.lastChange = known.lastChange;
    now.changes = known.changes;
    const RenderShadowCacheBehavior behavior = scene.ShadowCacheBehavior(row);
    const bool ignoresMotion = behavior == RenderShadowCacheBehavior::Rigid ||
                               behavior == RenderShadowCacheBehavior::Static;
    const bool byDistance =
        behavior == RenderShadowCacheBehavior::Auto && ChangesOnlyByOffset(scene, row);
    // 카메라의 거리로 자리를 자르는 묶음은 여기에 들지 않는다. 경계를 지난 자리는 그 페이지를 다시
    // 그릴 때 나타나거나 사라진다(4.1절, UE와 같다).
    const bool deforms = behavior == RenderShadowCacheBehavior::Always ||
                         (!ignoresMotion && !byDistance && ShadowCasterAnimates(scene, row));
    uint32 flags = RowPresent | RowKnown | (known.flags & RowStill);
    flags |= ignoresMotion ? RowIgnoresMotion : 0u;
    flags |= behavior == RenderShadowCacheBehavior::Static ? RowAlwaysStatic : 0u;
    flags |= inputs.polyte->IsActive() && inputs.polyte->Draws(row) ? RowPolyte : 0u;
    flags |= inputs.polyte->HasAllGpuRows(row) ? RowComplete : 0u;
    flags |= scene.HasUnboundedWorldOffset(row) ? RowUnbounded : 0u;
    flags |= byDistance ? RowOffsetByDistance : 0u;
    flags |= deforms ? RowDeforms : 0u;
    const DrawDistanceRange& range = scene.DrawDistance(row);
    if (range.IsUnlimited()) {
        now.views = NumericLimits<uint32>::Max();
        flags |= RowInLocalRange;
    } else {
        // 쉬는 화면의 bit는 마지막에 본 값 그대로다. 돌아온 프레임에 그 값과 견준다.
        now.views = known.views & ~activeSlots_;
        for (uint32 left = activeSlots_; left != 0; left &= left - 1) {
            const uint32 slot = platform::PlatformMath::CountTrailingZeros32(left);
            const Span<const RenderViewResult> view(slotViews_[slot], 1);
            now.views |= ShadowCasterInDrawDistance(bounds.origin, range, view) ? 1u << slot : 0u;
        }

        flags |=
            ShadowCasterInDrawDistance(bounds.origin, range, inputs.screens) ? RowInLocalRange : 0u;
    }

    now.flags = static_cast<uint16>(flags);
    if (ignoresMotion && (known.flags & RowPresent) != 0 && known.generation == now.generation) {
        JoinBox(now, known);
    }

    return now;
}

bool VirtualShadowSceneState::NeedsUpdate(const Row& known, const Row& now) const noexcept {
    if (known.flags != now.flags || known.generation != now.generation ||
        known.shapeFrame != now.shapeFrame || known.valueRevision != now.valueRevision ||
        ((known.views ^ now.views) & usedSlots_) != 0 || !(known.center == now.center) ||
        !(known.extent == now.extent) || (now.flags & RowComplete) == 0) {
        return true;
    }

    // 정적 층으로 돌아갈 때가 된 행이다.
    return (now.flags & (RowStill | RowDeforms)) == 0 &&
           updates_ - now.lastChange >= VirtualShadowStillUpdates;
}

Result<void>
VirtualShadowSceneState::FindTouchedRows(const VirtualShadowStateInputs& inputs) noexcept {
    const usize count = math::Max(rows_.Size(), static_cast<usize>(inputs.scene->RowCount()));
    if (auto sized = rows_.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = touched_.TryResize(count); !sized) {
        return sized;
    }

    const auto visit = [this, &inputs](usize begin, usize end) noexcept {
        const Span<const uint32> casters = inputs.casterRows;
        // begin 이상인 첫 행부터 나란히 걷는다.
        usize next = algo::LowerBound(casters, static_cast<uint32>(begin));
        for (usize index = begin; index < end; ++index) {
            Row& known = rows_[index];
            const bool present = next < casters.Size() && casters[next] == index;
            next += present ? 1u : 0u;
            if (!present) {
                touched_[index] = (known.flags & RowPresent) != 0 ? 1u : 0u;
                continue;
            }

            const Row now = ReadRow(inputs, static_cast<uint32>(index), known);
            // 새 화면의 방향광은 그려 둔 것이 없으므로 견줄 것도 없다.
            known.views = (known.views & ~freshSlots_) | (now.views & freshSlots_);
            touched_[index] = NeedsUpdate(known, now) ? 1u : 0u;
        }
    };
    ParallelForOptions options;
    options.minBatchSize = MinBatchRows;
    return ParallelFor(*inputs.scheduler, rows_.GetAllocator(), count, visit, options);
}

void VirtualShadowSceneState::JoinBox(Row& now, const Row& known) noexcept {
    const Box<double> old = BoxOf(known.center, known.extent);
    const Box<double> box = BoxOf(now.center, now.extent);
    if (old.Contains(box)) {
        now.center = known.center;
        now.extent = known.extent;
        return;
    }

    const Box<double> joined = box.Union(old);
    now.center = joined.Center();
    now.extent = OutwardFloat3(joined.max - now.center, true);
}

void VirtualShadowSceneState::SetBox(Row& row, const BoxSphereBounds<double>& bounds) noexcept {
    row.center = bounds.origin;
    row.extent = OutwardFloat3(bounds.boxExtent, true);
}

Result<void> VirtualShadowSceneState::AddRowBox(const Row& row, bool touchesStatic) noexcept {
    VirtualShadowChange change;
    change.center = row.center;
    change.extent = row.extent;
    change.touchesStatic = touchesStatic;
    change.unbounded = (row.flags & RowUnbounded) != 0;
    return changes_.TryPushBack(change);
}

Result<void> VirtualShadowSceneState::AddSlotChanges(const RenderScene& scene, uint32 row,
                                                     bool readsValues, bool seesMoves,
                                                     bool touchesStatic, bool& changed) noexcept {
    const RenderInstanceGroup& group = *scene.InstanceGroup(row);
    const RenderLocalBounds& local = scene.LocalBounds(row);
    const BoxSphereBounds<double> mesh{local.center, local.extent, local.sphereRadius};
    const Vec3d pad = Vec3d::Splat(static_cast<double>(scene.WorldOffsetExtent(row)));
    const auto add = [&](const RenderInstanceMatrix& instance) noexcept {
        const BoxSphereBounds<double> bounds =
            TransformBoxSphereBounds(mesh, InstanceWorldMatrix(instance, scene.LocalToWorld(row)));
        VirtualShadowChange change;
        change.center = bounds.origin;
        change.extent = OutwardFloat3(bounds.boxExtent + pad, true);
        change.touchesStatic = touchesStatic;
        change.unbounded = scene.HasUnboundedWorldOffset(row);
        changed = true;
        return changes_.TryPushBack(change);
    };
    for (const RenderInstanceGroup::ShapeChange& slot : group.ShapeChanges(scene.LastFrame())) {
        if (!seesMoves && slot.wasOccupied && group.IsOccupied(slot.slot) && !slot.isReset) {
            continue;
        }

        if (slot.wasOccupied) {
            if (auto added = add(slot.old); !added) {
                return added;
            }
        }

        if (group.IsOccupied(slot.slot)) {
            if (auto added = add(group.Local(slot.slot)); !added) {
                return added;
            }
        }
    }

    if (readsValues) {
        for (const uint32 slot : group.ValueSlots(scene.LastFrame())) {
            if (auto added = add(group.Local(slot)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> VirtualShadowSceneState::UpdateKnownRow(const RenderScene& scene, uint32 row,
                                                     Row& now) noexcept {
    const Row& old = rows_[row];
    const RenderInstanceGroup* const group = scene.InstanceGroup(row);
    const bool wasStatic = IsStaticFlags(old.flags);
    const bool isComplete = (now.flags & RowComplete) != 0;
    // 제자리에서 늘 변하는 물체는 덮는 페이지가 언제나 낡은 것으로 표시된다(9.4절). 상자가 바뀔
    // 때만 알린다.
    const bool inPlace = (old.flags & now.flags & RowDeforms) != 0;
    const bool shape = old.shapeFrame != now.shapeFrame;
    const bool slotsOnly = group != nullptr && shape && group->RowShapeFrame() <= old.shapeFrame &&
                           scene.ApplyCount() <= seenApply_ + 1 &&
                           !group->AllChanged(scene.LastFrame());
    // 정점의 움직임을 보지 않는 물체는 상자가 넓어져도 다시 그릴 까닭이 아니다. 변환이 달라진 것은
    // shapeFrame이 알린다.
    const bool ignoresMotion = (now.flags & RowIgnoresMotion) != 0;
    const bool moved =
        !ignoresMotion && (!(old.center == now.center) || !(old.extent == now.extent));
    // 물체 스스로 바뀐 것이다. 덜 온 GPU 행이나 Polyte page가 온 것은 다시 그릴 뿐 움직임이 아니다.
    const uint32 kinds = old.flags ^ now.flags;
    const bool acted = !slotsOnly && (moved || (shape && (!inPlace || group != nullptr)));
    const bool changedKind = (kinds & (RowUnbounded | RowDeforms | RowOffsetByDistance)) != 0;
    const bool whole = acted || changedKind ||
                       (kinds & (RowPolyte | RowComplete | RowUndrawn)) != 0 || !isComplete;
    // 그려 둔 페이지에 이 물체가 빠져 있을 수 있다.
    const bool fillsHole = (old.flags & RowUndrawn) != 0 || (kinds & now.flags & RowComplete) != 0;
    const usize firstChange = changes_.Size();

    bool changedPart = false;
    if (slotsOnly && !whole) {
        const bool seesMoves = (now.flags & RowAlwaysStatic) == 0;
        if (auto added = AddSlotChanges(scene, row, !inPlace, seesMoves, wasStatic, changedPart);
            !added) {
            return added;
        }
    }

    if (!whole && !inPlace && old.valueRevision != now.valueRevision) {
        changedPart = true;
        if (auto added = AddRowBox(now, wasStatic); !added) {
            return added;
        }

        // 그려졌을 수 있는 자리를 모두 다시 그린다. 이제 지금 자리에만 있다.
        if (ignoresMotion) {
            SetBox(now, scene.WorldBounds(row));
        }
    }

    bool still = (old.flags & RowStill) != 0;
    const uint32 age = updates_ - old.lastChange;
    if (acted || changedKind) {
        still = false;
        now.lastChange = updates_;
        now.changes = 0;
    } else if (changedPart) {
        now.changes = age < VirtualShadowStillUpdates ? static_cast<uint16>(old.changes + 1) : 1u;
        now.lastChange = updates_;
        still = still && now.changes < VirtualShadowStaticChangeLimit;
        now.changes = still ? now.changes : 0u;
    } else {
        still = still || age >= VirtualShadowStillUpdates;
    }

    still = (still || (now.flags & RowAlwaysStatic) != 0) && (now.flags & RowDeforms) == 0;
    now.flags = static_cast<uint16>(still ? now.flags | RowStill : now.flags & ~RowStill);
    const bool isStatic = IsStaticFlags(now.flags);
    if (whole || isStatic != wasStatic) {
        // 상자 하나가 앞의 작은 상자를 모두 덮는다. 옛 상자는 물체가 있던 층, 새 상자는 층이
        // 바뀌었으면 두 층이다.
        if (auto trimmed = changes_.TryResize(firstChange); !trimmed) {
            return trimmed;
        }

        if (ignoresMotion) {
            SetBox(now, scene.WorldBounds(row));
        }

        const bool touchesStatic = wasStatic || isStatic || !isComplete;
        const bool sameBox = old.center == now.center && old.extent == now.extent &&
                             ((old.flags ^ now.flags) & RowUnbounded) == 0;
        if (!sameBox) {
            if (auto added = AddRowBox(old, wasStatic || (old.flags & RowComplete) == 0); !added) {
                return added;
            }
        }

        if (auto added = AddRowBox(now, touchesStatic); !added) {
            return added;
        }

        changes_.Last().fillsHole = fillsHole;
    } else {
        // 그리는 거리의 경계를 지난 화면에서만 나타나거나 사라진다.
        const uint32 crossed = (old.views ^ now.views) & usedSlots_;
        const bool crossedLocal = (kinds & RowInLocalRange) != 0;
        if (crossed != 0 || crossedLocal) {
            if (auto added = AddRowBox(now, wasStatic); !added) {
                return added;
            }

            changes_.Last().views = crossed;
            changes_.Last().localLights = crossedLocal;
        }
    }

    rows_[row] = now;
    return Result<void>::Success();
}

Result<void> VirtualShadowSceneState::UpdateRow(const RenderScene& scene, uint32 row,
                                                Row now) noexcept {
    Row& known = rows_[row];
    const bool isPresent = (now.flags & RowPresent) != 0;
    const bool isSameObject = !isPresent || known.generation == now.generation;
    if ((known.flags & RowPresent) != 0) {
        if (isPresent && isSameObject) {
            return UpdateKnownRow(scene, row, now);
        }

        const bool touchesStatic = IsStaticFlags(known.flags) || (known.flags & RowComplete) == 0;
        if (auto added = AddRowBox(known, touchesStatic); !added) {
            return added;
        }

        // 숨긴 것도 바뀐 것이다. 곧 다시 나타나면 동적 층에서 시작한다.
        known.flags = static_cast<uint16>(known.flags & ~RowPresent);
        known.lastChange = updates_;
    }

    if (!isPresent) {
        return Result<void>::Success();
    }

    const bool wasRecent = isSameObject && (known.flags & RowKnown) != 0 &&
                           updates_ - known.lastChange < VirtualShadowStillUpdates;
    const bool rests = !wasRecent && (scene.Flags(row) & RenderInstanceMovable) == 0;
    const bool still =
        (now.flags & RowDeforms) == 0 && (rests || (now.flags & RowAlwaysStatic) != 0);
    now.flags = static_cast<uint16>(still ? now.flags | RowStill : now.flags & ~RowStill);
    now.lastChange = updates_;
    now.changes = 0;
    known = now;
    return AddRowBox(now, IsStaticFlags(now.flags) || (now.flags & RowComplete) == 0);
}

Result<void> VirtualShadowSceneState::AddMovedShifts() noexcept {
    constexpr uint32 Needed = RowPresent | RowOffsetByDistance;
    for (usize index = 0; movedShifts_ != 0 && index < rows_.Size(); ++index) {
        const Row& row = rows_[index];
        if ((row.flags & Needed) != Needed) {
            continue;
        }

        if (auto added = AddRowBox(row, IsStaticFlags(row.flags)); !added) {
            return added;
        }

        changes_.Last().views = movedShifts_;
        changes_.Last().localLights = false;
    }

    return Result<void>::Success();
}

VirtualShadowSceneState::TerrainRow
VirtualShadowSceneState::ReadTerrain(const VirtualShadowStateInputs& inputs,
                                     uint32 row) const noexcept {
    TerrainRow now;
    const RenderTerrainTable& table = inputs.scene->Terrains();
    if (row >= table.RowCount() || !inputs.terrain ||
        !TerrainRowCastsShadow(table, row, inputs.terrainPolyte)) {
        return now;
    }

    const TerrainRenderDesc& desc = table.Desc(row);
    now.present = true;
    now.center = desc.bounds.origin;
    now.extent = OutwardFloat3(desc.bounds.boxExtent +
                                   Vec3d::Splat(static_cast<double>(table.WorldOffsetExtent(row))),
                               true);
    now.revision = table.Revision(row);
    now.heightmapRevision = desc.heightmapRevision;
    now.unbounded = table.HasUnboundedWorldOffset(row);
    now.still = !table.ShapeChanges(row);
    // LOD마다 머티리얼이 다를 수 있다. 어느 LOD를 그렸는지는 페이지마다 다르므로 모두 본다.
    now.materials = HashOffset;
    for (int32 lod = 0; lod <= desc.lastLodIndex; ++lod) {
        TerrainDrawItem item;
        uint64 revision = 0;
        const bool draws = ChooseTerrainShadowItem(table, *inputs.materials, row,
                                                   static_cast<float>(lod), item, &revision);
        // 모양이 그대로라고 정한 지형은 값이 바뀌어도 페이지를 남긴다(메시와 같다 —
        // Renderer 58.6절).
        if (draws && desc.shadowCacheBehavior == RenderShadowCacheBehavior::Auto) {
            revision = TerrainShadowMaterialRevision(table, item, revision);
        }

        now.materials = Mix(now.materials, draws ? revision + 1 : 0u);
    }

    return now;
}

Result<void> VirtualShadowSceneState::AddTerrainBox(const TerrainRow& row) noexcept {
    VirtualShadowChange change;
    change.center = row.center;
    change.extent = row.extent;
    change.touchesStatic = row.still;
    change.unbounded = row.unbounded;
    return changes_.TryPushBack(change);
}

Result<void> VirtualShadowSceneState::UpdateTerrainLods(const VirtualShadowStateInputs& inputs,
                                                        uint32 row, const TerrainRow& now,
                                                        bool redrawn) noexcept {
    const bool still = now.present && now.still;
    const Span<VirtualShadowTerrainLods> drawn(&terrainLods_[usize{row} * TerrainLodSlots],
                                               TerrainLodSlots);
    for (usize slot = 0; slot < TerrainLodSlots; ++slot) {
        const bool fresh = slot < VirtualShadowViewSlots && (freshSlots_ >> slot & 1u) != 0;
        if (redrawn || !still || fresh) {
            drawn[slot] = VirtualShadowTerrainLods{};
        }
    }

    const RenderTerrainTable& table = inputs.scene->Terrains();
    const uint32 cell = still ? table.LodCell(row) : NoTerrainLodCell;
    if (cell == NoTerrainLodCell) {
        return Result<void>::Success();
    }

    uint32 views = 0;
    for (uint32 left = directionalSlots_; left != 0; left &= left - 1) {
        const uint32 slot = platform::PlatformMath::CountTrailingZeros32(left);
        const Span<const float> lods = slotViews_[slot]->terrainLods.View();
        if (cell < lods.Size() &&
            AddVirtualShadowTerrainLod(table.Desc(row), lods[cell], drawn[slot])) {
            views |= 1u << slot;
        }
    }

    const bool local = cell < inputs.localTerrainLods.Size() &&
                       AddVirtualShadowTerrainLod(table.Desc(row), inputs.localTerrainLods[cell],
                                                  drawn[VirtualShadowViewSlots]);
    if (views == 0 && !local) {
        return Result<void>::Success();
    }

    if (auto added = AddTerrainBox(now); !added) {
        return added;
    }

    changes_.Last().views = views;
    changes_.Last().localLights = local;
    return Result<void>::Success();
}

Result<void>
VirtualShadowSceneState::UpdateTerrains(const VirtualShadowStateInputs& inputs) noexcept {
    const usize count = inputs.scene->Terrains().RowCount();
    if (auto sized = terrains_.TryResize(math::Max(terrains_.Size(), count)); !sized) {
        return sized;
    }

    if (auto sized = terrainLods_.TryResize(terrains_.Size() * TerrainLodSlots); !sized) {
        return sized;
    }

    for (usize index = 0; index < terrains_.Size(); ++index) {
        TerrainRow& known = terrains_[index];
        const TerrainRow now = ReadTerrain(inputs, static_cast<uint32>(index));
        const bool sameBox = known.center == now.center && known.extent == now.extent &&
                             known.unbounded == now.unbounded && known.still == now.still;
        // 늘 흔들리는 지형은 상자가 같으면 알릴 것이 없다(제자리에서 변하는 물체와 같다).
        const bool sameShape = !now.still || (!known.undrawn && known.revision == now.revision &&
                                              known.heightmapRevision == now.heightmapRevision &&
                                              known.materials == now.materials);
        const bool same = known.present == now.present && (!now.present || (sameBox && sameShape));
        const bool fillsHole = known.present && known.undrawn;
        if (same) {
            known = now;
            if (auto updated = UpdateTerrainLods(inputs, static_cast<uint32>(index), now, false);
                !updated) {
                return updated;
            }

            continue;
        }

        if (known.present && !(now.present && sameBox)) {
            if (auto added = AddTerrainBox(known); !added) {
                return added;
            }
        }

        if (now.present) {
            if (auto added = AddTerrainBox(now); !added) {
                return added;
            }

            changes_.Last().fillsHole = fillsHole;
        }

        known = now;
        if (auto updated = UpdateTerrainLods(inputs, static_cast<uint32>(index), now, true);
            !updated) {
            return updated;
        }
    }

    return Result<void>::Success();
}

Result<void> VirtualShadowSceneState::Update(const VirtualShadowStateInputs& inputs) noexcept {
    ++updates_;
    changes_.Clear();
    if (auto assigned = AssignSlots(inputs); !assigned) {
        return assigned;
    }

    if (auto found = FindTouchedRows(inputs); !found) {
        return found;
    }

    for (usize index = 0; index < rows_.Size(); ++index) {
        if (touched_[index] == 0) {
            continue;
        }

        const uint32 row = static_cast<uint32>(index);
        const bool present = algo::BinarySearch(inputs.casterRows, row) != algo::NotFound;
        const Row now = present ? ReadRow(inputs, row, rows_[index]) : Row{};
        if (auto updated = UpdateRow(*inputs.scene, row, now); !updated) {
            return updated;
        }
    }

    if (auto added = AddMovedShifts(); !added) {
        return added;
    }

    if (auto updated = UpdateTerrains(inputs); !updated) {
        return updated;
    }

    seenApply_ = inputs.scene->ApplyCount();
    return Result<void>::Success();
}

} // namespace rocks::render
