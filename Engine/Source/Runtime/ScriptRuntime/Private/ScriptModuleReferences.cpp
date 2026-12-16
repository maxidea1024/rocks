#include <ScriptRuntime/ScriptModuleReferences.h>

#include <SparksVm/Bytecode.h>

// Sparks 모듈 사이 참조 판정(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D3).
namespace rocks {

bool ScriptModuleReferencesPath(const sparks::BytecodeModule& module, StringView path) noexcept {
    for (const sparks::BytecodeRef& ref : module.refs) {
        const StringView name = module.String(ref.name);
        if (name.ByteCount() > path.ByteCount() && name.StartsWith(path) &&
            name.Data()[path.ByteCount()] == ':') {
            return true;
        }
    }

    return false;
}

} // namespace rocks
