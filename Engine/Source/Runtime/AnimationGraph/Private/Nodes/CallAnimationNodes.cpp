#include "AnimationInputPoseSettings.h"
#include "AnimationNodeNames.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationCallSettings.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationReferenceSink.h>
#include <AnimationGraph/Nodes/AnimationCallGraphProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCallGraphProperties.h>
#include <AnimationGraph/Nodes/AnimationCallParameter.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>

// 입력 pose와 그래프 부르기 노드다(Docs/Design/AnimationGraph 19.2절). 실행 단위가 직접 다루므로
// 함수가 없다.
namespace rocks::animation_nodes {
namespace {

constexpr uint32 MaxCallInputs = 64;
constexpr uint32 MaxCallParameters = 128;

constexpr AnimationNodePin InputPosePins[] = {
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

// 입력 핀의 이름은 부르는 쪽이 정한다. 그 이름에는 '/'가 들 수 없으므로 이 키와 겹치지 않는다.
constexpr AnimationNodePin CallResultPin() noexcept {
    AnimationNodePin pin = AnimationOutputPin("/Pose", AnimationPinType::Pose);
    pin.displayName = "Pose";
    return pin;
}

constexpr AnimationNodePin CallPins[] = {
    CallResultPin(),
};

Result<void> ReadInputPose(AnimationSettingsReader& reader,
                           AnimationInputPoseSettings& out) noexcept {
    auto name = reader.ReadName("name");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    out.name = name.Value();
    return out.name.IsNone() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                             : Result<void>::Success();
}

struct CallParameterText {
    StringView name;
    AnimationValueType type = AnimationValueType::Float;
};

Result<CallParameterText> ReadCallParameter(nodegraph::NodePropertyReader& entry) noexcept {
    using Read = Result<CallParameterText>;
    CallParameterText out;
    auto name = entry.ReadText("name");
    if (!name) {
        return Read::Failure(name.Error());
    }

    out.name = name.Value();
    auto type = entry.ReadInteger("type", static_cast<int64>(out.type));
    if (!type) {
        return Read::Failure(type.Error());
    }

    if (type.Value() < 0 || type.Value() >= static_cast<int64>(AnimationValueTypeCount)) {
        return Read::Failure(ErrorCode::InvalidArgument);
    }

    out.type = static_cast<AnimationValueType>(type.Value());
    return Read::Success(out);
}

// 파라미터마다 차례로 fn(번호, 파라미터)을 부른다.
template <typename Fn>
Result<void> ForEachCallParameter(nodegraph::NodePropertyList& entries, Fn&& fn) noexcept {
    for (uint32 index = 0; index < entries.Count(); ++index) {
        auto entry = entries.Element(index);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        auto parameter = ReadCallParameter(entry.Value());
        if (!parameter) {
            return Result<void>::Failure(parameter.Error());
        }

        if (auto done = fn(index, parameter.Value()); !done) {
            return done;
        }
    }

    return Result<void>::Success();
}

Result<nodegraph::NodePropertyList>
OpenCallParameters(nodegraph::NodePropertyReader& properties) noexcept {
    using Entries = Result<nodegraph::NodePropertyList>;
    auto entries =
        properties.OpenStructArray("parameters", GeneratedType<AnimationCallParameter>::Schema());
    return entries && entries.Value().Count() > MaxCallParameters
               ? Entries::Failure(ErrorCode::InvalidArgument)
               : Move(entries);
}

Result<void> ReadCall(AnimationSettingsReader& reader, AnimationCallSettings& out) noexcept {
    auto name = reader.ReadName("name");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    out.name = name.Value();
    if (out.name.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto graph = reader.ReadReference("graph", AnimationReferenceKind::Graph);
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    out.graph = graph.Value();
    if (auto read = ReadUniqueNames(reader, "inputs", MaxCallInputs, out.inputs); !read) {
        return read;
    }

    auto entries = OpenCallParameters(reader.Properties());
    if (!entries) {
        return Result<void>::Failure(entries.Error());
    }

    auto values = reader.NewArray<AnimationCallValue>(entries.Value().Count());
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    // 비었거나 겹친 이름은 핀을 만들 때 걸린다.
    out.parameters = values.Value();
    return ForEachCallParameter(
        entries.Value(), [&](uint32 index, const CallParameterText& parameter) noexcept {
            auto interned = reader.InternName(parameter.name);
            if (!interned) {
                return Result<void>::Failure(interned.Error());
            }

            values.Value()[index] = AnimationCallValue{interned.Value(), parameter.type};
            return Result<void>::Success();
        });
}

Result<void> ReadLayer(AnimationSettingsReader& reader, AnimationCallSettings& out) noexcept {
    if (auto read = ReadCall(reader, out); !read) {
        return read;
    }

    out.isLayer = true;
    // 기본값을 읽는 동안만 쓰는 자리다.
    SystemAllocator scratch;
    out.blendDuration = AnimationLayerProperties(scratch).blendDuration;
    AnimationPropertyFields fields(reader.Properties());
    fields.Float("blendDuration", out.blendDuration);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    if (out.blendDuration < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto profile = reader.ReadName("blendProfile");
    if (!profile) {
        return Result<void>::Failure(profile.Error());
    }

    out.blendProfile = profile.Value();
    return Result<void>::Success();
}

Result<void> DescribeCallPins(nodegraph::NodePropertyReader& properties,
                              AnimationNodePinList& pins) noexcept {
    // 핀을 적는 동안만 쓰는 자리다.
    SystemAllocator scratch;
    Array<StringView> inputs(scratch);
    if (auto read = ReadNameTexts(properties, "inputs", MaxCallInputs, inputs); !read) {
        return read;
    }

    for (const StringView input : inputs) {
        if (auto added = pins.Add(AnimationInputPin(input, AnimationPinType::Pose)); !added) {
            return added;
        }
    }

    auto entries = OpenCallParameters(properties);
    if (!entries) {
        return Result<void>::Failure(entries.Error());
    }

    return ForEachCallParameter(
        entries.Value(), [&](uint32, const CallParameterText& parameter) noexcept {
            return pins.Add(AnimationInputPin(parameter.name, ToAnimationPinType(parameter.type)));
        });
}

Result<void> CollectCallReference(nodegraph::NodePropertyReader& properties,
                                  AnimationReferenceSink& references) noexcept {
    auto graph = properties.ReadGuid("graph", Guid{});
    return graph ? references.Add(AnimationReferenceKind::Graph, graph.Value())
                 : Result<void>::Failure(graph.Error());
}

constexpr AnimationNodeType BoundaryNode(AnimationNodeKind kind, StringView key,
                                         StringView displayName, Span<const AnimationNodePin> pins,
                                         StringView tooltip) noexcept {
    AnimationNodeType type;
    type.key = key;
    type.kind = kind;
    type.pins = pins;
    type.displayName = displayName;
    type.category = PoseCategory;
    type.tooltip = tooltip;
    return type;
}

constexpr AnimationNodeType CallTable[] = {
    WithSettings<AnimationInputPoseSettings, &ReadInputPose>(
        BoundaryNode(AnimationNodeKind::InputPose, AnimationInputPoseNodeKey, "Input Pose",
                     InputPosePins, "A pose that the graph calling this graph gives."),
        &GeneratedType<AnimationInputPoseProperties>::Schema),
    WithDescribedPins(
        WithReferences(WithSettings<AnimationCallSettings, &ReadCall>(
                           BoundaryNode(AnimationNodeKind::CallGraph, AnimationCallGraphNodeKey,
                                        "Call Graph", CallPins,
                                        "Runs another animation graph and gives its "
                                        "output pose."),
                           &GeneratedType<AnimationCallGraphProperties>::Schema),
                       &CollectCallReference),
        &DescribeCallPins),
    WithDescribedPins(
        WithReferences(
            WithSettings<AnimationCallSettings, &ReadLayer>(
                BoundaryNode(AnimationNodeKind::CallGraph, AnimationLayerNodeKey, "Layer", CallPins,
                             "Runs another animation graph that the game can replace "
                             "while the character plays."),
                &GeneratedType<AnimationLayerProperties>::Schema),
            &CollectCallReference),
        &DescribeCallPins),
};

} // namespace

Span<const AnimationNodeType> CallNodes() noexcept {
    return CallTable;
}

} // namespace rocks::animation_nodes
