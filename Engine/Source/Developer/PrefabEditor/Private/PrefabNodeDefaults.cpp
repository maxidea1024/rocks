#include <PrefabEditor/PrefabNodeDefaults.h>

#include "PrefabRevertPlanner.h"

#include <Base/NumericLimits.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/OverrideSet.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <World/World.h>

// 놓은 인스턴스 노드의 기본값 비교와 되돌리기다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절).
// 값을 고르고 쓰는 일은 되돌리기 계획 부품(PrefabRevertPlanner)이 한다.
namespace rocks {

namespace {

// 인스턴스 밖의 객체를 가리키는 참조의 번호다. 원형 값에는 없는 번호라 늘 다르다.
constexpr uint32 OutsideNodeNumber = NumericLimits<uint32>::Max();

const FieldSchema* FindDefaultsField(const TypeSchema& schema, const Guid& id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

// 참조 대상을 원형 노드 번호(1부터)로 바꾼다.
Result<uint32> NumberInstanceNode(ObjectHandle target, bool weak, void* user) noexcept {
    (void)weak;
    const Span<const ObjectHandle> nodes = *static_cast<const Span<const ObjectHandle>*>(user);
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (nodes[index] == target) {
            return Result<uint32>::Success(static_cast<uint32>(index) + 1);
        }
    }

    return Result<uint32>::Success(OutsideNodeNumber);
}

Result<void> CheckFieldSteps(PropertyPath path) noexcept {
    if (path.steps.IsEmpty() || path.steps.Size() > MaxPropertyPathSteps || !path.keys.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PathStep& step : path.steps) {
        if (step.selector != PathSelector::None) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

} // namespace

struct PrefabNodeDefaults::State {
    State(Allocator& allocator, World& world, const PrefabInstanceRecord& record) noexcept
        : nodes(record.nodes.View()),
          planner(allocator, world, *record.archetype, record.instanceGuid,
                  record.entityFrame.View(), nodes),
          live(allocator), liveUnits(allocator) {
    }

    Span<const ObjectHandle> nodes;
    prefab_editor_detail::PrefabRevertPlanner planner;
    // 객체의 지금 값이다. 저장 형식으로 견줄 단위를 처음 만나면 뜬다.
    Array<uint8> live;
    RecordUnitIndex liveUnits;
    bool hasLive = false;
};

PrefabNodeDefaults::PrefabNodeDefaults(Allocator& allocator, PrefabWorld& prefabs,
                                       const PrefabInstanceRecord& record, uint32 index) noexcept
    : allocator_(allocator), prefabs_(prefabs), record_(record), index_(index) {
}

PrefabNodeDefaults::~PrefabNodeDefaults() = default;

Result<UniquePtr<PrefabNodeDefaults>> PrefabNodeDefaults::Create(Allocator& allocator,
                                                                 PrefabWorld& prefabs,
                                                                 const PrefabInstanceRecord& record,
                                                                 ObjectHandle node) noexcept {
    using Out = UniquePtr<PrefabNodeDefaults>;
    if (record.archetype == nullptr || node.IsNull() ||
        record.nodes.Size() != record.archetype->NodeInfo().Size() ||
        record.archetype->Configuration() != ClassDefaultsConfiguration::Editor) {
        return Result<Out>::Failure(ErrorCode::NotFound);
    }

    for (usize index = 0; index < record.nodes.Size(); ++index) {
        if (record.nodes[index] != node) {
            continue;
        }

        auto made = Out::TryMake(allocator, allocator, prefabs, record, static_cast<uint32>(index));
        if (!made) {
            return Result<Out>::Failure(made.Error());
        }

        if (auto begun = made.Value()->Begin(); !begun) {
            return Result<Out>::Failure(begun.Error());
        }

        return made;
    }

    return Result<Out>::Failure(ErrorCode::NotFound);
}

Result<void> PrefabNodeDefaults::Begin() noexcept {
    World& world = prefabs_.GetWorld();
    auto state = UniquePtr<State>::TryMake(allocator_, allocator_, world, record_);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    state_ = Move(state.Value());
    ObjectAccessScope scope(world.Access());
    if (auto begun = state_->planner.Begin(); !begun) {
        return begun;
    }

    return state_->planner.Alive(index_) ? Result<void>::Success()
                                         : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<bool> PrefabNodeDefaults::Differs(PropertyPath path,
                                         const PrefabExplicitOverrides* marks) noexcept {
    using prefab_editor_detail::PrefabRevertRejection;
    if (!CheckFieldSteps(path)) {
        return Result<bool>::Success(false);
    }

    World& world = prefabs_.GetWorld();
    ObjectAccessScope scope(world.Access());
    const TypeLease& lease = state_->planner.NodeType(index_);
    OverrideSet units(allocator_);
    if (auto added = AddOverrideUnits(lease, path.steps, units); !added) {
        return added.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(added.Error())
                                                       : Result<bool>::Success(false);
    }

    bool differs = false;
    for (usize index = 0; index < units.Count(); ++index) {
        const Span<const Guid> unit = units.At(index);
        const FieldSchema* field = FindDefaultsField(lease.Schema(), unit[0]);
        if (field == nullptr) {
            return Result<bool>::Success(false);
        }

        // 하나라도 되돌릴 수 없으면 되돌리기가 통째로 실패하므로 화살표도 없다.
        PrefabRevertRejection rejection = PrefabRevertRejection::None;
        if (auto checked = state_->planner.CheckUnit(index_, *field, rejection); !checked) {
            return rejection != PrefabRevertRejection::None
                       ? Result<bool>::Success(false)
                       : Result<bool>::Failure(checked.Error());
        }

        state_->planner.ClearPlans();
        if (auto planned = state_->planner.PlanUnit(index_, unit, Span<const PathKey>(), rejection);
            !planned) {
            return rejection != PrefabRevertRejection::None
                       ? Result<bool>::Success(false)
                       : Result<bool>::Failure(planned.Error());
        }

        if (!differs) {
            auto unitDiffers = UnitDiffers(unit);
            if (!unitDiffers) {
                return unitDiffers;
            }

            differs = unitDiffers.Value();
        }
    }

    state_->planner.ClearPlans();
    if (differs || marks == nullptr) {
        return Result<bool>::Success(differs);
    }

    const PrefabArchetype& archetype = *record_.archetype;
    return marks->IsMarked(
        PrefabNodeRef(archetype.Paths()[archetype.NodePaths()[index_]].path.View(),
                      archetype.NodeInfo()[index_].node),
        lease, path.steps);
}

Result<bool> PrefabNodeDefaults::UnitDiffers(Span<const Guid> unit) noexcept {
    // 단일 값은 계획이 쓸 값과 견준다. 지운 노드를 가리키는 참조(null이 된다)까지 맞다.
    bool comparable = true;
    const bool wouldChange = state_->planner.WouldChange(comparable);
    if (comparable) {
        return Result<bool>::Success(wouldChange);
    }

    if (!state_->hasLive) {
        World& world = prefabs_.GetWorld();
        ObjectRecordReferences references;
        references.number = &NumberInstanceNode;
        references.user = &state_->nodes;
        ObjectRecordOptions options;
        options.limits = MakePrefabGraphLimits();
        options.policy.excludedFlags = PrefabSpawnSkippedFlags;
        auto record = EncodeObjectRecord(allocator_, world.Objects(), world.Access(),
                                         state_->nodes[index_], references, options);
        if (!record) {
            return Result<bool>::Failure(record.Error());
        }

        state_->live = Move(record.Value());
        if (auto opened = state_->liveUnits.Open(state_->live.View()); !opened) {
            return Result<bool>::Failure(opened.Error());
        }

        state_->hasLive = true;
    }

    RecordUnit live;
    bool hasLive = false;
    if (auto read = state_->liveUnits.Find(unit, live, hasLive); !read) {
        return Result<bool>::Failure(read.Error());
    }

    Array<uint8> payload(allocator_);
    uint32 wire = 0;
    bool hasDefault = false;
    if (auto read = state_->planner.InstanceUnit(index_, unit, wire, payload, hasDefault); !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (!hasLive || !hasDefault) {
        return Result<bool>::Success(hasLive != hasDefault);
    }

    auto same = SameWireValue(allocator_, wire, payload.View(), live.wireType, live.payload);
    return same ? Result<bool>::Success(!same.Value()) : Result<bool>::Failure(same.Error());
}

Result<void> PrefabNodeDefaults::Plan(PropertyPath path) noexcept {
    using prefab_editor_detail::PrefabRevertRejection;
    state_->planner.ClearPlans();
    if (auto checked = CheckFieldSteps(path); !checked) {
        return checked;
    }

    ObjectAccessScope scope(prefabs_.GetWorld().Access());
    const TypeLease& lease = state_->planner.NodeType(index_);
    OverrideSet units(allocator_);
    Result<void> planned = AddOverrideUnits(lease, path.steps, units);
    PrefabRevertRejection rejection = PrefabRevertRejection::None;
    for (usize index = 0; planned && index < units.Count(); ++index) {
        const FieldSchema* field = FindDefaultsField(lease.Schema(), units.At(index)[0]);
        planned = field != nullptr ? state_->planner.CheckUnit(index_, *field, rejection)
                                   : Result<void>::Failure(ErrorCode::NotFound);
    }

    for (usize index = 0; planned && index < units.Count(); ++index) {
        planned =
            state_->planner.PlanUnit(index_, units.At(index), Span<const PathKey>(), rejection);
    }

    if (!planned) {
        state_->planner.ClearPlans();
    }

    return planned;
}

Result<void> PrefabNodeDefaults::Write(usize& applied) noexcept {
    ObjectAccessScope scope(prefabs_.GetWorld().Access());
    state_->hasLive = false;
    return state_->planner.Apply(applied);
}

} // namespace rocks
