#include "Nodes/BuiltInRigNodes.h"

#include <Base/Checked.h>
#include <Base/NumericLimits.h>
#include <ControlRig/RigComponentPath.h>
#include <ControlRig/RigNodeRegistry.h>
#include <Core/Assert.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Serialization/Record.h>

namespace rocks {

namespace {

// 도구가 문서 노드로 등록할 때 쓸 수 없는 접두다(nodegraph::CommonNodeTypePrefix).
constexpr StringView ReservedNodePrefix = "Graph.";

bool IsNodeKeyValid(StringView key) noexcept {
    if (key.IsEmpty() || key.ByteCount() > RigNodeRegistry::MaxKeyBytes ||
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

// 기본값을 읽을 수 있는지다. 이름은 언제나 읽을 수 있으므로 빈 이름 하나로 대신한다. 쓰지 않는 수는
// 0이어야 한다.
bool IsPinDefaultValid(const RigNodePin& pin) noexcept {
    const RigPinDefault& value = pin.defaultValue;
    const bool usesName = pin.kind == RigPinKind::Value && !pin.isArray &&
                          (pin.type == RigValueType::Name || pin.type == RigValueType::Element);
    if (!usesName && !value.name.IsEmpty()) {
        return false;
    }

    const bool hasValue = pin.kind == RigPinKind::Value && !pin.isArray;
    const uint32 used = hasValue ? RigValueLayoutOf(pin.type).numberCount : 0;
    for (uint32 index = used; index < RigPinDefault::MaxNumbers; ++index) {
        // Any와 배열과 실행 핀은 기본값을 적지 않는다.
        if (value.numbers[index] != 0.0) {
            return false;
        }
    }

    if (!hasValue) {
        return true;
    }

    alignas(MaxRigValueAlignment) uint8 storage[MaxRigValueSize];
    const Name name;
    return ReadRigValue(pin.type, Span<const double>(value.numbers, used),
                        Span<const Name>(&name, 1), storage);
}

bool IsPinKeyValid(StringView key) noexcept {
    for (usize index = 0; index < key.ByteCount(); ++index) {
        if (key.Data()[index] == '.') {
            return false;
        }
    }

    return !NameTextEquals(key, StringView());
}

// 열거형의 핀은 열거형을 알려 주고, 입력의 기본값은 그 열거형에 있는 값이다.
bool IsPinEnumValid(const RigNodePin& pin) noexcept {
    if (pin.kind != RigPinKind::Value || pin.type != RigValueType::Enum) {
        return pin.enumType == nullptr;
    }

    if (pin.enumType == nullptr) {
        return false;
    }

    bool isDefaultFound = pin.isArray || pin.direction == RigPinDirection::Output;
    for (const EnumeratorSchema& item : pin.enumType().values) {
        // 핀의 값은 int32다.
        if (item.value < NumericLimits<int32>::Min() || item.value > NumericLimits<int32>::Max()) {
            return false;
        }

        isDefaultFound =
            isDefaultFound || static_cast<double>(item.value) == pin.defaultValue.numbers[0];
    }

    return isDefaultFound;
}

// 문서에 보이는 핀의 수다.
usize DocumentPinCount(const RigNodePin& pin) noexcept {
    const bool hasComponents = pin.kind == RigPinKind::Value && !pin.isArray;
    const usize count = 1 + (hasComponents ? RigComponentPaths(pin.type).Size() : 0);
    return pin.direction == RigPinDirection::InOut ? count * 2 : count;
}

bool IsPinValid(const RigNodePin& pin) noexcept {
    return IsPinKeyValid(pin.key) && static_cast<uint32>(pin.type) < RigValueTypeCount &&
           pin.kind <= RigPinKind::Any && pin.direction <= RigPinDirection::InOut &&
           (pin.kind != RigPinKind::Execution ||
            (!pin.isArray && pin.direction != RigPinDirection::InOut)) &&
           (!pin.startsAtOne || (pin.kind == RigPinKind::Any && !pin.isArray &&
                                 pin.direction == RigPinDirection::Input)) &&
           IsPinDefaultValid(pin) && IsPinEnumValid(pin);
}

// 종류마다 가질 수 있는 핀이다. isFixedOnly면 속성에서 핀이 더 나올 수 있어 모자란 것은 보지
// 않는다.
bool IsPinSetValid(const RigNodeType& type, Span<const RigNodePin> pins,
                   bool isFixedOnly) noexcept {
    uint32 executeInputs = 0;
    uint32 executeOutputs = 0;
    uint32 valueOutputs = 0;
    bool hasInOut = false;
    bool hasAny = false;
    for (const RigNodePin& pin : pins) {
        const bool isInput = pin.direction == RigPinDirection::Input;
        if (pin.kind == RigPinKind::Execution) {
            ++(isInput ? executeInputs : executeOutputs);
            continue;
        }

        valueOutputs += isInput ? 0 : 1;
        hasInOut = hasInOut || pin.direction == RigPinDirection::InOut;
        hasAny = hasAny || pin.kind == RigPinKind::Any;
    }

    if (hasAny && type.anyTypes.IsEmpty()) {
        return false;
    }

    // 결과를 내는 노드를 빼면 그것을 읽는 노드의 값이 달라진다.
    if (type.isDebug && valueOutputs != 0) {
        return false;
    }

    if (!isFixedOnly && !hasAny && !type.anyTypes.IsEmpty()) {
        return false;
    }

    if (type.kind == RigNodeKind::Execution) {
        return executeInputs <= 1 && executeOutputs <= 1 &&
               (isFixedOnly || executeInputs + executeOutputs == 2);
    }

    // 값 노드는 여러 곳에서 결과를 함께 쓰므로 받은 값을 고치지 않는다.
    return executeInputs == 0 && executeOutputs == 0 && !hasInOut &&
           (valueOutputs != 0 || isFixedOnly);
}

bool IsNodeDataValid(uint32 size, uint32 alignment) noexcept {
    return size <= RigNodeRegistry::MaxNodeDataBytes && IsPowerOfTwo(alignment) &&
           alignment <= MaxRigValueAlignment;
}

bool AreAnyTypesValid(Span<const RigValueType> types) noexcept {
    for (usize index = 0; index < types.Size(); ++index) {
        if (static_cast<uint32>(types[index]) >= RigValueTypeCount) {
            return false;
        }

        for (usize other = 0; other < index; ++other) {
            if (types[other] == types[index]) {
                return false;
            }
        }
    }

    return true;
}

bool IsNodeTypeValid(const RigNodeType& type) noexcept {
    const bool hasProperties = type.properties != nullptr;
    const bool hasSettings = type.settingsSize != 0;
    const bool isPure = type.kind == RigNodeKind::Pure;
    return type.kind <= RigNodeKind::Execution && IsNodeKeyValid(type.key) && type.version != 0 &&
           (type.version == 1 || type.migrate != nullptr) && !type.displayName.IsEmpty() &&
           (hasProperties || (type.describePins == nullptr && type.readSettings == nullptr)) &&
           hasSettings == (type.readSettings != nullptr) &&
           IsNodeDataValid(type.settingsSize, type.settingsAlign) &&
           IsNodeDataValid(type.stateSize, type.stateAlign) &&
           type.stateUse <= RigStateUse::Cache &&
           (type.stateSize != 0 || type.stateUse == RigStateUse::Continuous) &&
           !(type.isDebug && isPure) && AreAnyTypesValid(type.anyTypes) &&
           isPure == (type.evaluate != nullptr) && !isPure == (type.execute != nullptr);
}

} // namespace

Result<void> RigNodePinList::Add(const RigNodePin& pin) noexcept {
    if (!IsPinValid(pin) || pins_.Size() >= MaxPins) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize documentPins = documentPinCount_ + DocumentPinCount(pin);
    if (documentPins > MaxDocumentPins) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const RigNodePin& existing : pins_) {
        if (NameTextEquals(existing.key, pin.key)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto added = pins_.TryPushBack(pin); !added) {
        return added;
    }

    documentPinCount_ = documentPins;
    return Result<void>::Success();
}

Result<StringView> RigNodePinList::NumberedKey(StringView text, uint32 number) noexcept {
    using Key = Result<StringView>;
    StringBuilder<> joined(texts_.GetAllocator());
    if (auto added = joined.TryAppendFormat("{}{}", text, number); !added) {
        return Key::Failure(added.Error());
    }

    Array<char> kept(texts_.GetAllocator());
    const StringView view = joined.View();
    if (auto added = kept.TryAppend(Span<const char>(view.Data(), view.ByteCount())); !added) {
        return Key::Failure(added.Error());
    }

    if (auto added = texts_.TryPushBack(Move(kept)); !added) {
        return Key::Failure(added.Error());
    }

    const Array<char>& last = texts_.Last();
    return Key::Success(StringView(last.Data(), last.Size()));
}

Result<uint64> RigNodeRegistry::Register(const RigNodeType& type, ModuleLease lease) noexcept {
    if (!IsNodeTypeValid(type)) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    RigNodePinList pins(nodes_.GetAllocator());
    for (const RigNodePin& pin : type.pins) {
        if (auto added = pins.Add(pin); !added) {
            return Result<uint64>::Failure(added.Error());
        }
    }

    if (!IsPinSetValid(type, type.pins, type.describePins != nullptr)) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    for (const RegisteredRigNode& node : nodes_) {
        if (NameTextEquals(node.type.key, type.key)) {
            return Result<uint64>::Failure(ErrorCode::AlreadyExists);
        }
    }

    RegisteredRigNode entry;
    entry.id = nextId_;
    entry.type = type;
    entry.lease = Move(lease);
    if (auto added = nodes_.TryPushBack(Move(entry)); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    ++revision_;
    return Result<uint64>::Success(nextId_++);
}

Result<void> RigNodeRegistry::Unregister(uint64 id) noexcept {
    for (usize index = 0; index < nodes_.Size(); ++index) {
        if (nodes_[index].id != id) {
            continue;
        }

        // 모듈을 놓는 콜백이 표를 다시 볼 수 있어 표에서 먼저 뺀다.
        const ModuleLease lease = Move(nodes_[index].lease);
        if (auto removed = nodes_.TryRemoveAt(index); !removed) {
            return removed;
        }

        ++revision_;
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

const RegisteredRigNode* RigNodeRegistry::Find(StringView key) const noexcept {
    for (const RegisteredRigNode& node : nodes_) {
        if (node.type.key == key) {
            return &node;
        }
    }

    return nullptr;
}

Result<void> RegisterBuiltInRigNodes(RigNodeRegistry& registry) noexcept {
    const Span<const RigNodeType> groups[] = {
        rig_nodes::ArithmeticNodes(),    rig_nodes::RangeNodes(),
        rig_nodes::TrigonometryNodes(),  rig_nodes::VectorNodes(),
        rig_nodes::LogicNodes(),         rig_nodes::MakeNodes(),
        rig_nodes::ListPartNodes(),      rig_nodes::RotationNodes(),
        rig_nodes::TransformNodes(),     rig_nodes::GeometryNodes(),
        rig_nodes::ArrayNodes(),         rig_nodes::ArrayEditNodes(),
        rig_nodes::NameNodes(),          rig_nodes::ElementTransformNodes(),
        rig_nodes::ListTransformNodes(), rig_nodes::SpaceNodes(),
        rig_nodes::ControlNodes(),       rig_nodes::ParentNodes(),
        rig_nodes::CurveNodes(),         rig_nodes::SearchNodes(),
        rig_nodes::ItemNodes(),          rig_nodes::MetadataNodes(),
        rig_nodes::ModuleNodes(),        rig_nodes::CandidateNodes(),
        rig_nodes::TagNodes(),           rig_nodes::BuildNodes(),
        rig_nodes::ImportNodes(),        rig_nodes::PoseNodes(),
        rig_nodes::PoseListNodes(),      rig_nodes::ComparePosesNodes(),
        rig_nodes::AddControlNodes(),    rig_nodes::TimeNodes(),
        rig_nodes::RandomNodes(),        rig_nodes::ConstraintNodes(),
        rig_nodes::AimNodes(),           rig_nodes::TwoBoneNodes(),
        rig_nodes::ChainNodes(),         rig_nodes::ChainShapeNodes(),
        rig_nodes::CurveChainNodes(),    rig_nodes::FullBodyNodes(),
        rig_nodes::HarmonicsNodes(),     rig_nodes::PendulumNodes(),
        rig_nodes::SpringNodes(),        rig_nodes::AccumulateNodes(),
        rig_nodes::SampleNodes(),        rig_nodes::FollowNodes(),
        rig_nodes::ClockNodes(),         rig_nodes::RbfNodes(),
        rig_nodes::PoseReaderNodes(),    rig_nodes::SplineNodes(),
        rig_nodes::SplineChainNodes(),   rig_nodes::CollisionNodes(),
        rig_nodes::AttributeNodes(),     rig_nodes::DebugNodes(),
    };

    const usize first = registry.nodes_.Size();
    for (const Span<const RigNodeType>& group : groups) {
        for (const RigNodeType& type : group) {
            if (registry.Find(type.key) != nullptr) {
                continue;
            }

            auto added = registry.Register(type, ModuleLease());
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

RigNodeRegistry& EngineRigNodes() noexcept {
    // 모듈의 시작 함수보다 먼저 쓰일 수 있어 함수 안 정적 객체로 둔다.
    struct SharedNodes {
        SharedNodes() noexcept : registry(allocator) {
            ROCKS_ASSERT(static_cast<bool>(RegisterBuiltInRigNodes(registry)));
        }

        SystemAllocator allocator;
        RigNodeRegistry registry;
    };

    static SharedNodes shared;
    return shared.registry;
}

Result<nodegraph::NodePropertyReader> OpenRigNodeProperties(const RigNodeType& type,
                                                            Span<const uint8> bytes,
                                                            Allocator& allocator) noexcept {
    return OpenRigNodeProperties(type.properties(), bytes, allocator);
}

Result<nodegraph::NodePropertyReader> OpenRigNodeProperties(const TypeSchema& schema,
                                                            Span<const uint8> bytes,
                                                            Allocator& allocator) noexcept {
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

Result<void> CollectRigNodePins(const RigNodeType& type, Span<const uint8> propertyBytes,
                                Allocator& allocator, RigNodePinList& pins) noexcept {
    pins.Clear();
    for (const RigNodePin& pin : type.pins) {
        if (auto added = pins.Add(pin); !added) {
            return added;
        }
    }

    if (type.describePins == nullptr) {
        return Result<void>::Success();
    }

    auto properties = OpenRigNodeProperties(type, propertyBytes, allocator);
    if (!properties) {
        return Result<void>::Failure(properties.Error());
    }

    if (auto described = type.describePins(properties.Value(), pins); !described) {
        return described;
    }

    return IsPinSetValid(type, pins.View(), false)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
