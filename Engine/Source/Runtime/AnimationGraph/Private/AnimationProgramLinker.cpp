#include "AnimationProgramLinker.h"
#include "AnimationProgramTableCopy.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/AnimationReferenceSink.h>
#include <AnimationGraph/AnimationSettingsReader.h>
#include <AnimationGraph/AnimationSystemError.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks {

using animation_program_detail::CopyToArena;
using animation_program_detail::LinkCorrupt;
using animation_program_detail::SliceTable;

namespace {

inline constexpr LogCategory LogAnimationProgram{"AnimationGraph"};

// 속성에서 나온 오류를 로드의 오류로 바꾼다. 버전이 다른 것과 자료와 상관없는 실패는 그대로다.
ErrorCode LinkPropertyError(ErrorCode error) noexcept {
    return error == ErrorCode::Unsupported || IsAnimationReadSystemError(error)
               ? error
               : ErrorCode::CorruptData;
}

// assets의 순서를 바꾼다.
bool HasRepeatedAsset(Span<Guid> assets) noexcept {
    algo::Sort(assets,
               [](const Guid& left, const Guid& right) noexcept { return GuidLess(left, right); });
    for (usize index = 1; index < assets.Size(); ++index) {
        if (assets[index - 1] == assets[index]) {
            return true;
        }
    }

    return false;
}

bool HasSameNames(Span<const AnimationProgramParameter> parameters, usize index) noexcept {
    for (usize other = 0; other < index; ++other) {
        if (parameters[other].name == parameters[index].name) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> AnimationProgramLinker::Link() noexcept {
    program_.names_ = &names_;
    if (auto linked = LinkNodeTypes(); !linked) {
        return linked;
    }

    if (auto linked = LinkReferences(); !linked) {
        return linked;
    }

    if (auto linked = LinkParameters(); !linked) {
        return linked;
    }

    if (auto linked = LinkConstants(); !linked) {
        return linked;
    }

    if (auto linked = LinkCommands(); !linked) {
        return linked;
    }

    return LinkPoses();
}

Result<void> AnimationProgramLinker::LinkNodeTypes() noexcept {
    for (const AnimationProgramNodeType& type : tables_.nodeTypes) {
        if (type.key.IsEmpty()) {
            return LinkCorrupt();
        }

        const RegisteredAnimationNode* node = nodes_.Find(type.key);
        if (node == nullptr) {
            Log::Warning(LogAnimationProgram,
                         "Animation graph uses the node type \"{Key}\" that is not registered",
                         type.key);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (node->type.version != type.version) {
            Log::Warning(LogAnimationProgram,
                         "Animation graph was compiled with version {Compiled} of the node type "
                         "\"{Key}\" but version {Current} is registered; compile the graph again",
                         type.version, type.key, node->type.version);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (auto added = program_.nodeTypes_.TryPushBack(*node); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationProgramLinker::LinkReferences() noexcept {
    // 엔진 종류에서는 에셋 하나의 종류가 하나뿐이라 id만 봐도 된다. 다른 모듈의 노드는 엔진 종류로
    // 쓰는 에셋도 고를 수 있어 NodeAsset은 따로 본다.
    Array<Guid> engineAssets(allocator_);
    Array<Guid> nodeAssets(allocator_);
    for (const AnimationReference& reference : tables_.references) {
        if (reference.asset == Guid{}) {
            return LinkCorrupt();
        }

        Array<Guid>& assets =
            reference.kind == AnimationReferenceKind::NodeAsset ? nodeAssets : engineAssets;
        if (auto added = assets.TryPushBack(reference.asset); !added) {
            return added;
        }
    }

    if (HasRepeatedAsset(engineAssets.View()) || HasRepeatedAsset(nodeAssets.View())) {
        return LinkCorrupt();
    }

    auto copy = CopyToArena(program_.arena_, tables_.references.View());
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    program_.references_ = copy.Value();
    return Result<void>::Success();
}

Result<void> AnimationProgramLinker::LinkParameters() noexcept {
    const Span<const AnimationProgramParameter> parameters = tables_.parameters.View();
    if (parameters.Size() > AnimationMaxParameters) {
        return LinkCorrupt();
    }

    auto defaults = program_.arena_.TryNewArray<AnimationValueSlot>(parameters.Size());
    if (!defaults) {
        return Result<void>::Failure(defaults.Error());
    }

    for (usize index = 0; index < parameters.Size(); ++index) {
        const AnimationProgramParameter& parameter = parameters[index];
        AnimationValueSlot& value = defaults.Value()[index];
        value = MakeAnimationValueSlot(parameter.type, parameter.defaultValue);
        if (parameter.name.IsNone() || HasSameNames(parameters, index) ||
            SanitizeAnimationValue(parameter.type, value)) {
            return LinkCorrupt();
        }
    }

    auto copy = CopyToArena(program_.arena_, parameters);
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    program_.parameters_ = copy.Value();
    program_.parameterDefaults_ = defaults.Value();
    return Result<void>::Success();
}

Result<void> AnimationProgramLinker::LinkConstants() noexcept {
    auto constants = program_.arena_.TryNewArray<AnimationValueSlot>(tables_.constants.Size());
    if (!constants) {
        return Result<void>::Failure(constants.Error());
    }

    for (usize index = 0; index < tables_.constants.Size(); ++index) {
        const AnimationProgramConstant& constant = tables_.constants[index];
        AnimationValueSlot& value = constants.Value()[index];
        value = MakeAnimationValueSlot(constant.type, constant.value);
        if (SanitizeAnimationValue(constant.type, value)) {
            return LinkCorrupt();
        }
    }

    program_.constants_ = constants.Value();
    return Result<void>::Success();
}

Result<void*> AnimationProgramLinker::LinkNode(uint32 nodeType, AnimationProgramRange properties,
                                               void* memory) noexcept {
    using Settings = Result<void*>;
    const AnimationNodeType& type = program_.nodeTypes_[nodeType].type;
    Span<const uint8> bytes;
    if (!SliceTable(tables_.properties, properties, bytes) ||
        (type.properties == nullptr && !bytes.IsEmpty())) {
        return Settings::Failure(ErrorCode::CorruptData);
    }

    if (auto collected = CollectAnimationNodePins(type, bytes, allocator_, pins_); !collected) {
        return Settings::Failure(LinkPropertyError(collected.Error()));
    }

    if (type.properties == nullptr) {
        return Settings::Success(nullptr);
    }

    // 설정이 없는 노드도 속성의 버전과 모양은 확인한다.
    auto reader = OpenAnimationNodeProperties(type, bytes, allocator_);
    if (!reader) {
        return Settings::Failure(LinkPropertyError(reader.Error()));
    }

    if (type.readSettings == nullptr) {
        return Settings::Success(nullptr);
    }

    if (memory == nullptr) {
        auto allocated = program_.arena_.TryAllocate(type.settingsSize, type.settingsAlign);
        if (!allocated) {
            return Settings::Failure(allocated.Error());
        }

        memory = allocated.Value();
    }

    AnimationSettingsReader settings(reader.Value(), program_.references_, names_, program_.arena_);
    if (auto read = type.readSettings(settings, memory); !read) {
        return Settings::Failure(settings.NameError() != ErrorCode::None
                                     ? settings.NameError()
                                     : LinkPropertyError(read.Error()));
    }

    return Settings::Success(memory);
}

Result<Span<const uint32>>
AnimationProgramLinker::FindPoseAssets(const AnimationNodeType& type,
                                       AnimationProgramRange properties) noexcept {
    using Assets = Result<Span<const uint32>>;
    // LinkNode가 범위를 확인했다.
    const Span<const uint8> bytes(tables_.properties.Data() + properties.first, properties.count);
    auto reader = OpenAnimationNodeProperties(type, bytes, allocator_);
    if (!reader) {
        return Assets::Failure(LinkPropertyError(reader.Error()));
    }

    Array<AnimationReference> used(allocator_);
    AnimationReferenceSink sink(used);
    if (auto collected = type.collectReferences(reader.Value(), sink); !collected) {
        return Assets::Failure(LinkPropertyError(collected.Error()));
    }

    Array<uint32> found(allocator_);
    for (const AnimationReference& reference : used) {
        if (reference.kind == AnimationReferenceKind::Curve ||
            reference.kind == AnimationReferenceKind::NodeAsset) {
            continue;
        }

        uint32 index = 0;
        while (index < program_.references_.Size() && !(program_.references_[index] == reference)) {
            ++index;
        }

        if (index == program_.references_.Size()) {
            return Assets::Failure(ErrorCode::CorruptData);
        }

        // 무작위 재생은 같은 클립을 여러 번 넣을 수 있다.
        if (found.Contains(index)) {
            continue;
        }

        if (auto added = found.TryPushBack(index); !added) {
            return Assets::Failure(added.Error());
        }
    }

    return found.IsEmpty() ? Assets::Failure(ErrorCode::CorruptData)
                           : CopyToArena(program_.arena_, Span<const uint32>(found.View()));
}

bool AnimationProgramLinker::FindType(AnimationValueRef ref, uint32 resultLimit,
                                      AnimationValueType& type) const noexcept {
    const uint32 index = ref.Index();
    switch (ref.Table()) {
    case AnimationValueTable::Parameter:
        if (index >= tables_.parameters.Size()) {
            return false;
        }

        type = tables_.parameters[index].type;
        return true;
    case AnimationValueTable::Constant:
        if (index >= tables_.constants.Size()) {
            return false;
        }

        type = tables_.constants[index].type;
        return true;
    case AnimationValueTable::Result:
        if (index >= resultLimit) {
            return false;
        }

        type = resultTypes_[index];
        return true;
    }

    return false;
}

bool AnimationProgramLinker::CheckInputs(Span<const AnimationValueRef> inputs,
                                         uint32 resultLimit) const noexcept {
    usize next = 0;
    for (const AnimationNodePin& pin : pins_.View()) {
        if (!pin.input || !IsAnimationValuePin(pin.type)) {
            continue;
        }

        AnimationValueType type = AnimationValueType::Bool;
        if (next >= inputs.Size() || !FindType(inputs[next], resultLimit, type) ||
            type != ToAnimationValueType(pin.type)) {
            return false;
        }

        ++next;
    }

    return next == inputs.Size();
}

Result<void> AnimationProgramLinker::LinkCommand(uint32 index,
                                                 AnimationValueCommand& out) noexcept {
    const AnimationProgramCommand& command = tables_.commands[index];
    Span<const AnimationValueRef> inputs;
    if (command.nodeType >= program_.nodeTypes_.Size() ||
        !SliceTable(tables_.valueInputs, command.inputs, inputs)) {
        return LinkCorrupt();
    }

    const AnimationNodeType& type = program_.nodeTypes_[command.nodeType].type;
    if (type.kind != AnimationNodeKind::Value) {
        return LinkCorrupt();
    }

    auto settings = LinkNode(command.nodeType, command.properties);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    const uint32 firstResult = static_cast<uint32>(resultTypes_.Size());
    if (!CheckInputs(inputs, firstResult)) {
        return LinkCorrupt();
    }

    for (const AnimationNodePin& pin : pins_.View()) {
        if (pin.input) {
            continue;
        }

        if (auto added = resultTypes_.TryPushBack(ToAnimationValueType(pin.type)); !added) {
            return added;
        }

        if (auto added = resultCommands_.TryPushBack(index); !added) {
            return added;
        }
    }

    // 값 자리의 번호에 들어가야 한다.
    if (resultTypes_.Size() > AnimationValueRef::MaxIndex) {
        return LinkCorrupt();
    }

    auto inputCopy = CopyToArena(program_.arena_, inputs);
    if (!inputCopy) {
        return Result<void>::Failure(inputCopy.Error());
    }

    auto outputCopy = CopyToArena(
        program_.arena_, Span<const AnimationValueType>(resultTypes_.Data() + firstResult,
                                                        resultTypes_.Size() - firstResult));
    if (!outputCopy) {
        return Result<void>::Failure(outputCopy.Error());
    }

    out.evaluate = type.evaluate;
    out.settings = settings.Value();
    out.inputs = inputCopy.Value();
    out.outputs = outputCopy.Value();
    out.firstResult = firstResult;
    out.nodeType = command.nodeType;
    out.hasState = type.valueStateSize != 0;
    if (out.hasState) {
        out.stateOffset = program_.valueStateLayout_.Add(type.valueStateSize, type.valueStateAlign);
    }

    const uint32 inputCount = static_cast<uint32>(inputs.Size());
    program_.maxCommandInputs_ =
        inputCount > program_.maxCommandInputs_ ? inputCount : program_.maxCommandInputs_;
    return Result<void>::Success();
}

Result<void> AnimationProgramLinker::LinkCommands() noexcept {
    if (tables_.commands.Size() > AnimationMaxNodes) {
        return LinkCorrupt();
    }

    auto commands = program_.arena_.TryNewArray<AnimationValueCommand>(tables_.commands.Size());
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    for (uint32 index = 0; index < tables_.commands.Size(); ++index) {
        if (auto linked = LinkCommand(index, commands.Value()[index]); !linked) {
            return linked;
        }
    }

    program_.commands_ = commands.Value();
    program_.resultCount_ = static_cast<uint32>(resultTypes_.Size());
    return Result<void>::Success();
}

Result<void> AnimationProgramLinker::LinkPose(uint32 index, AnimationPoseNode& out) noexcept {
    const AnimationProgramPose& pose = tables_.poses[index];
    Span<const uint32> poses;
    Span<const AnimationValueRef> inputs;
    Span<const uint32> required;
    if (pose.nodeType >= program_.nodeTypes_.Size() ||
        !SliceTable(tables_.poseInputs, pose.poses, poses) ||
        !SliceTable(tables_.valueInputs, pose.inputs, inputs) ||
        !FindRequired(pose.required, required)) {
        return LinkCorrupt();
    }

    const AnimationNodeKind kind = program_.nodeTypes_[pose.nodeType].type.kind;
    const bool isPoseKind =
        kind == AnimationNodeKind::Pose || kind == AnimationNodeKind::SavePose ||
        kind == AnimationNodeKind::UsePose || kind == AnimationNodeKind::Output ||
        kind == AnimationNodeKind::StateMachine || kind == AnimationNodeKind::InputPose ||
        kind == AnimationNodeKind::CallGraph || kind == AnimationNodeKind::TransitionSource ||
        kind == AnimationNodeKind::TransitionTarget;
    if (!isPoseKind || (kind == AnimationNodeKind::Output) != (index == 0)) {
        return LinkCorrupt();
    }

    auto settings = LinkNode(pose.nodeType, pose.properties);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    // 읽기 노드는 핀 대신 저장 노드 하나를 입력으로 적는다.
    usize poseCount = kind == AnimationNodeKind::UsePose ? 1 : 0;
    for (const AnimationNodePin& pin : pins_.View()) {
        poseCount += pin.input && pin.type == AnimationPinType::Pose ? 1 : 0;
    }

    // 상태 기계의 입력은 상태와 전이 그래프의 수만큼이다. LinkMachines가 본다.
    if ((poses.Size() != poseCount && kind != AnimationNodeKind::StateMachine) ||
        !CheckInputs(inputs, static_cast<uint32>(resultTypes_.Size()))) {
        return LinkCorrupt();
    }

    for (const uint32 input : poses) {
        if (input <= index || input >= tables_.poses.Size()) {
            return LinkCorrupt();
        }
    }

    auto poseCopy = CopyToArena(program_.arena_, poses);
    auto inputCopy = CopyToArena(program_.arena_, inputs);
    auto requiredCopy = CopyToArena(program_.arena_, required);
    if (!poseCopy || !inputCopy || !requiredCopy) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (kind == AnimationNodeKind::StateMachine) {
        LinkedMachine machine;
        machine.pose = index;
        machine.machine = static_cast<AnimationStateMachine*>(settings.Value());
        if (auto added = machines_.TryPushBack(machine); !added) {
            return added;
        }
    }

    out.kind = kind;
    out.space = pose.space;
    out.nodeType = pose.nodeType;
    out.settings = settings.Value();
    out.poses = poseCopy.Value();
    out.inputs = inputCopy.Value();
    out.required = requiredCopy.Value();
    const AnimationNodeType& type = program_.nodeTypes_[pose.nodeType].type;
    if (AnimationNodePoseRule(type) == AnimationPoseRule::Asset) {
        auto assets = FindPoseAssets(type, pose.properties);
        if (!assets) {
            return Result<void>::Failure(assets.Error());
        }

        out.assets = assets.Value();
    }

    const AnimationPoseFunctions& functions = program_.PoseFunctions(out);
    out.stateOffset = program_.stateLayout_.Add(functions.stateSize, functions.stateAlign);
    out.sharedOffset = program_.sharedLayout_.Add(functions.sharedSize, functions.sharedAlign);
    return Result<void>::Success();
}

Result<void> AnimationProgramLinker::LinkPoses() noexcept {
    // 출력과 그 아래의 노드가 적어도 하나씩 있다.
    if (tables_.poses.Size() < 2 || tables_.poses.Size() > AnimationMaxNodes ||
        tables_.requiredCommands.Size() > AnimationMaxRequiredCommands) {
        return LinkCorrupt();
    }

    auto poses = program_.arena_.TryNewArray<AnimationPoseNode>(tables_.poses.Size());
    if (!poses) {
        return Result<void>::Failure(poses.Error());
    }

    for (uint32 index = 0; index < tables_.poses.Size(); ++index) {
        if (auto linked = LinkPose(index, poses.Value()[index]); !linked) {
            return linked;
        }
    }

    program_.poses_ = poses.Value();
    if (auto checked = CheckPoseUses(program_.poses_); !checked) {
        return checked;
    }

    if (auto linked = LinkMachines(); !linked) {
        return linked;
    }

    if (auto linked = LinkTransitionGraphs(poses.Value()); !linked) {
        return linked;
    }

    if (auto linked = LinkCalls(poses.Value()); !linked) {
        return linked;
    }

    if (auto checked = CheckPoseSpaces(program_.poses_); !checked) {
        return checked;
    }

    if (auto listed = ListPlayers(); !listed) {
        return listed;
    }

    if (auto found = FindPlayers(); !found) {
        return found;
    }

    if (auto found = FindComponentInertia(program_.poses_); !found) {
        return found;
    }

    return CheckRequired();
}

// 관성을 부탁할 수 있는 노드에서 출력까지 관성 노드를 만나지 않는 길이 있는지 본다. 부르는 노드의
// 입력에서 온 요청은 불린 그래프를 그대로 지나는 것으로 본다.
Result<void>
AnimationProgramLinker::FindComponentInertia(Span<const AnimationPoseNode> poses) noexcept {
    // 노드의 요청이 컴포넌트까지 갈 수 있는지다(0 또는 1).
    Array<uint8> reaches(allocator_);
    if (auto sized = reaches.TryResize(poses.Size()); !sized) {
        return sized;
    }

    // 받는 노드가 앞에 있으므로 차례가 오면 그 노드를 읽는 쪽은 모두 정해져 있다.
    reaches[0] = 1;
    for (usize index = 0; index < poses.Size(); ++index) {
        const AnimationPoseNode& pose = poses[index];
        const AnimationPoseFunctions& functions = program_.PoseFunctions(pose);
        if (reaches[index] == 0) {
            continue;
        }

        if (pose.kind == AnimationNodeKind::CallGraph) {
            AnimationCallNode& call = calls_[pose.boundary];
            call.reachesOutput = true;
            // 레이어를 바꾸면 이 노드가 부탁한다.
            program_.usesComponentInertia_ =
                program_.usesComponentInertia_ ||
                (call.settings->isLayer && call.settings->blendDuration > 0.0f);
        }

        if (functions.makesInertialRequests != nullptr &&
            functions.makesInertialRequests(pose.settings)) {
            program_.usesComponentInertia_ = true;
        }

        if (functions.requestInertialBlend == nullptr) {
            for (const uint32 input : pose.poses) {
                reaches[input] = 1;
            }
        }
    }

    return Result<void>::Success();
}

// 저장한 자세는 읽기 노드만 하나 이상이 쓰고, 다른 자세는 정확히 한 노드가 쓴다.
Result<void> AnimationProgramLinker::CheckPoseUses(Span<const AnimationPoseNode> poses) noexcept {
    Array<uint32> uses(allocator_);
    if (auto sized = uses.TryResize(poses.Size()); !sized) {
        return sized;
    }

    for (const AnimationPoseNode& pose : poses) {
        for (const uint32 input : pose.poses) {
            if ((poses[input].kind == AnimationNodeKind::SavePose) !=
                (pose.kind == AnimationNodeKind::UsePose)) {
                return LinkCorrupt();
            }

            ++uses[input];
        }
    }

    for (usize index = 1; index < poses.Size(); ++index) {
        const bool saved = poses[index].kind == AnimationNodeKind::SavePose;
        if (uses[index] == 0 || (!saved && uses[index] != 1)) {
            return LinkCorrupt();
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationProgramLinker::CheckPoseSpaces(Span<const AnimationPoseNode> poses) noexcept {
    Array<AnimationPoseSpace> stateSpaces(allocator_);
    if (auto found = FindStateSpaces(poses, stateSpaces); !found) {
        return found;
    }

    Array<AnimationPoseSpace> inputs(allocator_);
    for (const AnimationPoseNode& pose : poses) {
        // 상태 기계가 주는 자세다.
        if (pose.kind == AnimationNodeKind::TransitionSource ||
            pose.kind == AnimationNodeKind::TransitionTarget) {
            if (pose.space != stateSpaces[pose.machine]) {
                return LinkCorrupt();
            }

            continue;
        }

        inputs.Clear();
        for (const uint32 input : pose.poses) {
            if (auto added = inputs.TryPushBack(poses[input].space); !added) {
                return added;
            }
        }

        // 가산인 에셋을 쓰는지는 에셋을 읽어야 안다. 여기서는 적힌 값이 한 공간인지만 본다.
        const AnimationPoseRule rule =
            AnimationNodePoseRule(program_.nodeTypes_[pose.nodeType].type);
        const auto space = ResolveAnimationPoseSpace(rule, inputs.View(), pose.space);
        if (!space || *space != pose.space ||
            (rule == AnimationPoseRule::Asset && pose.space == AnimationPoseSpace::AnyAdditive)) {
            return LinkCorrupt();
        }
    }

    return Result<void>::Success();
}

// 목록의 자리는 프로그램이 직접 적는다. 한 자리를 여러 목록이 가리키면 작은 파일로 큰 메모리를 쓰게
// 할 수 있으므로, 모두 더한 길이가 표를 넘지 않아야 한다.
bool AnimationProgramLinker::FindRequired(AnimationProgramRange range,
                                          Span<const uint32>& out) noexcept {
    if (!SliceTable(tables_.requiredCommands, range, out)) {
        return false;
    }

    requiredCount_ += range.count;
    return requiredCount_ <= tables_.requiredCommands.Size();
}

// 필요 목록은 번호가 커지는 순서이고, 목록의 명령과 inputs가 읽는 결과를 만드는 명령을 모두 담는다.
bool AnimationProgramLinker::IsRequiredValid(Span<const uint32> required,
                                             Span<const AnimationValueRef> inputs,
                                             AnimationValueUse use, uint32 mark,
                                             Span<uint32> marks) const noexcept {
    const auto isReady = [&](Span<const AnimationValueRef> refs) noexcept {
        for (const AnimationValueRef ref : refs) {
            if (ref.Table() == AnimationValueTable::Result &&
                marks[resultCommands_[ref.Index()]] != mark) {
                return false;
            }
        }

        return true;
    };

    for (usize entry = 0; entry < required.Size(); ++entry) {
        const uint32 command = required[entry];
        if (command >= program_.commands_.Size() || (entry > 0 && command <= required[entry - 1])) {
            return false;
        }

        const AnimationValueCommand& linked = program_.commands_[command];
        if (!CanUseAnimationValue(program_.nodeTypes_[linked.nodeType].type.placement, use) ||
            !isReady(linked.inputs)) {
            return false;
        }

        marks[command] = mark;
    }

    return isReady(inputs);
}

Result<void> AnimationProgramLinker::CheckRequired() noexcept {
    // 명령마다 마지막으로 담긴 목록의 번호다.
    Array<uint32> marks(allocator_);
    if (auto sized = marks.TryResize(program_.commands_.Size()); !sized) {
        return sized;
    }

    uint32 mark = 0;
    for (const AnimationPoseNode& pose : program_.poses_) {
        const AnimationValueUse use = pose.transition == NoAnimationTransition
                                          ? AnimationValueUse::Pose
                                          : AnimationValueUse::TransitionPose;
        if (!IsRequiredValid(pose.required, pose.inputs, use, ++mark, marks.View())) {
            return LinkCorrupt();
        }
    }

    // 조건은 한 갱신에 여러 번 계산하므로 상태가 있는 노드를 쓰지 못한다.
    const auto isConditionValid = [&](const AnimationCondition& condition) noexcept {
        return IsRequiredValid(condition.required,
                               Span<const AnimationValueRef>(&condition.value, 1),
                               AnimationValueUse::Condition, ++mark, marks.View());
    };

    for (const LinkedMachine& linked : machines_) {
        for (const AnimationMachineState& state : linked.machine->states) {
            if (!isConditionValid(state.condition)) {
                return LinkCorrupt();
            }
        }

        for (const AnimationMachineTransition& transition : linked.machine->transitions) {
            if (!isConditionValid(transition.condition)) {
                return LinkCorrupt();
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
