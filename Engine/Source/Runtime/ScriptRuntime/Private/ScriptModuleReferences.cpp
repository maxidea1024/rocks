#include <ScriptRuntime/ScriptModuleReferences.h>

#include <SparksVm/Bytecode.h>

// Sparks 모듈 사이 참조 판정(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D3).
namespace rocks {

namespace {

// `name`이 `<path>:` 접두의 다른 모듈 선언 이름인지다.
bool NameHasModulePrefix(StringView name, StringView path) noexcept {
    return name.ByteCount() > path.ByteCount() && name.StartsWith(path) &&
           name.Data()[path.ByteCount()] == ':';
}

} // namespace

bool ScriptModuleReferencesPath(const sparks::BytecodeModule& module, StringView path) noexcept {
    for (const sparks::BytecodeRef& ref : module.refs) {
        if (NameHasModulePrefix(module.String(ref.name), path)) {
            return true;
        }
    }

    // 다른 모듈 기반 클래스는 참조 표가 아니라 클래스 항목의 기반 이름(`<경로>:Class`)에 든다.
    for (const sparks::BytecodeClass& entry : module.classes) {
        if (entry.baseName != sparks::NoBytecodeIndex &&
            NameHasModulePrefix(module.String(entry.baseName), path)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
