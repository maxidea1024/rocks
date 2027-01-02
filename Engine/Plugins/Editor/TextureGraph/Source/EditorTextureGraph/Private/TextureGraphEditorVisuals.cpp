#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureGraphEditorVisuals.h"

#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphVisualRegistry.h>
#include <TextureGraphTools/TextureGraphNodeRegistry.h>
#include <TextureGraphTools/TextureNodeType.h>
#include <TextureGraphTools/TexturePinType.h>

namespace rocks::editor {

namespace {

using texturegraph::TexturePinType;

constexpr LinearColor ImagePinColor{0.8f, 0.8f, 0.8f, 1.0f};
constexpr LinearColor NumberPinColor{0.357667f, 1.0f, 0.06f, 1.0f};
constexpr LinearColor ColorPinColor{1.0f, 0.591f, 0.016f, 1.0f};
constexpr LinearColor VectorPinColor{1.0f, 0.77f, 0.08f, 1.0f};
constexpr LinearColor SettingPinColor{0.3f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor TexturePinColor{0.0f, 0.4f, 0.91f, 1.0f};

// 분류의 제목색이다. 표에 없는 분류는 기본색이다.
struct CategoryColor {
    StringView category;
    LinearColor color;
};

constexpr LinearColor DefaultTitle{0.25f, 0.45f, 0.75f, 1.0f};
constexpr CategoryColor CategoryColors[] = {{"Input", {0.168f, 1.0f, 0.7294f, 1.0f}},
                                            {"Generators", {0.85f, 0.35f, 0.15f, 1.0f}},
                                            {"Math", {0.211f, 0.513f, 0.035f, 1.0f}},
                                            {"Adjustments", {0.55f, 0.25f, 0.8f, 1.0f}},
                                            {"Output", {1.0f, 0.878f, 0.1686f, 1.0f}}};

LinearColor PinColorOf(TexturePinType type) noexcept {
    switch (type) {
    case TexturePinType::Image:
        return ImagePinColor;
    case TexturePinType::Float:
        return NumberPinColor;
    case TexturePinType::Color:
        return ColorPinColor;
    case TexturePinType::Vector2:
        return VectorPinColor;
    case TexturePinType::Texture:
    case TexturePinType::Graph:
    case TexturePinType::Material:
    case TexturePinType::MaterialFunction:
        return TexturePinColor;
    case TexturePinType::Integer:
    case TexturePinType::Enum:
    case TexturePinType::Text:
    case TexturePinType::Settings:
        break;
    }

    return SettingPinColor;
}

LinearColor TitleColorOf(StringView category) noexcept {
    for (const CategoryColor& each : CategoryColors) {
        if (each.category == category) {
            return each.color;
        }
    }

    return DefaultTitle;
}

} // namespace

Result<SharedPtr<const GraphVisualRegistry>>
MakeTextureGraphVisuals(Allocator& allocator,
                        const texturegraph::TextureGraphNodeRegistry& nodes) noexcept {
    using Made = Result<SharedPtr<const GraphVisualRegistry>>;
    auto visuals = SharedPtr<GraphVisualRegistry>::TryMake(allocator, allocator);
    if (!visuals) {
        return Made::Failure(visuals.Error());
    }

    LinearColor pins[texturegraph::TexturePinTypeCount];
    for (uint32 type = 0; type < texturegraph::TexturePinTypeCount; ++type) {
        pins[type] = PinColorOf(static_cast<TexturePinType>(type));
    }

    const Name domain = nodes.Catalog().Domain();
    GraphDomainVisuals colors;
    colors.domain = domain;
    colors.pinTypeColors = pins;
    colors.nodeTitleColor = DefaultTitle;
    colors.wireColorMode = GraphWireColorMode::OutputPin;
    if (auto registered = visuals.Value()->RegisterDomain(colors); !registered) {
        return Made::Failure(registered.Error());
    }

    for (const texturegraph::TextureNodeType& type : texturegraph::TextureNodeTypes()) {
        const LinearColor title = TitleColorOf(type.category);
        if (title == DefaultTitle) {
            continue;
        }

        auto name = nodes.Names().TryIntern(type.type);
        if (!name) {
            return Made::Failure(name.Error());
        }

        if (auto set = visuals.Value()->SetNodeTitleColor(domain, name.Value(), title); !set) {
            return Made::Failure(set.Error());
        }
    }

    return Made::Success(SharedPtr<const GraphVisualRegistry>(Move(visuals.Value())));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
