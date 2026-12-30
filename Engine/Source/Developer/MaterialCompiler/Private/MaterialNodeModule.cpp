#include <Core/Move.h>
#include <MaterialCompiler/MaterialNodeModule.h>

// 모듈 노드 등록이다(Docs/Design/Terrain 14.6.1절): 정의와 lowering의 짝을 확인한 뒤 라이브러리에
// 넣는다.
namespace rocks::material {

namespace {

const MaterialNodeDefinition* FindModuleNode(const MaterialNodeModuleDesc& desc,
                                             StringView type) noexcept {
    for (const Span<const MaterialNodeDefinition> list : desc.definitions) {
        for (const MaterialNodeDefinition& definition : list) {
            if (EqualsIgnoringAsciiCase(definition.type, type)) {
                return &definition;
            }
        }
    }

    return nullptr;
}

const MaterialLoweringEntry* FindModuleLowering(Span<const MaterialLoweringEntry> entries,
                                                StringView type) noexcept {
    for (const MaterialLoweringEntry& entry : entries) {
        if (EqualsIgnoringAsciiCase(entry.type, type)) {
            return &entry;
        }
    }

    return nullptr;
}

bool IsModuleOutput(const MaterialNodeModuleDesc& desc, StringView type) noexcept {
    for (const MaterialCustomOutputKind& kind : desc.customOutputs) {
        if (EqualsIgnoringAsciiCase(kind.type, type)) {
            return true;
        }
    }

    return false;
}

// 검사마다 사용자 출력 하나와 짝이 맞는가다.
bool AreValidOutputChecks(const MaterialNodeModuleDesc& desc,
                          Span<const MaterialOutputCheck> checks) noexcept {
    for (usize index = 0; index < checks.Size(); ++index) {
        if (checks[index].fn == nullptr || !IsModuleOutput(desc, checks[index].type)) {
            return false;
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (EqualsIgnoringAsciiCase(checks[earlier].type, checks[index].type)) {
                return false;
            }
        }
    }

    return true;
}

bool HasStaticInput(const MaterialNodeDefinition& definition, StringView key) noexcept {
    for (const MaterialPinDefinition& pin : definition.pins) {
        if (pin.direction == nodegraph::PinDirection::Input &&
            EqualsIgnoringAsciiCase(pin.key, key)) {
            return true;
        }
    }

    return false;
}

bool IsValidLowering(const MaterialNodeModuleDesc& desc, Span<const MaterialLoweringEntry> entries,
                     const MaterialLoweringEntry& entry) noexcept {
    const MaterialNodeDefinition* definition = FindModuleNode(desc, entry.type);
    // 앞에서 같은 종류가 먼저 찾아지면 중복이다.
    if (entry.fn == nullptr || definition == nullptr || IsModuleOutput(desc, entry.type) ||
        FindModuleLowering(entries, entry.type) != &entry ||
        (!entry.lazyInputs && !entry.eagerInputs.IsEmpty())) {
        return false;
    }

    for (StringView key : entry.eagerInputs) {
        if (!HasStaticInput(*definition, key)) {
            return false;
        }
    }

    return true;
}

// 구현한 정의마다 lowering이나 사용자 출력이 있고, lowering마다 정의가 있는가다. 사용자 출력마다
// 정의가 있는지는 라이브러리가 본다.
bool ArePaired(const MaterialNodeModuleDesc& desc) noexcept {
    const Span<const MaterialLoweringEntry> entries =
        desc.lowerings != nullptr ? desc.lowerings->entries : Span<const MaterialLoweringEntry>();
    for (const MaterialLoweringEntry& entry : entries) {
        if (!IsValidLowering(desc, entries, entry)) {
            return false;
        }
    }

    if (desc.lowerings != nullptr && !AreValidOutputChecks(desc, desc.lowerings->outputChecks)) {
        return false;
    }

    for (const Span<const MaterialNodeDefinition> list : desc.definitions) {
        for (const MaterialNodeDefinition& definition : list) {
            if (definition.status == MaterialNodeStatus::Implemented &&
                !IsModuleOutput(desc, definition.type) &&
                FindModuleLowering(entries, definition.type) == nullptr) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

Result<MaterialNodeRegistration> RegisterMaterialNodes(MaterialNodeModuleDesc desc,
                                                       MaterialNodeLibrary& library) noexcept {
    if (!ArePaired(desc)) {
        return Result<MaterialNodeRegistration>::Failure(ErrorCode::InvalidArgument);
    }

    return library.Register(MaterialNodeGroup{desc.name, desc.definitions, desc.customOutputs,
                                              desc.lowerings, Move(desc.lease)});
}

} // namespace rocks::material
