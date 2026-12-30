#include "AnimationCallMatch.h"
#include "AnimationGraphUnit.h"
#include "AnimationPath.h"
#include "AnimationSyncGroups.h"

#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <Core/Assert.h>
#include <Core/Move.h>

// 레이어를 바꾸고, 바꾼 것을 다음 갱신에 끼우는 부분이다(Docs/Design/AnimationGraph 19.8절).
namespace rocks {

namespace animation_graph_layers {

using LayerResult = Result<AnimationLayerResult>;

LayerResult Reject(AnimationLayerStatus status, Name name = Name()) noexcept {
    return LayerResult::Success(AnimationLayerResult{status, name});
}

// 새 판을 로드한 그래프도 같은 그래프다. 에셋이 없는 자료는 주소로 본다.
bool IsSameGraph(const AnimationGraphData& a, const AnimationGraphData& b) noexcept {
    return &a == &b || (!a.asset.IsNull() && a.asset == b.asset);
}

} // namespace animation_graph_layers

const char* AnimationLayerStatusName(AnimationLayerStatus status) noexcept {
    switch (status) {
    case AnimationLayerStatus::Accepted:
        return "accepted";
    case AnimationLayerStatus::NotFound:
        return "there is no such layer node";
    case AnimationLayerStatus::ExtraInput:
        return "it takes an input pose the layer node does not give";
    case AnimationLayerStatus::MissingParameter:
        return "it does not declare a parameter the layer node gives";
    case AnimationLayerStatus::ParameterType:
        return "it declares a parameter of the layer node with another type";
    case AnimationLayerStatus::Skeleton:
        return "it is made for another skeleton";
    case AnimationLayerStatus::Recursive:
        return "it calls itself";
    case AnimationLayerStatus::TooDeep:
        return "graphs would call each other too deeply";
    case AnimationLayerStatus::TooMany:
        return "one character would run too many graphs";
    }

    return "";
}

// --- 실행 단위 ---

bool AnimationGraphUnit::IsFirstUpdate() const noexcept {
    return !instance_.hasSucceeded_ || firstUpdate_ > instance_.succeeded_;
}

Optional<uint32> AnimationGraphUnit::FindLayer(Name name) const noexcept {
    const Span<const AnimationCallNode> calls = Program().Calls();
    for (uint32 index = 0; index < calls.Size(); ++index) {
        if (calls[index].settings->isLayer && calls[index].settings->name == name) {
            return Optional<uint32>(index);
        }
    }

    return Optional<uint32>();
}

bool AnimationGraphUnit::IsWaiting() const noexcept {
    for (const AnimationGraphUnit* unit = this; unit->outer_ != nullptr; unit = unit->outer_) {
        if (unit->outer_->CallOf(unit->outerNode_).next.Get() == unit) {
            return true;
        }
    }

    return false;
}

Result<AnimationLayerResult>
AnimationGraphUnit::CheckLayer(uint32 index, const AnimationGraphBinding& layer) const noexcept {
    using namespace animation_graph_layers;
    const AnimationLayerResult match =
        MatchAnimationCall(*layer.Data().program, *Program().Calls()[index].settings);
    if (!match.IsAccepted()) {
        return LayerResult::Success(match);
    }

    if (!(layer.Data().skeleton == binding_->Data().skeleton)) {
        return Reject(AnimationLayerStatus::Skeleton);
    }

    ROCKS_ASSERT(&layer.Bones() == &binding_->Bones());
    Array<const AnimationGraphBinding*> graphs(allocator_);
    if (auto collected = layer.CollectGraphs(graphs); !collected) {
        return LayerResult::Failure(collected.Error());
    }

    // 새 그래프는 이 단위보다 하나 깊다.
    uint32 depth = 0;
    for (const AnimationGraphUnit* unit = this; unit != nullptr; unit = unit->outer_) {
        ++depth;
        for (const AnimationGraphBinding* const graph : graphs) {
            if (IsSameGraph(graph->Data(), unit->binding_->Data())) {
                return Reject(AnimationLayerStatus::Recursive);
            }
        }
    }

    return Reject(depth + layer.CallDepth() > AnimationMaxCallDepth
                      ? AnimationLayerStatus::TooDeep
                      : AnimationLayerStatus::Accepted);
}

Result<AnimationLayerResult>
AnimationGraphUnit::SetLayer(uint32 index, SharedPtr<const AnimationGraphBinding> layer) noexcept {
    using namespace animation_graph_layers;
    const AnimationCallNode& node = Program().Calls()[index];
    Call& call = calls_[index];
    if (!layer) {
        layer = binding_->Graphs()[node.settings->graph];
    }

    if (call.unit->binding_->SharedData() == layer->SharedData()) {
        return call.next ? CancelLayer(call) : Reject(AnimationLayerStatus::Accepted);
    }

    if (call.next && call.next->binding_->SharedData() == layer->SharedData()) {
        return Reject(AnimationLayerStatus::Accepted);
    }

    auto checked = CheckLayer(index, *layer);
    if (!checked || !checked.Value().IsAccepted()) {
        return checked;
    }

    // 다 끼운 뒤의 모습으로 센다.
    const AnimationGraphUnit& replaced = call.next ? *call.next : *call.unit;
    AnimationUnitTotals totals = instance_.unit_->PlannedTotals();
    totals.Remove(replaced.PlannedTotals());
    if (totals.units + layer->UnitCount() > AnimationMaxGraphUnits) {
        return Reject(AnimationLayerStatus::TooMany);
    }

    auto made = MakeCalled(node, Move(layer), call.changes + 1);
    if (!made) {
        return LayerResult::Failure(made.Error());
    }

    totals.Add(made.Value()->PlannedTotals());
    if (auto reserved = instance_.ReserveUnits(totals); !reserved) {
        return LayerResult::Failure(reserved.Error());
    }

    // 여기부터 실패하지 않는다.
    ++call.changes;
    if (IsWaiting()) {
        // 이 단위를 끼울 때 함께 들어간다.
        call.unit = Move(made.Value());
        return Reject(AnimationLayerStatus::Accepted);
    }

    // 곧 사라질 단위의 안에서 기다리던 것은 버린다.
    call.unit->DropWaiting();
    call.next = Move(made.Value());
    instance_.hasWaitingLayers_ = true;
    if (instance_.status_ == AnimationGraphInstance::Status::NeverUpdated) {
        instance_.PlaceLayers();
    }

    return Reject(AnimationLayerStatus::Accepted);
}

Result<AnimationLayerResult> AnimationGraphUnit::CancelLayer(Call& call) noexcept {
    using namespace animation_graph_layers;
    // 기다리는 동안 다른 레이어가 이 자리를 믿고 커졌을 수 있다.
    AnimationUnitTotals totals = instance_.unit_->PlannedTotals();
    totals.Remove(call.next->PlannedTotals());
    totals.Add(call.unit->PlannedTotals());
    if (totals.units > AnimationMaxGraphUnits) {
        return Reject(AnimationLayerStatus::TooMany);
    }

    if (auto reserved = instance_.ReserveUnits(totals); !reserved) {
        return LayerResult::Failure(reserved.Error());
    }

    call.next = nullptr;
    return Reject(AnimationLayerStatus::Accepted);
}

AnimationUnitTotals AnimationGraphUnit::PlannedTotals() const noexcept {
    AnimationUnitTotals totals;
    ForEachPlanned([&](const AnimationGraphUnit& unit) noexcept {
        ++totals.units;
        totals.playbacks += unit.CountPlaybacks();
    });
    return totals;
}

void AnimationGraphUnit::DropWaiting() noexcept {
    for (Call& call : calls_) {
        call.next = nullptr;
        call.unit->DropWaiting();
    }
}

bool AnimationGraphUnit::PlaceWaiting() noexcept {
    bool hasPlaced = false;
    for (usize index = 0; index < calls_.Size(); ++index) {
        Call& call = calls_[index];
        const uint32 node = Program().Calls()[index].pose;
        if (!call.next) {
            if (call.unit->PlaceWaiting()) {
                // 물러난 재생이 두 겹 이상 안에 있었어도 여기까지 올라와 있다. 남은 것으로 다시
                // 적는다. 앞 갱신에 돌지 않은 노드면 지우기만 한다.
                records_[node].remaining = AnimationRemainingTime();
                records_[node].remainingWeight = 0.0f;
                call.unit->PassRemainingTime();
                hasPlaced = true;
            }

            continue;
        }

        hasPlaced = true;
        instance_.RetireUnits(*call.unit);
        // 아래에서 continues를 바꾸기 전에 넘긴다. 물러나는 단위가 처음 상태에 들어가며 한 부탁은
        // 끼운 때의 값으로 가려낸다.
        call.unit->HandOverResets();
        // 보이던 레이어만 잇는다. 앞에 끼운 뒤로 성공한 갱신이 없으면 그때의 판정이 남아 있다.
        call.continues = call.continues || (instance_.hasSucceeded_ && !IsRestarted(node));
        instance_.hasContinuedLayers_ = instance_.hasContinuedLayers_ || call.continues;
        // 물러난 레이어의 남은 시간으로 바깥의 자동 전이가 일어나지 않게 한다.
        records_[node].remaining = AnimationRemainingTime();
        records_[node].remainingWeight = 0.0f;
        call.unit = Move(call.next);
        call.unit->ForEachPlanned(
            [&](AnimationGraphUnit& unit) noexcept { unit.firstUpdate_ = instance_.update_ + 1; });
    }

    return hasPlaced;
}

// 되돌리라는 부탁은 노드의 차례가 와야 아래로 간다. 차례가 오지 않은 것을 바깥 입력에 마저 넘긴다.
void AnimationGraphUnit::HandOverResets() noexcept {
    const Span<const AnimationPoseNode> poses = Program().Poses();
    for (uint32 node = 0; node < poses.Size(); ++node) {
        const AnimationPoseNode& pose = poses[node];
        if (records_[node].reset &&
            (pose.kind != AnimationNodeKind::SavePose || IsRestarted(node))) {
            PassReset(node);
        }

        if (pose.kind == AnimationNodeKind::CallGraph) {
            Called(pose).HandOverResets();
        }
    }
}

void AnimationGraphUnit::PassReset(uint32 node) noexcept {
    const AnimationPoseNode& pose = Program().Poses()[node];
    if (pose.kind == AnimationNodeKind::CallGraph) {
        // 바깥의 입력에는 안쪽의 입력 pose가 넘긴다.
        Called(pose).records_[0].reset = true;
    } else if (pose.kind == AnimationNodeKind::InputPose && outer_ != nullptr) {
        // 막 끼운 레이어가 처음 상태에 들어가며 한 부탁이다. 바깥의 입력은 보이던 것을 이어 간다.
        if (!outer_->CallOf(outerNode_).continues) {
            outer_->records_[outerInputs_[pose.boundary]].reset = true;
        }
    } else {
        for (const uint32 input : pose.poses) {
            records_[input].reset = true;
        }
    }
}

Result<void> AnimationGraphUnit::BlendLayer(uint32 node) noexcept {
    const AnimationCallSettings& settings =
        *Program().Calls()[Program().Poses()[node].boundary].settings;
    if (!CallOf(node).continues || !(settings.blendDuration > 0.0f)) {
        return Result<void>::Success();
    }

    AnimationInertialRequest request;
    request.seconds = settings.blendDuration;
    // 메시에 없는 것은 연결할 때 알렸다.
    if (!settings.blendProfile.IsNone() &&
        binding_->Bones().FindBlendProfile(settings.blendProfile) != nullptr) {
        request.boneProfile = settings.blendProfile;
    }

    return RequestInertialBlend(node, request);
}

void AnimationGraphUnit::EndContinuedLayers() noexcept {
    for (Call& call : calls_) {
        call.continues = false;
    }
}

// --- 인스턴스 ---

Result<AnimationLayerResult>
AnimationGraphInstance::SetLayer(Name path, SharedPtr<const AnimationGraphBinding> layer) noexcept {
    using namespace animation_graph_layers;
    ROCKS_ASSERT(unit_);
    auto parts = SplitAnimationPath(unit_->Program().Names(), path);
    if (!parts && parts.Error() != ErrorCode::NotFound) {
        return LayerResult::Failure(parts.Error());
    }

    AnimationGraphUnit* const unit = parts ? FindPlannedUnit(parts.Value().graph) : nullptr;
    const Optional<uint32> found =
        unit != nullptr ? unit->FindLayer(parts.Value().name) : Optional<uint32>();
    return found ? unit->SetLayer(*found, Move(layer)) : Reject(AnimationLayerStatus::NotFound);
}

Result<bool> AnimationGraphInstance::HasLayer(Name path) const noexcept {
    ROCKS_ASSERT(unit_);
    auto parts = SplitAnimationPath(unit_->Program().Names(), path);
    if (!parts) {
        return parts.Error() == ErrorCode::NotFound ? Result<bool>::Success(false)
                                                    : Result<bool>::Failure(parts.Error());
    }

    const AnimationGraphUnit* const unit = FindPlannedUnit(parts.Value().graph);
    return Result<bool>::Success(unit != nullptr && unit->FindLayer(parts.Value().name).HasValue());
}

const AnimationGraphBinding* AnimationGraphInstance::FindGraph(Name path) const noexcept {
    const AnimationGraphUnit* const unit = FindUnit(path);
    return unit != nullptr ? &unit->Binding() : nullptr;
}

AnimationGraphUnit* AnimationGraphInstance::FindUnit(Name path) const noexcept {
    for (AnimationGraphUnit* const unit : units_) {
        if (unit->Path() == path) {
            return unit;
        }
    }

    return nullptr;
}

AnimationGraphUnit* AnimationGraphInstance::FindPlannedUnit(Name path) const noexcept {
    AnimationGraphUnit* found = nullptr;
    unit_->ForEachPlanned([&](AnimationGraphUnit& unit) noexcept {
        if (found == nullptr && unit.Path() == path) {
            found = &unit;
        }
    });
    return found;
}

Result<void> AnimationGraphInstance::ReserveUnits(const AnimationUnitTotals& totals) noexcept {
    if (auto reserved = units_.TryReserve(totals.units); !reserved) {
        return reserved;
    }

    // 기다리던 것을 끼울 때 물러날 수 있는 것은 지금 도는 단위뿐이다.
    if (auto reserved = retiredLayers_.TryReserve(retiredLayers_.Size() + units_.Size());
        !reserved) {
        return reserved;
    }

    // 입력이 있는 노드가 재생까지 하면 처음 몇 갱신에 늘어난다.
    if (auto reserved = playbacks_.TryReserve(totals.playbacks); !reserved) {
        return reserved;
    }

    return syncGroups_->Reserve(totals.playbacks);
}

void AnimationGraphInstance::ListUnits() noexcept {
    units_.Clear();
    unit_->ForEachPlanned([&](AnimationGraphUnit& unit) noexcept {
        // ReserveUnits가 자리를 잡아 실패하지 않는다.
        (void)units_.TryPushBack(&unit);
    });
}

void AnimationGraphInstance::PlaceLayers() noexcept {
    if (!hasWaitingLayers_) {
        return;
    }

    hasWaitingLayers_ = false;
    // 물러날 단위의 노드를 가리킨다.
    playbacks_.Clear();
    unit_->PlaceWaiting();
    ListUnits();
}

void AnimationGraphInstance::ReleaseRetiredLayers() noexcept {
    retiredLayers_.Clear();
    if (syncGroups_) {
        syncGroups_->ReleaseOldClips(succeeded_);
    }
}

void AnimationGraphInstance::RetireUnits(const AnimationGraphUnit& unit) noexcept {
    // 갱신한 적이 없으면 이벤트도 내지 않았다.
    if (update_ == 0) {
        return;
    }

    unit.ForEachPlanned([&](const AnimationGraphUnit& each) noexcept {
        if (!retiredLayers_.Contains(each.SharedBinding())) {
            // ReserveUnits가 자리를 잡아 실패하지 않는다.
            (void)retiredLayers_.TryPushBack(each.SharedBinding());
        }
    });
}

// --- 파라미터 ---

Result<AnimationGraphInstance::ParameterPlace>
AnimationGraphInstance::FindParameter(AnimationGraphUnit* unit, Name name,
                                      AnimationValueType type) const noexcept {
    using Place = Result<ParameterPlace>;
    if (unit == nullptr) {
        return Place::Failure(ErrorCode::NotFound);
    }

    const AnimationGraphProgram& program = unit->Program();
    const uint32 index = program.FindParameter(name);
    if (index == program.Parameters().Size()) {
        return Place::Failure(ErrorCode::NotFound);
    }

    return program.Parameters()[index].type == type ? Place::Success(ParameterPlace{unit, index})
                                                    : Place::Failure(ErrorCode::TypeMismatch);
}

Result<void> AnimationGraphInstance::SetParameter(Name path, AnimationValueType type,
                                                  AnimationValueSlot value) noexcept {
    return WriteParameter(path, type, &value);
}

Result<void> AnimationGraphInstance::ResetParameter(Name path, AnimationValueType type) noexcept {
    return WriteParameter(path, type, nullptr);
}

Result<void> AnimationGraphInstance::WriteParameter(Name path, AnimationValueType type,
                                                    const AnimationValueSlot* value) noexcept {
    ROCKS_ASSERT(unit_);
    auto parts = SplitAnimationPath(unit_->Program().Names(), path);
    if (!parts) {
        return Result<void>::Failure(parts.Error());
    }

    auto place = FindParameter(FindPlannedUnit(parts.Value().graph), parts.Value().name, type);
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    if (place.Value().unit->IsParameterGiven(place.Value().index)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 단위마다 프로그램이 달라 기본값도 다를 수 있다.
    const auto write = [value](const ParameterPlace& target) noexcept {
        target.unit->Values().SetParameter(
            target.index,
            value != nullptr ? *value : target.unit->Program().ParameterDefaults()[target.index]);
    };
    write(place.Value());
    // 끼우기를 기다리는 동안 보이는 것은 옛 단위다.
    auto shown = FindParameter(FindUnit(parts.Value().graph), parts.Value().name, type);
    if (shown && !shown.Value().unit->IsParameterGiven(shown.Value().index)) {
        write(shown.Value());
    }

    return Result<void>::Success();
}

Result<AnimationParameterState>
AnimationGraphInstance::Parameter(Name path, AnimationValueType type) const noexcept {
    using Value = Result<AnimationParameterState>;
    ROCKS_ASSERT(unit_);
    auto parts = SplitAnimationPath(unit_->Program().Names(), path);
    if (!parts) {
        return Value::Failure(parts.Error());
    }

    auto place = FindParameter(FindUnit(parts.Value().graph), parts.Value().name, type);
    if (!place) {
        return Value::Failure(place.Error());
    }

    const uint32 index = place.Value().index;
    const AnimationGraphUnit& unit = *place.Value().unit;
    AnimationParameterState state;
    state.value = unit.Values().Parameter(index);
    state.defaultValue = unit.Program().Parameters()[index].defaultValue;
    state.isGivenByCaller = unit.IsParameterGiven(index);
    return Value::Success(state);
}

} // namespace rocks
