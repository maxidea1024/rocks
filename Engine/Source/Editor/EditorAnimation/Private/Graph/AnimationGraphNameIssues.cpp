#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphNameIssues.h"

#include <Animation/BranchFilter.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerMode.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByIntProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByNameProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateSecondsProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateValueProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTransitionMode.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_graph_name_issues {

using Source = AnimationNameSource;

constexpr TextLiteral NoSlotText =
    Loc("AnimationGraphEditor.Details.NoSlot", "The skeleton has no slot named {Name}.");
constexpr TextLiteral NoBoneText =
    Loc("AnimationGraphEditor.Details.NoBone", "The skeleton has no bone named {Name}.");
constexpr TextLiteral NoProfileText = Loc("AnimationGraphEditor.Details.NoBlendProfile",
                                          "The skeleton has no blend profile named {Name}.");
constexpr TextLiteral NoMaskText =
    Loc("AnimationGraphEditor.Details.NoBlendMask", "The skeleton has no blend mask named {Name}.");
constexpr TextLiteral NoPoseText =
    Loc("AnimationGraphEditor.Details.NoSavedPose", "This graph has no saved pose named {Name}.");
constexpr TextLiteral NoMachineText = Loc("AnimationGraphEditor.Details.NoStateMachine",
                                          "This graph has no state machine named {Name}.");
constexpr TextLiteral NoStateText =
    Loc("AnimationGraphEditor.Details.NoState", "The state machine has no state named {Name}.");

const TextLiteral& IssueText(Source source) noexcept {
    switch (source) {
    case Source::Slot:
        return NoSlotText;
    case Source::Bone:
        return NoBoneText;
    case Source::BlendMask:
        return NoMaskText;
    case Source::SavedPose:
        return NoPoseText;
    case Source::StateMachine:
        return NoMachineText;
    case Source::State:
        return NoStateText;
    default:
        return NoProfileText;
    }
}

bool Contains(Span<const String> names, StringView name) noexcept {
    for (const String& candidate : names) {
        if (NameTextEquals(candidate.View(), name)) {
            return true;
        }
    }

    return false;
}

} // namespace animation_graph_name_issues

AnimationNameIssueFinder::AnimationNameIssueFinder(Allocator& allocator,
                                                   const AnimationGraphNameLists& lists,
                                                   NamePool& names) noexcept
    : allocator_(allocator), lists_(lists), names_(names), read_(allocator),
      hasSkeleton_(!lists.SkeletonObject().IsNull()) {
}

AnimationNameIssueFinder::~AnimationNameIssueFinder() noexcept = default;

Result<void> AnimationNameIssueFinder::Collect(const InstancedStruct<>& properties,
                                               const AnimationNameReader& reader,
                                               Array<AnimationNameIssue>& out) noexcept {
    using Source = AnimationNameSource;
    if (const auto* const slot = properties.Get<AnimationSlotNodeProperties>()) {
        return Check(Source::Slot, slot->slot, "properties.slot", out);
    }

    if (const auto* const layers = properties.Get<AnimationLayeredBlendProperties>()) {
        return CheckLayers(*layers, out);
    }

    if (const auto* const layer = properties.Get<AnimationLayerProperties>()) {
        return Check(Source::BlendProfile, layer->blendProfile, "properties.blendProfile", out);
    }

    if (const auto* const inertialize = properties.Get<AnimationInertializeNodeProperties>()) {
        return Check(Source::BlendProfile, inertialize->boneProfile, "properties.boneProfile", out);
    }

    if (const auto* const transition = properties.Get<AnimationStateTransitionProperties>()) {
        // 직접 그린 전이는 프로필을 쓰지 않는다.
        return transition->mode == AnimationTransitionMode::Custom
                   ? Result<void>::Success()
                   : Check(Source::BlendProfile, transition->boneProfile, "properties.boneProfile",
                           out);
    }

    constexpr StringView SelectProfile = "properties.blend.boneProfile";
    if (const auto* const select = properties.Get<AnimationSelectByBoolProperties>()) {
        return Check(Source::BlendProfile, select->blend.boneProfile, SelectProfile, out);
    }

    if (const auto* const select = properties.Get<AnimationSelectByIntProperties>()) {
        return Check(Source::BlendProfile, select->blend.boneProfile, SelectProfile, out);
    }

    if (const auto* const select = properties.Get<AnimationSelectByNameProperties>()) {
        return Check(Source::BlendProfile, select->blend.boneProfile, SelectProfile, out);
    }

    if (const auto* const pose = properties.Get<AnimationSavedPoseProperties>()) {
        return reader.kind == AnimationNodeKind::UsePose
                   ? Check(Source::SavedPose, pose->name, "properties.name", out)
                   : Result<void>::Success();
    }

    if (const auto* const seconds = properties.Get<AnimationStateSecondsProperties>()) {
        return Check(Source::StateMachine, seconds->machine, "properties.machine", out);
    }

    if (const auto* const value = properties.Get<AnimationStateValueProperties>()) {
        auto checked = Check(Source::StateMachine, value->machine, "properties.machine", out);
        return checked ? CheckState(value->state, reader, out) : Move(checked);
    }

    return Result<void>::Success();
}

