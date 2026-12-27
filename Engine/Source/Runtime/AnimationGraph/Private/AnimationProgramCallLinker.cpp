#include "AnimationProgramLinker.h"
#include "AnimationProgramTableCopy.h"
#include "Nodes/AnimationInputPoseSettings.h"

#include <AnimationGraph/AnimationPathName.h>
#include <Core/Containers/HashSet.h>
#include <Core/Text/Name.h>

// 부르는 노드와 입력 pose의 연결, 남은 시간을 셀 노드의
// 목록이다(Docs/Design/AnimationGraph 19.3절).
namespace rocks {

using animation_program_detail::CopyToArena;
using animation_program_detail::LinkCorrupt;

Result<void> AnimationProgramLinker::CheckPathName(Name name) noexcept {
    if (name.IsNone()) {
        return LinkCorrupt();
    }

    auto text = names_.Acquire(name);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    return HasAnimationPathSeparator(text.Value().View()) ? LinkCorrupt() : Result<void>::Success();
}

Result<void> AnimationProgramLinker::CheckPathNames() noexcept {
    for (const AnimationProgramParameter& parameter : program_.parameters_) {
        if (auto checked = CheckPathName(parameter.name); !checked) {
            return checked;
        }
    }

    for (const AnimationMachineNode& machine : program_.machines_) {
        if (auto checked = CheckPathName(machine.name); !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationProgramLinker::LinkCalls(Span<AnimationPoseNode> poses) noexcept {
    if (auto checked = CheckPathNames(); !checked) {
        return checked;
    }

    HashSet<Name> callNames(allocator_);
    // 입력 pose와 파라미터는 부르는 노드의 핀이 되므로 서로도 겹칠 수 없다.
    HashSet<Name> pinNames(allocator_);
    for (const AnimationProgramParameter& parameter : program_.parameters_) {
        if (auto added = pinNames.Add(parameter.name); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    const auto addName = [this](HashSet<Name>& names, Name name) noexcept {
        if (auto checked = CheckPathName(name); !checked) {
            return checked;
        }

        auto added = names.Add(name);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        return added.Value() == InsertOutcome::AlreadyPresent ? LinkCorrupt()
                                                              : Result<void>::Success();
    };

    Array<AnimationCallNode> calls(allocator_);
    Array<AnimationInputPoseNode> inputs(allocator_);
    for (uint32 index = 0; index < poses.Size(); ++index) {
        AnimationPoseNode& pose = poses[index];
        if (pose.kind == AnimationNodeKind::CallGraph) {
            AnimationCallNode call;
            call.pose = index;
            call.settings = static_cast<const AnimationCallSettings*>(pose.settings);
            if (auto added = addName(callNames, call.settings->name); !added) {
                return added;
            }

            pose.boundary = static_cast<uint32>(calls.Size());
            if (auto added = calls.TryPushBack(call); !added) {
                return added;
            }
        } else if (pose.kind == AnimationNodeKind::InputPose) {
            // 전이 그래프는 한 프레임에 여러 번 평가하는데, 입력의 버퍼는 한 번만 넘겨받는다.
            if (pose.transition != NoAnimationTransition) {
                return LinkCorrupt();
            }

            AnimationInputPoseNode input;
            input.name =
                static_cast<const animation_nodes::AnimationInputPoseSettings*>(pose.settings)
                    ->name;
            input.pose = index;
            if (auto added = addName(pinNames, input.name); !added) {
                return added;
            }

            pose.boundary = static_cast<uint32>(inputs.Size());
            if (auto added = inputs.TryPushBack(input); !added) {
                return added;
            }
        }
    }

    auto linkedCalls = program_.arena_.TryNewArray<AnimationCallNode>(calls.Size());
    auto linkedInputs =
        CopyToArena(program_.arena_, Span<const AnimationInputPoseNode>(inputs.View()));
    if (!linkedCalls || !linkedInputs) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < calls.Size(); ++index) {
        linkedCalls.Value()[index] = calls[index];
    }

    calls_ = linkedCalls.Value();
    program_.calls_ = calls_;
    program_.inputPoses_ = linkedInputs.Value();
    return Result<void>::Success();
}

bool AnimationProgramLinker::CountsForRemainingTime(const AnimationPoseNode& pose) const noexcept {
    // 부르는 노드는 안쪽 재생의 시간을 대신 적는다. 전이 그래프의 재생은 세지 않는다.
    const AnimationPoseFunctions& functions = program_.PoseFunctions(pose);
    return pose.transition == NoAnimationTransition &&
           (pose.kind == AnimationNodeKind::CallGraph ||
            (functions.countsForRemainingTime != nullptr &&
             functions.countsForRemainingTime(pose.settings)));
}

Result<void> AnimationProgramLinker::ListPlayers() noexcept {
    Array<uint32> players(allocator_);
    for (uint32 index = 0; index < program_.poses_.Size(); ++index) {
        if (CountsForRemainingTime(program_.poses_[index])) {
            if (auto added = players.TryPushBack(index); !added) {
                return added;
            }
        }
    }

    auto copy = CopyToArena(program_.arena_, Span<const uint32>(players.View()));
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    program_.players_ = copy.Value();
    return Result<void>::Success();
}

} // namespace rocks
