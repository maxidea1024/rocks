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
    if (entry.fn == nullptr || definition == nullptr ||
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

// 구현한 정의마다 lowering이 있고, lowering마다 정의가 있는가다.
bool ArePaired(const MaterialNodeModuleDesc& desc) noexcept {
    const Span<const MaterialLoweringEntry> entries =
        desc.lowerings != nullptr ? desc.lowerings->entries : Span<const MaterialLoweringEntry>();
    for (const MaterialLoweringEntry& entry : entries) {
        if (!IsValidLowering(desc, entries, entry)) {
            return false;
        }
    }

    for (const Span<const MaterialNodeDefinition> list : desc.definitions) {
        for (const MaterialNodeDefinition& definition : list) {
            if (definition.status == MaterialNodeStatus::Implemented &&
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

    return library.Register(
        MaterialNodeGroup{desc.name, desc.definitions, desc.lowerings, Move(desc.lease)});
}

} // namespace rocks::material
