#include "Nodes/BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationReferenceSink.h>
#include <Base/Checked.h>
#include <Core/Assert.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Serialization/Record.h>

namespace rocks {

namespace {

// 도구가 문서 노드로 등록할 때 쓸 수 없는 접두다(nodegraph::CommonNodeTypePrefix).
constexpr StringView ReservedNodePrefix = "Graph.";

bool IsNodeKeyValid(StringView key) noexcept {
    if (key.IsEmpty() || key.ByteCount() > AnimationNodeRegistry::MaxKeyBytes ||
        NameTextEquals(key, StringView())) {
        return false;
    }

    for (usize index = 0; index < key.ByteCount(); ++index) {
        const char c = key.Data()[index];
        const bool allowed = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                             (c >= '0' && c <= '9') || c == '_' || c == '.';
        if (!allowed) {
            return false;
        }
    }

    return key.ByteCount() < ReservedNodePrefix.ByteCount() ||
           !EqualsIgnoringAsciiCase(StringView(key.Data(), ReservedNodePrefix.ByteCount()),
                                    ReservedNodePrefix);
}

bool IsPinValid(const AnimationNodePin& pin) noexcept {
    if (NameTextEquals(pin.key, StringView()) ||
        static_cast<uint32>(pin.type) >= AnimationPinTypeCount) {
        return false;
    }

    // 문서에 적을 수 없는 이름의 기본값은 빈 이름뿐이다. pool이 없어 다른 이름을 정할 수 없다.
    const bool needsDefault =
        pin.input && IsAnimationValuePin(pin.type) && pin.type != AnimationPinType::Name;
    if (!needsDefault) {
        return pin.defaultValue == AnimationValueSlot();
    }

    AnimationValueSlot value = pin.defaultValue;
    return !SanitizeAnimationValue(ToAnimationValueType(pin.type), value);
}

struct PinCounts {
    uint32 valueInputs = 0;
    uint32 valueOutputs = 0;
    uint32 poseInputs = 0;
    uint32 poseOutputs = 0;
    uint32 structuralInputs = 0;
    uint32 structuralOutputs = 0;
};

PinCounts CountPins(Span<const AnimationNodePin> pins) noexcept {
    PinCounts counts;
    for (const AnimationNodePin& pin : pins) {
        if (pin.type == AnimationPinType::Pose) {
            ++(pin.input ? counts.poseInputs : counts.poseOutputs);
        } else if (IsAnimationStructuralPin(pin.type)) {
            ++(pin.input ? counts.structuralInputs : counts.structuralOutputs);
        } else {
            ++(pin.input ? counts.valueInputs : counts.valueOutputs);
        }
    }

    return counts;
}

// 구조 핀만 있고 수가 맞는지다.
bool HasOnlyStructuralPins(const PinCounts& pins, uint32 inputs, uint32 outputs) noexcept {
    return pins.valueInputs == 0 && pins.valueOutputs == 0 && pins.poseInputs == 0 &&
           pins.poseOutputs == 0 && pins.structuralInputs == inputs &&
           pins.structuralOutputs == outputs;
}

// 종류마다 가질 수 있는 핀이다. fixedOnly면 속성에서 핀이 더 나올 수 있어 모자란 것은 보지 않는다.
bool IsPinSetValid(AnimationNodeKind kind, const PinCounts& pins, bool fixedOnly) noexcept {
    const bool isStructural = pins.structuralInputs != 0 || pins.structuralOutputs != 0;
    if (HasAnimationPoseFunctions(kind) && isStructural) {
        return false;
    }

    switch (kind) {
    case AnimationNodeKind::Parameter:
    case AnimationNodeKind::Constant:
        return pins.valueInputs == 0 && pins.valueOutputs == 1 && pins.poseInputs == 0 &&
               pins.poseOutputs == 0 && !isStructural;
    case AnimationNodeKind::Value:
        return (pins.valueOutputs > 0 || fixedOnly) && pins.poseInputs == 0 &&
               pins.poseOutputs == 0 && !isStructural;
    case AnimationNodeKind::Pose:
        return pins.valueOutputs == 0 &&
               (pins.poseOutputs == 1 || (fixedOnly && pins.poseOutputs == 0));
    case AnimationNodeKind::SavePose:
    case AnimationNodeKind::Output:
        return pins.valueInputs == 0 && pins.valueOutputs == 0 && pins.poseInputs == 1 &&
               pins.poseOutputs == 0 && !isStructural;
    case AnimationNodeKind::UsePose:
    case AnimationNodeKind::InputPose:
        return pins.valueInputs == 0 && pins.valueOutputs == 0 && pins.poseInputs == 0 &&
               pins.poseOutputs == 1 && !isStructural;
    case AnimationNodeKind::CallGraph:
        return pins.valueOutputs == 0 && pins.poseOutputs == 1 && !isStructural;
    case AnimationNodeKind::StateMachine:
    case AnimationNodeKind::TransitionSource:
    case AnimationNodeKind::TransitionTarget:
        return pins.valueInputs == 0 && pins.valueOutputs == 0 && pins.poseInputs == 0 &&
               pins.poseOutputs == 1 && !isStructural;
    case AnimationNodeKind::State:
    case AnimationNodeKind::StateJunction:
    case AnimationNodeKind::StateAlias:
    case AnimationNodeKind::StateTransition:
        return HasOnlyStructuralPins(pins, 1, 1);
    case AnimationNodeKind::StateEntry:
        return HasOnlyStructuralPins(pins, 0, 1);
    case AnimationNodeKind::ConditionOutput:
        return pins.valueInputs == 1 && pins.valueOutputs == 0 && pins.poseInputs == 0 &&
               pins.poseOutputs == 0 && !isStructural;
    }

    return false;
}

bool IsNodeDataValid(uint32 size, uint32 align) noexcept {
    return size <= AnimationNodeRegistry::MaxNodeDataBytes && IsPowerOfTwo(align) &&
           align <= AnimationNodeRegistry::MaxNodeDataAlign;
}

// 크기가 있으면 짝이 되는 함수가 모두 있고, 없으면 모두 없다. pose를 만들지 않는 노드는 아무것도
// 없다.
bool IsPoseValid(AnimationNodeKind kind, const AnimationPoseFunctions& pose) noexcept {
    const bool isPose = HasAnimationPoseFunctions(kind);
    const bool hasShared = pose.sharedSize != 0;
    const bool hasState = pose.stateSize != 0;
    return IsNodeDataValid(pose.sharedSize, pose.sharedAlign) &&
           IsNodeDataValid(pose.stateSize, pose.stateAlign) && (isPose || !hasShared) &&
           (isPose || !hasState) && hasShared == (pose.bind != nullptr) &&
           hasShared == (pose.unbind != nullptr) && hasState == (pose.create != nullptr) &&
           hasState == (pose.destroy != nullptr) && hasState == (pose.reset != nullptr) &&
           isPose == (pose.update != nullptr) && isPose == (pose.evaluate != nullptr) &&
           (hasState || pose.requestInertialBlend == nullptr) &&
           (isPose || pose.makesInertialRequests == nullptr) &&
           (isPose || pose.countsForRemainingTime == nullptr) &&
           (hasState || pose.describe == nullptr) &&
           (pose.describe == nullptr) == (pose.debugKey == nullptr);
}

// 노드의 함수가 설정을 읽는다면 종류가 그 설정을 만들어야 한다.
bool HasPoseSettings(const AnimationNodeType& type) noexcept {
    return type.pose.settingsSize == 0 ||
           (HasAnimationPoseFunctions(type.kind) && type.pose.settingsSize == type.settingsSize &&
            type.pose.settingsAlign == type.settingsAlign);
}

bool IsValueStateValid(const AnimationNodeType& type) noexcept {
    return IsNodeDataValid(type.valueStateSize, type.valueStateAlign) &&
           (type.valueStateSize == 0 || (type.kind == AnimationNodeKind::Value &&
                                         type.placement == AnimationNodePlacement::PoseInputs));
}

// 칸이 모두 채워졌고 속성에 있는지다. 필드의 타입은 읽을 때 본다.
bool AreAssetFieldsValid(const AnimationNodeType& type) noexcept {
    for (const AnimationNodeAssetField& field : type.assetFields) {
        if (type.properties == nullptr || field.assetType == nullptr || field.read == nullptr) {
            return false;
        }

        bool exists = false;
        for (const FieldSchema& each : type.properties().fields) {
            exists = exists || StringView(each.name.Data(), each.name.Size()) == field.field;
        }

        if (!exists) {
            return false;
        }

        for (const AnimationNodeAssetField& other : type.assetFields) {
            if (other.assetType != nullptr && other.assetType() == field.assetType() &&
                other.read != field.read) {
                return false;
            }
        }
    }

    return true;
}

bool IsNodeTypeValid(const AnimationNodeType& type) noexcept {
    const bool hasProperties = type.properties != nullptr;
    const bool hasSettings = type.settingsSize != 0;
    if (!IsNodeKeyValid(type.key) || type.version == 0 ||
        (type.version > 1 && type.migrate == nullptr) || type.displayName.IsEmpty()) {
        return false;
    }

    if (!hasProperties && (type.describePins != nullptr || type.collectReferences != nullptr ||
                           type.readSettings != nullptr)) {
        return false;
    }

    if (hasSettings != (type.readSettings != nullptr) ||
        !IsNodeDataValid(type.settingsSize, type.settingsAlign) ||
        !IsPoseValid(type.kind, type.pose) || !HasPoseSettings(type) || !IsValueStateValid(type)) {
        return false;
    }

    if (!AreAssetFieldsValid(type) ||
        ((type.usesInputs || type.needsEveryBone || type.readsCurves) &&
         type.kind != AnimationNodeKind::Pose)) {
        return false;
    }

    // 자세의 규칙은 자세를 만드는 노드만 정한다. 에셋을 따르려면 어느 에셋인지 알려야 한다.
    const bool followsAsset = type.poseRule == AnimationPoseRule::Asset;
    if ((type.kind != AnimationNodeKind::Pose && type.poseRule != AnimationPoseRule::Pose) ||
        (followsAsset && type.collectReferences == nullptr)) {
        return false;
    }

    return (type.kind == AnimationNodeKind::Value) == (type.evaluate != nullptr);
}

} // namespace

Result<void> AnimationNodePinList::Add(const AnimationNodePin& pin) noexcept {
    if (!IsPinValid(pin)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const AnimationNodePin& existing : pins_) {
        if (NameTextEquals(existing.key, pin.key)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (pins_.Size() >= MaxPins) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return pins_.TryPushBack(pin);
}

Result<StringView> AnimationNodePinList::JoinText(StringView first, StringView second) noexcept {
    using Joined = Result<StringView>;
    Array<char> text(texts_.GetAllocator());
    if (auto added = text.TryAppend(Span<const char>(first.Data(), first.ByteCount())); !added) {
        return Joined::Failure(added.Error());
    }

    if (auto added = text.TryAppend(Span<const char>(second.Data(), second.ByteCount())); !added) {
        return Joined::Failure(added.Error());
    }

    if (auto added = texts_.TryPushBack(Move(text)); !added) {
        return Joined::Failure(added.Error());
    }

    const Array<char>& kept = texts_[texts_.Size() - 1];
    return Joined::Success(StringView(kept.Data(), kept.Size()));
}

Result<uint64> AnimationNodeRegistry::Register(const AnimationNodeType& type,
                                               ModuleLease lease) noexcept {
    if (type.kind != AnimationNodeKind::Value && type.kind != AnimationNodeKind::Pose) {
        return Result<uint64>::Failure(ErrorCode::Unsupported);
    }

    return Add(type, Move(lease));
}

Result<uint64> AnimationNodeRegistry::Add(const AnimationNodeType& type,
                                          ModuleLease lease) noexcept {
    if (!IsNodeTypeValid(type)) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    // 에셋 하나의 실행 자료는 하나다. 노드마다 다르게 읽을 수 없다.
    for (const AnimationNodeAssetField& field : type.assetFields) {
        const AnimationNodeAssetField* const existing = FindAssetField(field.assetType());
        if (existing != nullptr && existing->read != field.read) {
            return Result<uint64>::Failure(ErrorCode::InvalidArgument);
        }
    }

    AnimationNodePinList pins(nodes_.GetAllocator());
    for (const AnimationNodePin& pin : type.pins) {
        if (auto added = pins.Add(pin); !added) {
            return Result<uint64>::Failure(added.Error());
        }
    }

    if (!IsPinSetValid(type.kind, CountPins(type.pins), type.describePins != nullptr)) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    for (const RegisteredAnimationNode& node : nodes_) {
        if (NameTextEquals(node.type.key, type.key)) {
            return Result<uint64>::Failure(ErrorCode::AlreadyExists);
        }
    }

    RegisteredAnimationNode entry;
    entry.id = nextId_;
    entry.type = type;
    entry.lease = Move(lease);
    if (auto added = nodes_.TryPushBack(Move(entry)); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    ++revision_;
    return Result<uint64>::Success(nextId_++);
}

Result<void> AnimationNodeRegistry::Unregister(uint64 id) noexcept {
    for (usize index = 0; index < nodes_.Size(); ++index) {
        if (nodes_[index].id != id) {
            continue;
        }

        // 모듈을 놓는 콜백이 표를 다시 볼 수 있어 표에서 먼저 뺀다.
        ModuleLease lease = Move(nodes_[index].lease);
        if (auto removed = nodes_.TryRemoveAt(index); !removed) {
            return removed;
        }

        ++revision_;
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

const AnimationNodeAssetField*
AnimationNodeRegistry::FindAssetField(TypeId assetType) const noexcept {
    for (const RegisteredAnimationNode& node : nodes_) {
        for (const AnimationNodeAssetField& field : node.type.assetFields) {
            if (field.assetType() == assetType) {
                return &field;
            }
        }
    }

    return nullptr;
}

const RegisteredAnimationNode* AnimationNodeRegistry::Find(StringView key) const noexcept {
    for (const RegisteredAnimationNode& node : nodes_) {
        if (node.type.key == key) {
            return &node;
        }
    }

    return nullptr;
}

Result<void> RegisterBuiltInAnimationNodes(AnimationNodeRegistry& registry) noexcept {
    const Span<const AnimationNodeType> groups[] = {
        animation_nodes::GraphNodes(),      animation_nodes::PlaybackNodes(),
        animation_nodes::RandomPlayNodes(), animation_nodes::SampleNodes(),
        animation_nodes::MixNodes(),        animation_nodes::SelectNodes(),
        animation_nodes::LayeredNodes(),    animation_nodes::SlotNodes(),
        animation_nodes::SyncNodes(),       animation_nodes::InertializeNodes(),
        animation_nodes::AdditiveNodes(),   animation_nodes::CurveNodes(),
        animation_nodes::FollowNodes(),     animation_nodes::ArithmeticNodes(),
        animation_nodes::LogicNodes(),      animation_nodes::ConversionNodes(),
        animation_nodes::VectorNodes(),     animation_nodes::StateMachineNodes(),
        animation_nodes::StateValueNodes(), animation_nodes::TransitionNodes(),
        animation_nodes::SyncValueNodes(),  animation_nodes::CallNodes(),
    };

    if (registry.Find(groups[0][0].key) != nullptr) {
        return Result<void>::Success();
    }

    const usize first = registry.nodes_.Size();
    for (const Span<const AnimationNodeType>& group : groups) {
        for (const AnimationNodeType& type : group) {
            auto added = registry.Add(type, ModuleLease());
            if (added) {
                continue;
            }

            while (registry.nodes_.Size() > first) {
                (void)registry.nodes_.TryPopBack();
            }

            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

AnimationNodeRegistry& EngineAnimationNodes() noexcept {
    // 모듈의 시작 함수보다 먼저 쓰일 수 있어 함수 안 정적 객체로 둔다.
    struct SharedNodes {
        SharedNodes() noexcept : registry(allocator) {
            ROCKS_ASSERT(static_cast<bool>(RegisterBuiltInAnimationNodes(registry)));
        }

        SystemAllocator allocator;
        AnimationNodeRegistry registry;
    };

    static SharedNodes shared;
    return shared.registry;
}

Result<nodegraph::NodePropertyReader> OpenAnimationNodeProperties(const AnimationNodeType& type,
                                                                  Span<const uint8> bytes,
                                                                  Allocator& allocator) noexcept {
    const TypeSchema& schema = type.properties();
    if (!bytes.IsEmpty()) {
        auto header = ReadRecordHeader(bytes);
        if (!header) {
            return Result<nodegraph::NodePropertyReader>::Failure(header.Error());
        }

        if (header.Value().schema == schema.id && header.Value().schemaVersion != schema.version) {
            return Result<nodegraph::NodePropertyReader>::Failure(ErrorCode::Unsupported);
        }
    }

    return nodegraph::NodePropertyReader::Open(allocator, bytes, schema);
}

Result<void> CollectAnimationNodeReferences(const AnimationNodeType& type,
                                            nodegraph::NodePropertyReader& properties,
                                            AnimationReferenceSink& references) noexcept {
    if (type.collectReferences != nullptr) {
        if (auto collected = type.collectReferences(properties, references); !collected) {
            return collected;
        }
    }

    for (const AnimationNodeAssetField& field : type.assetFields) {
        auto asset = properties.ReadGuid(field.field, Guid{});
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        if (auto added = references.Add(AnimationReferenceKind::NodeAsset, asset.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectAnimationNodePins(const AnimationNodeType& type,
                                      Span<const uint8> propertyBytes, Allocator& allocator,
                                      AnimationNodePinList& pins) noexcept {
    pins.Clear();
    for (const AnimationNodePin& pin : type.pins) {
        if (auto added = pins.Add(pin); !added) {
            return added;
        }
    }

    if (type.describePins == nullptr) {
        return Result<void>::Success();
    }

    auto properties = OpenAnimationNodeProperties(type, propertyBytes, allocator);
    if (!properties) {
        return Result<void>::Failure(properties.Error());
    }

    if (auto described = type.describePins(properties.Value(), pins); !described) {
        return described;
    }

    return IsPinSetValid(type.kind, CountPins(pins.View()), false)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
