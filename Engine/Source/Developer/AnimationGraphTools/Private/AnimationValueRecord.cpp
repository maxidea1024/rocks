#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationGraphValue.generated.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <Base/NumericLimits.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace {

constexpr StringView AnimationValueComponentFields[AnimationValueSlot::ComponentCount] = {"x", "y",
                                                                                          "z"};

Result<void> ReadAnimationValueInto(AnimationValueType type, nodegraph::NodePropertyReader& reader,
                                    AnimationValueFields& out) noexcept {
    switch (type) {
    case AnimationValueType::Bool: {
        auto value = reader.ReadBool("boolValue", false);
        out.boolValue = value && value.Value();
        return value ? Result<void>::Success() : Result<void>::Failure(value.Error());
    }
    case AnimationValueType::Int: {
        auto value = reader.ReadInteger("intValue", 0);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (value.Value() < NumericLimits<int32>::Min() ||
            value.Value() > NumericLimits<int32>::Max()) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        out.intValue = static_cast<int32>(value.Value());
        return Result<void>::Success();
    }
    case AnimationValueType::Float:
    case AnimationValueType::Vec2:
    case AnimationValueType::Vec3:
        for (uint32 index = 0; index < AnimationValueComponentCount(type); ++index) {
            auto value = reader.ReadFloat(AnimationValueComponentFields[index], 0.0f);
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            if (!platform::PlatformMath::IsFinite(value.Value())) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            out.components[index] = value.Value();
        }

        return Result<void>::Success();
    case AnimationValueType::Name: {
        auto value = reader.ReadText("name");
        out.name = value ? value.Value() : StringView();
        return value ? Result<void>::Success() : Result<void>::Failure(value.Error());
    }
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<AnimationValueFields> ReadAnimationValueFields(AnimationValueType type,
                                                      Span<const uint8> record,
                                                      Allocator& allocator) noexcept {
    using Read = Result<AnimationValueFields>;
    auto reader = nodegraph::NodePropertyReader::Open(allocator, record,
                                                      GeneratedType<AnimationGraphValue>::Schema());
    AnimationValueFields fields;
    const Result<void> read = reader ? ReadAnimationValueInto(type, reader.Value(), fields)
                                     : Result<void>::Failure(reader.Error());
    if (!read) {
        return Read::Failure(read.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                                    : ErrorCode::CorruptData);
    }

    return Read::Success(fields);
}

Result<AnimationGraphValue> ReadAnimationGraphValue(AnimationValueType type,
                                                    Span<const uint8> record, NamePool& names,
                                                    Allocator& allocator) noexcept {
    using Read = Result<AnimationGraphValue>;
    auto fields = ReadAnimationValueFields(type, record, allocator);
    if (!fields) {
        return Read::Failure(fields.Error());
    }

    AnimationGraphValue value;
    value.boolValue = fields.Value().boolValue;
    value.intValue = fields.Value().intValue;
    value.x = fields.Value().components[0];
    value.y = fields.Value().components[1];
    value.z = fields.Value().components[2];
    if (!fields.Value().name.IsEmpty()) {
        auto name = names.TryIntern(fields.Value().name);
        if (!name) {
            return Read::Failure(name.Error());
        }

        value.name = name.Value();
    }

    return Read::Success(value);
}

namespace {

Result<StringView> ReadNodeText(const nodegraph::GraphNode& node, const AnimationNodeType& type,
                                StringView field, Allocator& allocator) noexcept {
    auto reader = OpenAnimationNodeProperties(type, node.properties.bytes.View(), allocator);
    return reader ? reader.Value().ReadText(field) : Result<StringView>::Failure(reader.Error());
}

} // namespace

bool ReadsAnimationStateMachine(StringView nodeKey) noexcept {
    return nodeKey == AnimationStateSecondsNodeKey || ReadsAnimationState(nodeKey);
}

bool ReadsAnimationState(StringView nodeKey) noexcept {
    return nodeKey == AnimationStateWeightNodeKey ||
           nodeKey == AnimationStateRemainingSecondsNodeKey ||
           nodeKey == AnimationStateRemainingFractionNodeKey;
}

Result<StringView> ReadAnimationNodeName(const nodegraph::GraphNode& node,
                                         const AnimationNodeType& type,
                                         Allocator& allocator) noexcept {
    return ReadNodeText(node, type, "name", allocator);
}

Result<StringView> ReadAnimationSlotName(const nodegraph::GraphNode& node,
                                         const AnimationNodeType& type,
                                         Allocator& allocator) noexcept {
    return ReadNodeText(node, type, "slot", allocator);
}

} // namespace rocks
