#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureGraphCases.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <Platform/PlatformMath.h>

// 텍스처 그래프의 비교 시험 문서다(Docs/Design/TextureGraph.ko.md 9장).
namespace rocks::editor {

namespace {

using namespace rocks::texturegraph;
using platform::PlatformMath;

constexpr Guid CaseGraphId{0x5458475243415345ull, 1};
constexpr uint64 CaseNodeIdHigh = 0x5458475243415345ull;
constexpr uint64 CaseImageIdHigh = 0x54584752494D4147ull;
constexpr usize CaseImageCount = 3;

float Wave(float phase) noexcept {
    return 0.5f + 0.5f * PlatformMath::Sin(phase * 2.0f * math::Pi<float>);
}

LinearColor SmoothColor(float u, float v) noexcept {
    return LinearColor(Wave(u * 2.0f + v), Wave(v * 3.0f + 0.2f), Wave(u - v * 2.0f + 0.6f),
                       0.25f + 0.75f * Wave(u + v * 2.0f + 0.1f));
}

LinearColor OtherColor(float u, float v) noexcept {
    return LinearColor(Wave(u * 3.0f - v * 2.0f + 0.35f), Wave(u * 4.0f + 0.7f), Wave(v * 5.0f + u),
                       0.5f + 0.5f * Wave(v * 2.0f));
}

LinearColor ShapeColor(float u, float v) noexcept {
    const bool right = u > 0.45f;
    const float x = u - (right ? 0.7f : 0.22f);
    const float y = v - 0.5f;
    if (x * x + y * y < 0.03f) {
        return right ? LinearColor(1.0f, 0.0f, 0.0f) : LinearColor(1.0f, 1.0f, 1.0f);
    }

    return v < 0.15f ? LinearColor(0.0f, 0.0f, 1.0f) : LinearColor(0.0f, 0.0f, 0.0f);
}

// 기본값과 다르고 범위 안인 값이다.
float VariedFloat(const TextureNodePin& pin, float value) noexcept {
    constexpr float ManyDegrees = 90.0f;
    const bool angle = pin.HasRange() && pin.maxValue >= ManyDegrees;
    const float varied = value == 0.0f ? (angle ? 37.0f : 0.3f) : value * 1.7f;
    return pin.HasRange() ? math::Clamp(varied, pin.minValue, pin.maxValue) : varied;
}

nodegraph::GraphPinValue VariedValue(const TextureNodePin& pin) noexcept {
    nodegraph::GraphPinValue value;
    const float channels[] = {pin.value.r, pin.value.g, pin.value.b, pin.value.a};
    for (usize at = 0; at < 4; ++at) {
        value.components[at] = static_cast<double>(channels[at]);
    }

    value.integer = pin.integer;
    value.enumValue = pin.integer;
    switch (pin.type) {
    case TexturePinType::Float:
        value.components[0] = static_cast<double>(VariedFloat(pin, pin.value.r));
        break;
    case TexturePinType::Vector2:
        value.components[0] = static_cast<double>(VariedFloat(pin, pin.value.r));
        value.components[1] = static_cast<double>(VariedFloat(pin, pin.value.g * 0.7f));
        break;
    case TexturePinType::Color:
        value.components[0] = 1.0 - value.components[0] * 0.8;
        value.components[1] = 0.4;
        break;
    case TexturePinType::Integer:
        value.integer = pin.HasRange()
                            ? math::Clamp<int64>(pin.integer + 2, static_cast<int64>(pin.minValue),
                                                 static_cast<int64>(pin.maxValue))
                            : pin.integer + 2;
        break;
    default:
        break;
    }

    return value;
}

} // namespace

Result<void> TextureGraphCaseImages::LoadTexture(AssetId texture, TextureImage& out) noexcept {
    if (auto sized = out.TryAllocate(width_, height_); !sized) {
        return sized;
    }

    const uint64 index = texture.value.low;
    for (uint32 y = 0; y < height_; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(height_);
        for (uint32 x = 0; x < width_; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(width_);
            out.At(x, y) = index == 1   ? SmoothColor(u, v)
                           : index == 2 ? OtherColor(u, v)
                                        : ShapeColor(u, v);
        }
    }

    return Result<void>::Success();
}

Result<void> TextureGraphCases::Initialize() noexcept {
    if (auto ready = names_.Initialize(); !ready) {
        return ready;
    }

    if (auto ready = nodes_.Initialize(); !ready) {
        return ready;
    }

    Result<void> added = Result<void>::Success();
    const auto add = [&](const Case& item) noexcept {
        if (added) {
            added = cases_.TryPushBack(item);
        }
    };
    for (const TextureNodeType& type : TextureNodeTypes()) {
        // Texture 노드는 시험 그림이고, 값 노드와 설정 노드는 그림이 없다. Graph 노드는 다른
        // 노드들로 바뀌므로 따로 볼 셰이더가 없다.
        if (type.op == TextureNodeOp::Output || type.op == TextureNodeOp::Texture ||
            type.op == TextureNodeOp::Graph || !HasTextureImage(type.op) ||
            IsTextureValueNode(type.op)) {
            continue;
        }

        usize images = 0;
        add({.type = &type});
        add({.type = &type, .varied = true});
        for (usize pin = 0; pin < type.inputs.Size(); ++pin) {
            images += type.inputs[pin].type == TexturePinType::Image ? 1 : 0;
            for (usize choice = 0; choice < type.inputs[pin].entries.Size(); ++choice) {
                add({.type = &type, .varied = true, .choicePin = pin, .choice = choice});
            }
        }

        if (images > 1) {
            add({.type = &type, .varied = true, .firstImageOnly = true});
        }
    }

    add({});
    return added;
}

Result<Guid> TextureGraphCases::AddNode(nodegraph::GraphDocument& document,
                                        StringView type) noexcept {
    auto name = names_.TryIntern(type);
    if (!name) {
        return Result<Guid>::Failure(name.Error());
    }

    Array<nodegraph::GraphNode>& nodes = document.graphs[0].nodes;
    nodegraph::GraphNode node(allocator_);
    node.id = Guid{CaseNodeIdHigh, nodes.Size() + 1};
    node.type = name.Value();
    node.typeSchemaVersion = TextureNodeVersion;
    const Guid id = node.id;
    auto added = nodes.TryPushBack(Move(node));
    return added ? Result<Guid>::Success(id) : Result<Guid>::Failure(added.Error());
}

Result<void> TextureGraphCases::Connect(nodegraph::GraphDocument& document, Guid from, Guid to,
                                        StringView pin) noexcept {
    auto output = names_.TryIntern("Output");
    auto input = names_.TryIntern(pin);
    if (!output || !input) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    nodegraph::GraphEdge edge;
    edge.fromNode = from;
    edge.fromPin = output.Value();
    edge.toNode = to;
    edge.toPin = input.Value();
    return document.graphs[0].edges.TryPushBack(edge);
}

Result<void> TextureGraphCases::SetValue(nodegraph::GraphDocument& document, usize node,
                                         const TextureNodePin& pin,
                                         const nodegraph::GraphPinValue& value) noexcept {
    auto key = names_.TryIntern(pin.key);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    nodegraph::GraphNode& owner = document.graphs[0].nodes[node];
    const nodegraph::GraphSchema* schema = nodes_.Registry().FindSchema(nodes_.Catalog().Domain());
    const nodegraph::GraphReadView view(document, nodes_.Registry());
    nodegraph::GraphPinValueQuery query;
    query.view = &view;
    query.graph = CaseGraphId;
    query.node = &owner;
    query.pin = key.Value();
    query.type = static_cast<nodegraph::PinTypeId>(pin.type);
    query.allocator = &allocator_;
    nodegraph::GraphPinValueInfo info;
    if (schema == nullptr || !schema->DescribePinValue(query, info)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    nodegraph::GraphPinValue typed = value;
    typed.kind = info.kind;
    nodegraph::PinValueEntry entry(allocator_);
    entry.pin = key.Value();
    nodegraph::GraphPinValueReject reject;
    if (auto encoded = schema->EncodePinValue(query, typed, entry.value.bytes, reject); !encoded) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return owner.inputDefaults.TryPushBack(Move(entry));
}

Result<Guid> TextureGraphCases::AddImage(nodegraph::GraphDocument& document, usize index) noexcept {
    auto node = AddNode(document, "Texture.Texture");
    if (!node) {
        return node;
    }

    const TextureNodeType* type = nodes_.Catalog().Find(document.graphs[0].nodes.Last().type);
    nodegraph::GraphPinValue value;
    value.asset = Guid{CaseImageIdHigh, index % CaseImageCount + 1};
    auto set = SetValue(document, document.graphs[0].nodes.Size() - 1, type->inputs[0], value);
    return set ? Result<Guid>::Success(node.Value()) : Result<Guid>::Failure(set.Error());
}

Result<void> TextureGraphCases::BuildChain(nodegraph::GraphDocument& document,
                                           Guid& target) noexcept {
    // 그림 하나에서 여러 노드를 거치고, 앞 결과를 뒤에서 다시 쓴다.
    auto image = AddImage(document, 0);
    auto blur = AddNode(document, "Texture.Blur");
    auto levels = AddNode(document, "Texture.AutoLevels");
    auto normal = AddNode(document, "Texture.NormalFromHeight");
    auto blend = AddNode(document, "Texture.Blend");
    if (!image || !blur || !levels || !normal || !blend) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const struct {
        Guid from;
        Guid to;
        StringView pin;
    } edges[] = {{image.Value(), blur.Value(), "Image"},
                 {blur.Value(), levels.Value(), "Image"},
                 {levels.Value(), normal.Value(), "Height"},
                 {normal.Value(), blend.Value(), "Background"},
                 {blur.Value(), blend.Value(), "Foreground"}};
    for (const auto& edge : edges) {
        if (auto connected = Connect(document, edge.from, edge.to, edge.pin); !connected) {
            return connected;
        }
    }

    target = blend.Value();
    return Result<void>::Success();
}

Result<void> TextureGraphCases::Build(const Case& item, nodegraph::GraphDocument& document,
                                      Guid& target) noexcept {
    document.domain = nodes_.Catalog().Domain();
    document.mainGraph = CaseGraphId;
    nodegraph::Graph graph(allocator_);
    graph.id = CaseGraphId;
    if (auto added = document.graphs.TryPushBack(Move(graph)); !added) {
        return added;
    }

    if (item.type == nullptr) {
        return BuildChain(document, target);
    }

    auto node = AddNode(document, item.type->type);
    if (!node) {
        return Result<void>::Failure(node.Error());
    }

    target = node.Value();
    // 모양을 찾는 노드(거리, 머티리얼 ID)는 도형 그림을 읽는다.
    const bool readsShapes =
        item.type->op == TextureNodeOp::Distance || item.type->op == TextureNodeOp::MaterialId;
    usize images = 0;
    for (usize pin = 0; pin < item.type->inputs.Size(); ++pin) {
        const TextureNodePin& description = item.type->inputs[pin];
        if (description.type == TexturePinType::Image) {
            if (item.firstImageOnly && images > 0) {
                continue;
            }

            auto image = AddImage(document, readsShapes ? CaseImageCount - 1 : images);
            if (!image) {
                return Result<void>::Failure(image.Error());
            }

            ++images;
            if (auto connected = Connect(document, image.Value(), target, description.key);
                !connected) {
                return connected;
            }

            continue;
        }

        if (!item.varied) {
            continue;
        }

        nodegraph::GraphPinValue value = VariedValue(description);
        if (pin == item.choicePin) {
            value.enumValue = description.entries[item.choice].value;
        }

        if (auto set = SetValue(document, 0, description, value); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
