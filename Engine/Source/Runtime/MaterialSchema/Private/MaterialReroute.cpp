#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialReroute.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteDeclarationProperties.generated.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteDeclarationProperties.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraph/UniqueNodeName.h>

// 이름 있는 재경유 선언의 목록·이름·색이다(Docs/Design/MaterialEditor 13.6절 MED79).
namespace rocks::material {

namespace {

constexpr StringView RerouteDefaultName = "Name";
constexpr StringView RerouteNameField = "name";
constexpr StringView RerouteColorField = "nodeColor";
constexpr uint64 RerouteHueSteps = 256;
constexpr float RerouteHueSectors = 6.0f;

Result<void> ReadRerouteColor(nodegraph::NodePropertyReader& reader, LinearColor& out) noexcept {
    auto found = reader.Find(RerouteColorField);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    // 적지 않은 색은 속성의 기본값(흰색)이다.
    if (!found.Value()) {
        return Result<void>::Success();
    }

    auto color = reader.OpenStruct(RerouteColorField, GeneratedType<LinearColor>::Schema());
    if (!color) {
        return Result<void>::Failure(color.Error());
    }

    struct Channel {
        StringView field;
        float& value;
    };

    const Channel channels[] = {{"r", out.r}, {"g", out.g}, {"b", out.b}, {"a", out.a}};
    for (const Channel& channel : channels) {
        auto value = color.Value().ReadFloat(channel.field, 0.0f);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        channel.value = value.Value();
    }

    return Result<void>::Success();
}

Result<void> ReadReroute(const nodegraph::GraphNode& node, Allocator& allocator,
                         MaterialRerouteDeclaration& out) noexcept {
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator, node.properties.bytes.View(),
        GeneratedType<NamedRerouteDeclarationProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto name = reader.Value().ReadText(RerouteNameField);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (auto copied = out.name.TryAssign(name.Value()); !copied) {
        return copied;
    }

    return ReadRerouteColor(reader.Value(), out.color);
}

} // namespace

Result<void> CollectMaterialReroutes(const nodegraph::GraphReadView& view, Allocator& allocator,
                                     Array<MaterialRerouteDeclaration>& out) noexcept {
    out.Clear();
    const auto type = view.Registry().Names().TryFind(MaterialRerouteDeclarationNodeTypeName);
    if (!type || type.Value().IsNone()) {
        return Result<void>::Success();
    }

    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (!(node.type == type.Value())) {
                continue;
            }

            MaterialRerouteDeclaration declaration(allocator);
            declaration.graph = graph.id;
            declaration.node = node.id;
            if (auto read = ReadReroute(node, allocator, declaration); !read) {
                if (read.Error() == ErrorCode::OutOfMemory) {
                    return read;
                }

                continue;
            }

            if (auto added = out.TryPushBack(Move(declaration)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MakeMaterialRerouteName(Span<const MaterialRerouteDeclaration> declarations, Guid node,
                                     StringView base, Span<const String> taken,
                                     Allocator& allocator, StringBuilder<>& out) noexcept {
    Array<String> names(allocator);
    const auto add = [&](StringView name) noexcept {
        String copied(allocator);
        const Result<void> assigned = copied.TryAssign(name);
        return assigned ? names.TryPushBack(Move(copied)) : Result<void>::Failure(assigned.Error());
    };
    for (const MaterialRerouteDeclaration& declaration : declarations) {
        if (declaration.node == node) {
            continue;
        }

        if (auto added = add(declaration.name.View()); !added) {
            return added;
        }
    }

    for (const String& name : taken) {
        if (auto added = add(name.View()); !added) {
            return added;
        }
    }

    return nodegraph::MakeUniqueNodeName(names.View(), base.IsEmpty() ? RerouteDefaultName : base,
                                         out);
}

LinearColor MaterialRerouteColor(Guid id) noexcept {
    const uint64 hue = Hash<Guid>{}(id) % RerouteHueSteps;
    const float position =
        static_cast<float>(hue) / static_cast<float>(RerouteHueSteps) * RerouteHueSectors;
    const float sector = math::Floor(position);
    const float part = position - sector;
    switch (static_cast<uint32>(sector)) {
    case 0:
        return LinearColor(1.0f, part, 0.0f, 1.0f);
    case 1:
        return LinearColor(1.0f - part, 1.0f, 0.0f, 1.0f);
    case 2:
        return LinearColor(0.0f, 1.0f, part, 1.0f);
    case 3:
        return LinearColor(0.0f, 1.0f - part, 1.0f, 1.0f);
    case 4:
        return LinearColor(part, 0.0f, 1.0f, 1.0f);
    default:
        return LinearColor(1.0f, 0.0f, 1.0f - part, 1.0f);
    }
}

} // namespace rocks::material
