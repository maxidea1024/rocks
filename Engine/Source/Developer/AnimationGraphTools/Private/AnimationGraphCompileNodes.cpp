#include "AnimationGraphCompilation.h"

#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/AnimationReferenceSink.h>
#include <AnimationGraph/AnimationSettingsReader.h>
#include <AnimationGraph/AnimationSyncMethod.h>
#include <AnimationGraph/AnimationSyncRole.h>
#include <Core/Guid.h>
#include <Core/Memory/FrameArena.h>
#include <NodeGraph/NodePropertyReader.h>

// 모은 노드의 핀, 값, 파라미터, 에셋, 가산 여부를 확인한다.
namespace rocks {

namespace {

StringView PoseSpaceMessage(AnimationPoseRule rule) noexcept {
    switch (rule) {
    case AnimationPoseRule::ApplyAdditive:
        return "The base must be a normal pose and the additive input must be an additive pose";
    case AnimationPoseRule::SameAsInputs:
        return "The input poses must all be normal, or all be additive in the same space";
    default:
        return "The input must be a normal pose, not an additive one";
    }
}

bool IsSampleKey(StringView key) noexcept {
    return key == AnimationClipSampleNodeKey || key == AnimationBlendSampleNodeKey;
}

bool HasSyncProperties(StringView key) noexcept {
    return key == AnimationSyncNodeKey || key == AnimationClipNodeKey ||
           key == AnimationBlendNodeKey || IsSampleKey(key);
}

bool IsStateValueKey(StringView key) noexcept {
    return key == AnimationStateSecondsNodeKey || key == AnimationStateWeightNodeKey ||
           key == AnimationStateRemainingSecondsNodeKey ||
           key == AnimationStateRemainingFractionNodeKey;
}

} // namespace

Result<void> AnimationGraphCompilation::CheckNodes() noexcept {
    if (auto reserved = references_.TryReserve(input_.assets.Size()); !reserved) {
        return reserved;
    }

    for (const AnimationGraphAssetInfo& asset : input_.assets) {
        if (auto pushed = references_.TryPushBack(asset.reference); !pushed) {
            return pushed;
        }
    }

    for (const uint32 index : reached_) {
        for (Input& input : InputsOf(index)) {
            if (auto checked = CheckInput(index, input); !checked) {
                return checked;
            }
        }

        const AnimationNodeType& type = *nodes_[index].type;
        if (type.kind == AnimationNodeKind::Parameter) {
            if (auto checked = CheckParameter(index); !checked) {
                return checked;
            }
        }

        if (type.kind == AnimationNodeKind::Constant) {
            if (auto checked = CheckConstant(index); !checked) {
                return checked;
            }
        }

        bool resolved = true;
        if (type.collectReferences != nullptr || type.poseRule == AnimationPoseRule::Asset) {
            if (auto checked = CheckReferences(index, resolved); !checked) {
                return checked;
            }
        }

        if (type.key == AnimationSlotNodeKey) {
            if (auto checked = CheckSlot(index, resolved); !checked) {
                return checked;
            }
        }

        if (resolved && HasSyncProperties(type.key)) {
            if (auto checked = CheckSync(index, resolved); !checked) {
                return checked;
            }
        }

        if (type.key == AnimationTransitionRequestedNodeKey) {
            if (auto checked = CheckRequestName(index, resolved); !checked) {
                return checked;
            }
        }

        if (IsStateValueKey(type.key)) {
            if (auto checked = CheckStateValue(index); !checked) {
                return checked;
            }
        }

        // 위에서 진단했으면 설정을 읽는 함수도 같은 까닭으로 실패한다.
        if (type.readSettings != nullptr && resolved) {
            if (auto checked = CheckSettings(index); !checked) {
                return checked;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::CheckInput(uint32 index, Input& input) noexcept {
    // 숨은 입력이다. 상태의 자세가 없는 것은 그 그래프의 Output이 알린다.
    if (input.pin == None) {
        return Result<void>::Success();
    }

    if (input.source != None) {
        return CheckSource(index, input);
    }

    const Pin& pin = PinsOf(index)[input.pin];
    if (pin.type.type != AnimationPinType::Pose) {
        return CheckInputValue(index, input);
    }

    return Report(Code::MissingPoseInput, index, pin.name,
                  input.dangling ? StringView("The pin is connected to a reroute node that has no "
                                              "input")
                                 : StringView("The pose input is not connected"));
}

Result<void> AnimationGraphCompilation::CheckSource(uint32 index, Input& input) noexcept {
    if (IsPoseInput(index, input)) {
        ++nodes_[input.source].poseUses;
    }

    const Pin& pin = PinsOf(index)[input.pin];
    uint32 valueOutputs = 0;
    for (const Pin& output : PinsOf(input.source)) {
        if (output.type.input) {
            continue;
        }

        if (!(output.name == input.sourcePin)) {
            valueOutputs += output.type.type != AnimationPinType::Pose ? 1 : 0;
            continue;
        }

        input.output = valueOutputs;
        return output.type.type == pin.type.type
                   ? Result<void>::Success()
                   : Report(Code::TypeMismatch, index, pin.name,
                            "The pin is connected to a pin of another type");
    }

    return Report(Code::RetainedPinConnected, input.source, input.sourcePin,
                  "The pin no longer exists. Disconnect it");
}

Result<void> AnimationGraphCompilation::CheckInputValue(uint32 index, Input& input) noexcept {
    const Pin& pin = PinsOf(index)[input.pin];
    const AnimationValueType type = ToAnimationValueType(pin.type.type);
    // 재경유 끝에 남은 값, 핀에 적은 값, 서술의 기본값 순서다.
    Span<const uint8> record = input.rerouteValue;
    if (record.IsEmpty()) {
        for (const nodegraph::PinValueEntry& entry : nodes_[index].graph->inputDefaults) {
            if (entry.pin == pin.name) {
                record = entry.value.bytes.View();
            }
        }
    }

    AnimationGraphValue value;
    if (!record.IsEmpty()) {
        auto read = ReadAnimationGraphValue(type, record, names_, allocator_);
        if (!read) {
            return ReportUnless(read.Error(), Code::InvalidPinValue, index, pin.name,
                                "The value of the pin cannot be read");
        }

        value = read.Value();
        auto tooLong = IsNameTooLong(value.name);
        if (!tooLong) {
            return Result<void>::Failure(tooLong.Error());
        }

        if (tooLong.Value()) {
            return ReportFormat(Code::InvalidPinValue, index, pin.name,
                                "The name is longer than {} bytes", AnimationMaxNameBytes);
        }
    } else {
        // Name 핀의 기본값은 늘 빈 이름이다.
        const AnimationValueSlot& slot = pin.type.defaultValue;
        value.boolValue = type == AnimationValueType::Bool && slot.AsBool();
        value.intValue = type == AnimationValueType::Int ? slot.AsInt() : 0;
        const uint32 components = AnimationValueComponentCount(type);
        value.x = components > 0 ? slot.Component(0) : 0.0f;
        value.y = components > 1 ? slot.Component(1) : 0.0f;
        value.z = components > 2 ? slot.Component(2) : 0.0f;
    }

    auto added = AddValue(type, value);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    input.value = added.Value();
    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::CheckParameter(uint32 index) noexcept {
    Node& node = nodes_[index];
    auto text = ReadAnimationNodeName(*node.graph, *node.type, allocator_);
    if (!text) {
        return ReportUnless(text.Error(), Code::InvalidProperties, index, Name(),
                            "The name of the parameter cannot be read");
    }

    if (text.Value().IsEmpty()) {
        return Report(Code::UnknownParameter, index, Name(), "No parameter is selected");
    }

    auto name = names_.TryIntern(text.Value());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    const uint32* parameter = parameters_.Find(name.Value());
    if (parameter == nullptr) {
        return ReportFormat(Code::UnknownParameter, index, Name(),
                            "The graph has no parameter named '{}'", text.Value());
    }

    if (ToAnimationPinType(input_.parameters[*parameter].type) != PinsOf(index)[0].type.type) {
        return ReportFormat(Code::ParameterTypeMismatch, index, Name(),
                            "The parameter '{}' has another type", text.Value());
    }

    node.parameter = *parameter;
    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::CheckConstant(uint32 index) noexcept {
    const AnimationValueType type = ToAnimationValueType(PinsOf(index)[0].type.type);
    auto value = ReadAnimationGraphValue(type, PropertiesOf(index), names_, allocator_);
    if (!value) {
        return ReportUnless(value.Error(), Code::InvalidProperties, index, Name(),
                            "The constant cannot be read");
    }

    auto tooLong = IsNameTooLong(value.Value().name);
    if (!tooLong) {
        return Result<void>::Failure(tooLong.Error());
    }

    if (tooLong.Value()) {
        return ReportFormat(Code::InvalidProperties, index, Name(),
                            "The name is longer than {} bytes", AnimationMaxNameBytes);
    }

    auto added = AddValue(type, value.Value());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    nodes_[index].constant = added.Value();
    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::CheckReferences(uint32 index, bool& resolved) noexcept {
    resolved = false;
    Node& node = nodes_[index];
    Array<AnimationReference> references(allocator_);
    AnimationReferenceSink sink(references);
    if (node.type->collectReferences != nullptr) {
        auto properties = OpenAnimationNodeProperties(*node.type, PropertiesOf(index), allocator_);
        const Result<void> collected = properties
                                           ? node.type->collectReferences(properties.Value(), sink)
                                           : Result<void>::Failure(properties.Error());
        if (!collected) {
            return ReportUnless(collected.Error(), Code::InvalidProperties, index, Name(),
                                "The assets of the node cannot be read");
        }
    }

    if (sink.HasEmpty()) {
        return Report(Code::UnresolvedAsset, index, Name(), "No asset is selected");
    }

    bool mixesSpaces = false;
    bool missing = false;
    for (const AnimationReference& reference : references) {
        uint32 asset = 0;
        while (asset < references_.Size() && !(references_[asset] == reference)) {
            ++asset;
        }

        if (asset == references_.Size()) {
            missing = true;
            if (auto reported =
                    ReportFormat(Code::UnresolvedAsset, index, Name(),
                                 "The asset {} is missing or has the wrong type", reference.asset);
                !reported) {
                return reported;
            }

            continue;
        }

        if (reference.kind == AnimationReferenceKind::Curve) {
            continue;
        }

        mixesSpaces = mixesSpaces || (node.asset != None && input_.assets[node.asset].space !=
                                                                input_.assets[asset].space);
        node.asset = asset;
        if (!input_.assets[asset].sameSkeleton) {
            if (auto reported = ReportFormat(Code::SkeletonMismatch, index, Name(),
                                             "The asset {} uses another skeleton than the graph",
                                             reference.asset);
                !reported) {
                return reported;
            }
        }
    }

    if (missing) {
        return Result<void>::Success();
    }

    resolved = true;
    if (node.type->kind == AnimationNodeKind::Pose &&
        node.type->poseRule == AnimationPoseRule::Asset) {
        if (node.asset == None) {
            return Report(Code::InvalidProperties, index, Name(),
                          "The node must use at least one clip or blend");
        }

        if (mixesSpaces) {
            return Report(Code::AdditiveMismatch, index, Name(),
                          "The node mixes assets of different additive types");
        }
    }

    const bool takesAxes =
        node.type->key == AnimationBlendNodeKey || node.type->key == AnimationBlendSampleNodeKey;
    if (!takesAxes || node.asset == None || input_.assets[node.asset].axisCount != 1) {
        return Result<void>::Success();
    }

    for (const Input& input : InputsOf(index)) {
        const Pin& pin = PinsOf(index)[input.pin];
        if (pin.type.key == "Y" && input.source != None) {
            return Report(Code::BlendAxisUnused, index, pin.name,
                          "The blend has one axis, so this input has no effect",
                          nodegraph::GraphDiagnosticSeverity::Warning);
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::CheckRequestName(uint32 index, bool& named) noexcept {
    named = false;
    auto reader = OpenAnimationNodeProperties(*nodes_[index].type, PropertiesOf(index), allocator_);
    if (!reader) {
        return ReportUnless(reader.Error(), Code::InvalidProperties, index, Name(),
                            "The name of the transition request cannot be read");
    }

    auto text = reader.Value().ReadText("name");
    if (!text) {
        return ReportUnless(text.Error(), Code::InvalidProperties, index, Name(),
                            "The name of the transition request cannot be read");
    }

    named = !text.Value().IsEmpty();
    return named ? Result<void>::Success()
                 : Report(Code::EmptyName, index, Name(), "The transition request has no name");
}

Result<void> AnimationGraphCompilation::CheckSync(uint32 index, bool& isValid) noexcept {
    const AnimationNodeType& type = *nodes_[index].type;
    auto reader = OpenAnimationNodeProperties(type, PropertiesOf(index), allocator_);
    if (!reader) {
        return ReportUnless(reader.Error(), Code::InvalidProperties, index, Name(),
                            "The sync properties cannot be read");
    }

    // 읽지 못하거나 범위 밖인 값은 CheckSettings가 알린다.
    bool usesName = type.key == AnimationSyncNodeKey;
    if (!usesName) {
        const auto method = reader.Value().ReadInteger("syncMethod", 0);
        usesName = method && method.Value() == static_cast<int64>(AnimationSyncMethod::Group);
    }

    const auto group = reader.Value().ReadText("syncGroup");
    if (usesName && group && NameTextEquals(group.Value(), StringView())) {
        isValid = false;
        return Report(Code::EmptyName, index, Name(), "The sync group has no name");
    }

    const auto role = reader.Value().ReadInteger("syncRole", 0);
    if (IsSampleKey(type.key) && role && role.Value() >= 0 &&
        role.Value() < AnimationSyncRoleCount &&
        !CanSampleTakeSyncRole(static_cast<AnimationSyncRole>(role.Value()))) {
        isValid = false;
        return Report(Code::InvalidProperties, index, Name(),
                      "A sample cannot follow a sync group. Use a role that leads");
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::CheckSlot(uint32 index, bool& named) noexcept {
    named = false;
    const Node& node = nodes_[index];
    auto text = ReadAnimationSlotName(*node.graph, *node.type, allocator_);
    if (!text) {
        return ReportUnless(text.Error(), Code::InvalidProperties, index, Name(),
                            "The name of the slot cannot be read");
    }

    auto name = names_.TryIntern(text.Value());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (name.Value().IsNone()) {
        return Report(Code::EmptySlotName, index, Name(), "No slot is selected");
    }

    named = true;
    // 상태마다 같은 슬롯을 두는 것은 흔하다. 함께 보이는 일이 드물어 한 그래프 안에서만 알린다.
    auto added = slots_.FindOrAdd(SlotKey{name.Value(), node.scope}, uint32(index));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return *added.Value().value == index
               ? Result<void>::Success()
               : Report(Code::DuplicateSlot, index, Name(),
                        "Another node shows the same slot. Both show the same compositions",
                        nodegraph::GraphDiagnosticSeverity::Warning);
}

// 로드할 때와 같은 함수로 설정을 읽어 본다. 여기서 보면 어느 노드인지 알릴 수 있다.
Result<void> AnimationGraphCompilation::CheckSettings(uint32 index) noexcept {
    const AnimationNodeType& type = *nodes_[index].type;
    FrameArena arena(allocator_, FrameArenaConfig{FrameArenaConfig::MinBlockBytes, 0});
    auto settings = arena.TryAllocate(type.settingsSize, type.settingsAlign);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    auto properties = OpenAnimationNodeProperties(type, PropertiesOf(index), allocator_);
    if (!properties) {
        return Result<void>::Failure(properties.Error());
    }

    AnimationSettingsReader reader(properties.Value(), references_.View(), names_, arena);
    if (auto read = type.readSettings(reader, settings.Value()); !read) {
        if (reader.NameError() != ErrorCode::None) {
            return Result<void>::Failure(reader.NameError());
        }

        return ReportUnless(read.Error(), Code::InvalidProperties, index, Name(),
                            "The node properties are not valid");
    }

    nodes_[index].playsToTheEnd = type.pose.countsForRemainingTime != nullptr &&
                                  type.pose.countsForRemainingTime(settings.Value());
    return Result<void>::Success();
}

// 자세 하나는 한 곳에서만 쓴다. 여러 곳에서 쓰면 갱신이 여러 번 돈다. 숨은 입력은 세지 않는다.
Result<void> AnimationGraphCompilation::CheckPoseUses() noexcept {
    for (const uint32 index : reached_) {
        const Node& node = nodes_[index];
        if (node.poseUses <= 1 || node.type->kind == AnimationNodeKind::SavePose) {
            continue;
        }

        Name pin;
        for (const Pin& each : PinsOf(index)) {
            pin = !each.type.input && each.type.type == AnimationPinType::Pose ? each.name : pin;
        }

        if (auto reported = Report(Code::PoseOutputShared, index, pin,
                                   "The pose is used more than once. Save the pose and use it "
                                   "from there");
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::CheckPoseSpaces() noexcept {
    Array<AnimationPoseSpace> spaces(allocator_);
    for (usize at = poseOrder_.Size(); at-- > 0;) {
        const uint32 index = poseOrder_[at];
        Node& node = nodes_[index];
        if (node.type->kind == AnimationNodeKind::TransitionSource ||
            node.type->kind == AnimationNodeKind::TransitionTarget) {
            auto space = StateSpaceOf(index);
            if (!space) {
                return Result<void>::Failure(space.Error());
            }

            node.space = space.Value();
            continue;
        }

        spaces.Clear();
        bool known = true;
        for (const Input& input : InputsOf(index)) {
            if (!IsPoseInput(index, input)) {
                continue;
            }

            const Optional<AnimationPoseSpace>& space = nodes_[input.source].space;
            if (!space) {
                known = false;
                continue;
            }

            if (auto pushed = spaces.TryPushBack(*space); !pushed) {
                return pushed;
            }
        }

        // 아래에서 이미 알린 오류를 위에서 되풀이하지 않는다.
        if (!known) {
            continue;
        }

        const AnimationPoseRule rule = AnimationNodePoseRule(*node.type);
        node.space = ResolveAnimationPoseSpace(
            rule, spaces.View(),
            node.asset == None ? AnimationPoseSpace::Pose : input_.assets[node.asset].space);
        if (node.space) {
            continue;
        }

        if (auto reported = Report(Code::AdditiveMismatch, index, Name(), PoseSpaceMessage(rule));
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<Optional<AnimationPoseSpace>>
AnimationGraphCompilation::StateSpaceOf(uint32 index) noexcept {
    using Found = Result<Optional<AnimationPoseSpace>>;
    Machine& machine = machines_[EnclosingMachineOf(index)];
    if (machine.spaceFound) {
        return Found::Success(machine.stateSpace);
    }

    machine.spaceFound = true;
    Array<AnimationPoseSpace> spaces(allocator_);
    for (const Input& input : InputsOf(machine.node).Left(machine.stateInputs)) {
        // OrderPoses가 상태를 전이 그래프보다 뒤에 놓아 이미 정해졌다. 비어 있으면 아래에서 알렸다.
        const Optional<AnimationPoseSpace>& space = nodes_[input.source].space;
        if (!space) {
            return Found::Success(machine.stateSpace);
        }

        if (auto pushed = spaces.TryPushBack(*space); !pushed) {
            return Found::Failure(pushed.Error());
        }
    }

    machine.stateSpace = ResolveAnimationPoseSpace(AnimationPoseRule::SameAsInputs, spaces.View());
    if (!machine.stateSpace) {
        // 전이 그래프의 종류를 알 수 없어 상태 기계 노드의 확인까지 가지 못한다.
        if (auto reported = Report(Code::AdditiveMismatch, machine.node, Name(),
                                   PoseSpaceMessage(AnimationPoseRule::SameAsInputs));
            !reported) {
            return Found::Failure(reported.Error());
        }
    }

    return Found::Success(machine.stateSpace);
}

Result<uint32> AnimationGraphCompilation::AddValue(AnimationValueType type,
                                                   const AnimationGraphValue& value) noexcept {
    const auto index = static_cast<uint32>(values_.Size());
    auto pushed = values_.TryPushBack(Value{type, value});
    return pushed ? Result<uint32>::Success(index) : Result<uint32>::Failure(pushed.Error());
}

Result<bool> AnimationGraphCompilation::IsNameTooLong(Name name) const noexcept {
    if (name.IsNone()) {
        return Result<bool>::Success(false);
    }

    auto text = names_.Acquire(name);
    return text ? Result<bool>::Success(text.Value().View().ByteCount() > AnimationMaxNameBytes)
                : Result<bool>::Failure(text.Error());
}

} // namespace rocks