Result<void> AnimationNameIssueFinder::CheckLayers(const AnimationLayeredBlendProperties& layers,
                                                   Array<AnimationNameIssue>& out) noexcept {
    constexpr StringView LayersPath = "properties.layers";
    for (usize index = 0; index < layers.layers.Size(); ++index) {
        const AnimationPoseLayer& layer = layers.layers[index];
        if (layers.mode == AnimationLayerMode::Mask) {
            StringBuilder<> path(allocator_);
            if (auto written = path.TryAppendFormat("{}[{}].mask", LayersPath, index); !written) {
                return written;
            }

            const StringView paths[] = {LayersPath, path.View()};
            if (auto checked = Check(AnimationNameSource::BlendMask, layer.mask, paths, out);
                !checked) {
                return checked;
            }

            continue;
        }

        StringBuilder<> branches(allocator_);
        if (auto written = branches.TryAppendFormat("{}[{}].branches", LayersPath, index);
            !written) {
            return written;
        }

        for (usize branch = 0; branch < layer.branches.Size(); ++branch) {
            StringBuilder<> path(allocator_);
            if (auto written = path.TryAppendFormat("{}[{}].boneName", branches.View(), branch);
                !written) {
                return written;
            }

            const StringView paths[] = {LayersPath, branches.View(), path.View()};
            if (auto checked =
                    Check(AnimationNameSource::Bone, layer.branches[branch].boneName, paths, out);
                !checked) {
                return checked;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationNameIssueFinder::CheckState(Name state, const AnimationNameReader& reader,
                                                  Array<AnimationNameIssue>& out) noexcept {
    // 없는 상태 기계는 그 이름에만 표시한다.
    const auto machine = IsKnown(AnimationNameSource::StateMachine, reader.machine);
    if (!machine) {
        return Result<void>::Failure(machine.Error());
    }

    if (state.IsNone() || !machine.Value()) {
        return Result<void>::Success();
    }

    Array<String> states(allocator_);
    if (auto collected = lists_.Collect(AnimationNameSource::State, reader, states); !collected) {
        return collected;
    }

    const auto text = names_.Acquire(state);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    // 이름을 비운 채 상태 기계 밖에 있는 노드는 볼 상태 기계가 없다. 컴파일이 알린다.
    const bool hasNoMachine = reader.machine.IsNone() && states.IsEmpty();
    return hasNoMachine || animation_graph_name_issues::Contains(states.View(), text.Value().View())
               ? Result<void>::Success()
               : Add(AnimationNameSource::State, state, "properties.state", out);
}

Result<void> AnimationNameIssueFinder::Check(AnimationNameSource source, Name name,
                                             Span<const StringView> paths,
                                             Array<AnimationNameIssue>& out) noexcept {
    const auto known = IsKnown(source, name);
    if (!known) {
        return Result<void>::Failure(known.Error());
    }

    for (const StringView path : paths) {
        if (known.Value()) {
            break;
        }

        if (auto added = Add(source, name, path, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationNameIssueFinder::Check(AnimationNameSource source, Name name, StringView path,
                                             Array<AnimationNameIssue>& out) noexcept {
    return Check(source, name, Span<const StringView>(&path, 1), out);
}

Result<bool> AnimationNameIssueFinder::IsKnown(AnimationNameSource source, Name name) noexcept {
    using IsKnownResult = Result<bool>;
    if (name.IsNone() || (IsSkeletonName(source) && !hasSkeleton_)) {
        return IsKnownResult::Success(true);
    }

    while (read_.Size() < static_cast<usize>(AnimationNameSource::Count)) {
        if (auto added = read_.TryPushBack(NameList(allocator_)); !added) {
            return IsKnownResult::Failure(added.Error());
        }
    }

    NameList& list = read_[static_cast<usize>(source)];
    if (!list.isRead) {
        if (auto collected = lists_.Collect(source, {}, list.names); !collected) {
            return IsKnownResult::Failure(collected.Error());
        }

        list.isRead = true;
    }

    const auto text = names_.Acquire(name);
    return text ? IsKnownResult::Success(
                      animation_graph_name_issues::Contains(list.names.View(), text.Value().View()))
                : IsKnownResult::Failure(text.Error());
}

Result<void> AnimationNameIssueFinder::Add(AnimationNameSource source, Name name, StringView path,
                                           Array<AnimationNameIssue>& out) noexcept {
    for (const AnimationNameIssue& issue : out) {
        if (issue.path.View() == path) {
            return Result<void>::Success();
        }
    }

    if (out.Size() >= AnimationMaxNameIssues) {
        return Result<void>::Success();
    }

    const auto text = names_.Acquire(name);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    AnimationNameIssue issue{.path = String(allocator_), .name = String(allocator_)};
    auto copied = issue.path.TryAssign(path);
    copied = copied ? issue.name.TryAssign(text.Value().View()) : Move(copied);
    if (!copied) {
        return copied;
    }

    issue.text = Text::Format(animation_graph_name_issues::IssueText(source),
                              {{"Name", Text::FromValue(text.Value().View())}});
    return out.TryPushBack(Move(issue));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
