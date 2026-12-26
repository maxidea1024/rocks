#include <ScriptRuntime/ScriptModuleReferences.h>

#include <Base/InitializerList.h>
#include <SparksVm/Bytecode.h>

// Sparks 모듈 사이 참조 판정(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D3).
namespace rocks {

namespace {

// `name`이 `<path>:` 접두의 다른 모듈 선언 이름인지다.
bool NameHasModulePrefix(StringView name, StringView path) noexcept {
    return name.ByteCount() > path.ByteCount() && name.StartsWith(path) &&
           name.Data()[path.ByteCount()] == ':';
}

bool IsNameLetter(char letter) noexcept {
    return (letter >= 'A' && letter <= 'Z') || (letter >= 'a' && letter <= 'z') ||
           (letter >= '0' && letter <= '9') || letter == '_';
}

// text의 `<경로>:<이름>`마다 경로를 물어 모르는 첫 경로를 준다. 타입 인자 안(`Array<Track:Car>`)도
// 보므로 `:`에서 왼쪽으로 경로 글자를 모은다.
StringView UnknownPathIn(StringView text, ScriptModulePathQuery isKnown, void* context) noexcept {
    for (usize at = 0; at + 1 < text.ByteCount(); ++at) {
        if (text.Data()[at] != ':' || !IsNameLetter(text.Data()[at + 1])) {
            continue;
        }

        usize begin = at;
        while (begin > 0 &&
               (IsNameLetter(text.Data()[begin - 1]) || text.Data()[begin - 1] == '/')) {
            --begin;
        }

        const StringView path(text.Data() + begin, at - begin);
        if (!path.IsEmpty() && !isKnown(context, path)) {
            return path;
        }
    }

    return {};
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

StringView FindUnknownModuleReference(const sparks::BytecodeModule& module,
                                      ScriptModulePathQuery isKnown, void* context) noexcept {
    const auto unknownIn = [&](uint32 text) noexcept {
        return text == sparks::NoBytecodeIndex
                   ? StringView()
                   : UnknownPathIn(module.String(text), isKnown, context);
    };
    for (const sparks::BytecodeRef& ref : module.refs) {
        const StringView unknown = unknownIn(ref.name);
        if (!unknown.IsEmpty()) {
            return unknown;
        }
    }

    for (const sparks::BytecodeClass& entry : module.classes) {
        const StringView unknown = unknownIn(entry.baseName);
        if (!unknown.IsEmpty()) {
            return unknown;
        }
    }

    for (const sparks::BytecodeType& type : module.types) {
        const StringView unknown = unknownIn(type.name);
        if (!unknown.IsEmpty()) {
            return unknown;
        }
    }

    for (const Span<const sparks::BytecodeTypeField> fields :
         {module.classFields.View(), module.typeFields.View()}) {
        for (const sparks::BytecodeTypeField& field : fields) {
            const StringView unknown = unknownIn(field.type);
            if (!unknown.IsEmpty()) {
                return unknown;
            }
        }
    }

    return {};
}

} // namespace rocks
