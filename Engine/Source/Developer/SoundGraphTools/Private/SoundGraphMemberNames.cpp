#include "SoundGraphMemberNames.h"
#include "SoundValueRecord.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>

namespace rocks::soundgraph {

namespace {

constexpr StringView InputBaseName = "Input";
constexpr StringView OutputBaseName = "Output";
constexpr StringView VariableBaseName = "Variable";

} // namespace

SoundNameScope SoundNameScopeOf(SoundDocumentRole role) noexcept {
    switch (role) {
    case SoundDocumentRole::Input:
    case SoundDocumentRole::ValueOutput:
        return SoundNameScope::Interface;
    case SoundDocumentRole::VariableGet:
    case SoundDocumentRole::VariableSet:
    case SoundDocumentRole::VariableGetDelayed:
        return SoundNameScope::Variable;
    default:
        return SoundNameScope::None;
    }
}

SoundGraphMemberKind SoundMemberKindOf(SoundDocumentRole role) noexcept {
    return role == SoundDocumentRole::Input         ? SoundGraphMemberKind::Input
           : role == SoundDocumentRole::ValueOutput ? SoundGraphMemberKind::Output
                                                    : SoundGraphMemberKind::Variable;
}

SoundDocumentRole SoundMemberRoleOf(SoundGraphMemberKind kind) noexcept {
    return kind == SoundGraphMemberKind::Input    ? SoundDocumentRole::Input
           : kind == SoundGraphMemberKind::Output ? SoundDocumentRole::ValueOutput
                                                  : SoundDocumentRole::VariableGet;
}

StringView SoundMemberBaseName(SoundDocumentRole role) noexcept {
    return role == SoundDocumentRole::Input         ? InputBaseName
           : role == SoundDocumentRole::ValueOutput ? OutputBaseName
                                                    : VariableBaseName;
}

Result<StringView> ReadSoundMemberName(const nodegraph::GraphNode& node,
                                       const SoundDocumentNodeType& type,
                                       Allocator& allocator) noexcept {
    if (SoundNameScopeOf(type.role) == SoundNameScope::None) {
        return Result<StringView>::Failure(ErrorCode::InvalidArgument);
    }

    auto reader = nodegraph::NodePropertyReader::Open(allocator, node.properties.bytes.View(),
                                                      *SoundPropertiesSchema(type));
    return reader ? reader.Value().ReadText(SoundMemberNameField)
                  : Result<StringView>::Failure(reader.Error());
}

bool IsSameSoundMember(const nodegraph::GraphNode& left, const SoundDocumentNodeType& leftType,
                       const nodegraph::GraphNode& right,
                       const SoundDocumentNodeType& rightType) noexcept {
    const SoundNameScope scope = SoundNameScopeOf(leftType.role);
    if (scope == SoundNameScope::None || scope != SoundNameScopeOf(rightType.role) ||
        leftType.role == SoundDocumentRole::ValueOutput ||
        rightType.role == SoundDocumentRole::ValueOutput ||
        leftType.valueType != rightType.valueType) {
        return false;
    }

    // 변수의 노드는 저마다 종류가 다르다(Get·Set). 버전과 상태는 그 노드만의 것이다.
    const bool sameNode =
        scope == SoundNameScope::Variable ||
        (left.type == right.type && left.typeSchemaVersion == right.typeSchemaVersion &&
         left.enableState == right.enableState);
    return sameNode && SameSoundRecord(left.properties.bytes.View(), right.properties.bytes.View());
}

Result<void> CollectSoundMemberNames(const nodegraph::GraphDocument& document,
                                     const SoundGraphCatalog& catalog, SoundNameScope scope,
                                     Allocator& allocator, Array<String>& out) noexcept {
    out.Clear();
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const SoundDocumentNodeType* type = catalog.Find(node.type);
            if (type == nullptr || SoundNameScopeOf(type->role) != scope) {
                continue;
            }

            auto name = ReadSoundMemberName(node, *type, allocator);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (name.Value().IsEmpty()) {
                continue;
            }

            if (auto added = AddSoundName(allocator, name.Value(), out); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AddSoundName(Allocator& allocator, StringView name, Array<String>& out) noexcept {
    String copy(allocator);
    if (auto named = copy.TryAssign(name); !named) {
        return named;
    }

    return out.TryPushBack(Move(copy));
}

const SoundDocumentNodeType* FindSoundRoleType(SoundDocumentRole role, SoundPinType value,
                                               bool patch) noexcept {
    for (const SoundDocumentNodeType& type : SoundDocumentNodeTypes()) {
        if (type.role == role && type.valueType == value && (patch || !type.patchOnly)) {
            return &type;
        }
    }

    return nullptr;
}

bool IsSoundChannelPinName(StringView text) noexcept {
    for (uint32 channel = 0; channel < audio::MaxOutputChannels; ++channel) {
        if (EqualsIgnoringAsciiCase(text, SoundInputChannelPinNames[channel]) ||
            EqualsIgnoringAsciiCase(text, SoundOutputChannelPinNames[channel])) {
            return true;
        }
    }

    return false;
}

Result<void> CollectUnavailableSoundNames(const nodegraph::GraphDocument& document,
                                          const SoundGraphCatalog& catalog, SoundNameScope scope,
                                          bool patch, Allocator& allocator,
                                          Array<String>& out) noexcept {
    if (auto collected = CollectSoundMemberNames(document, catalog, scope, allocator, out);
        !collected) {
        return collected;
    }

    const bool reserved = patch && scope == SoundNameScope::Interface;
    for (uint32 channel = 0; reserved && channel < audio::MaxOutputChannels; ++channel) {
        for (const StringView name :
             {SoundInputChannelPinNames[channel], SoundOutputChannelPinNames[channel]}) {
            if (auto added = AddSoundName(allocator, name, out); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::soundgraph
