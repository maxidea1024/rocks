#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphEditorVisuals.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphVisualRegistry.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>

namespace rocks::editor {

namespace {

constexpr LinearColor AudioPinColor{1.0f, 0.3f, 1.0f, 1.0f};
constexpr LinearColor TriggerPinColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor FloatPinColor{0.357667f, 1.0f, 0.06f, 1.0f};
constexpr LinearColor IntPinColor{0.013575f, 0.77f, 0.429609f, 1.0f};
constexpr LinearColor BoolPinColor{0.3f, 0.0f, 0.0f, 1.0f};
constexpr LinearColor TimePinColor{0.3f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor StringPinColor{1.0f, 0.0f, 0.660537f, 1.0f};
constexpr LinearColor ClipPinColor{0.0f, 0.4f, 0.91f, 1.0f};
constexpr LinearColor WaveTablePinColor{0.580392f, 0.0f, 0.827451f, 1.0f};

constexpr LinearColor DefaultTitleColor{0.4f, 0.85f, 0.35f, 1.0f};
constexpr LinearColor InputTitleColor{0.168f, 1.0f, 0.7294f, 1.0f};
constexpr LinearColor OutputTitleColor{1.0f, 0.878f, 0.1686f, 1.0f};
constexpr LinearColor VariableTitleColor{0.211f, 0.513f, 0.035f, 1.0f};
// Sound Graph Patch 종류의 색이다(테마 AccentPurple 기본값).
constexpr Color PatchTitleBytes{0xA1, 0x39, 0xBF, 0xFF};

} // namespace

LinearColor SoundGraphPinColor(soundgraph::SoundPinType type) noexcept {
    using Pin = soundgraph::SoundPinType;
    switch (soundgraph::SoundArrayElementType(type)) {
    case Pin::Audio:
        return AudioPinColor;
    case Pin::Trigger:
        return TriggerPinColor;
    case Pin::Float:
        return FloatPinColor;
    case Pin::Int:
        return IntPinColor;
    case Pin::Bool:
        return BoolPinColor;
    case Pin::Time:
        return TimePinColor;
    case Pin::Clip:
        return ClipPinColor;
    case Pin::String:
        return StringPinColor;
    case Pin::WaveTable:
    case Pin::WaveTableBank:
        return WaveTablePinColor;
    default:
        return GraphDefaultPinColor;
    }
}

LinearColor SoundGraphTitleColor(soundgraph::SoundDocumentRole role) noexcept {
    using Role = soundgraph::SoundDocumentRole;
    switch (role) {
    case Role::OnPlay:
    case Role::StartTime:
    case Role::Input:
    case Role::InputFormat:
        return InputTitleColor;
    case Role::Output:
    case Role::ValueOutput:
        return OutputTitleColor;
    case Role::VariableGet:
    case Role::VariableSet:
    case Role::VariableGetDelayed:
        return VariableTitleColor;
    case Role::Patch:
        return LinearColor::FromSRGB(PatchTitleBytes);
    case Role::Runtime:
    case Role::Constant:
        break;
    }

    return DefaultTitleColor;
}

Result<SharedPtr<const GraphVisualRegistry>>
MakeSoundGraphEditorVisuals(Allocator& allocator,
                            const soundgraph::SoundGraphNodeRegistry& nodes) noexcept {
    using Made = Result<SharedPtr<const GraphVisualRegistry>>;
    auto visuals = SharedPtr<GraphVisualRegistry>::TryMake(allocator, allocator);
    if (!visuals) {
        return Made::Failure(visuals.Error());
    }

    LinearColor pins[soundgraph::SoundPinTypeCount];
    for (uint32 type = 0; type < soundgraph::SoundPinTypeCount; ++type) {
        pins[type] = SoundGraphPinColor(static_cast<soundgraph::SoundPinType>(type));
    }

    const Name domain = nodes.Catalog().Domain();
    GraphDomainVisuals colors;
    colors.domain = domain;
    colors.pinTypeColors = pins;
    colors.nodeTitleColor = DefaultTitleColor;
    colors.wireColorMode = GraphWireColorMode::OutputPin;
    if (auto registered = visuals.Value()->RegisterDomain(colors); !registered) {
        return Made::Failure(registered.Error());
    }

    for (const soundgraph::SoundDocumentNodeType& type : soundgraph::SoundDocumentNodeTypes()) {
        const LinearColor title = SoundGraphTitleColor(type.role);
        if (title == DefaultTitleColor) {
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
