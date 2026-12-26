#pragma once

#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <ScriptGame/Tests/ScriptProgramTestFiles.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/BytecodeFile.h>

// 함수 없는 모듈로 만든 프로그램을 메모리 파일에 두는 시험 도구다(목록과 `.sparkc` —
// ScriptProgram::Load가 읽는다).
namespace rocks::test::script_game {

struct TestListModule {
    StringView path;
    int64 cycle = -1;            // 순환 묶음 번호(없으면 -1)
    uint8 source = 0;            // 원문 hash의 첫 byte(다른 소스 장면)
    uint8 imports = 0;           // interface hash의 첫 byte
    StringView package = "Game"; // 목록의 `package`
    StringView reference{};      // 다른 모듈 함수 참조의 이름(비면 참조가 없다)
};

inline bool AddTestString(sparks::BytecodeModule& module, StringView text, uint32& index) noexcept {
    index = static_cast<uint32>(module.stringOffsets.Size());
    if (!module.stringOffsets.TryPushBack(static_cast<uint32>(module.stringBytes.Size())) ||
        !module.stringLengths.TryPushBack(static_cast<uint32>(text.ByteCount()))) {
        return false;
    }

    for (usize at = 0; at < text.ByteCount(); ++at) {
        if (!module.stringBytes.TryPushBack(text.Data()[at])) {
            return false;
        }
    }

    return true;
}

// name을 부르는 다른 모듈 함수 참조를 더한다. 비면 아무것도 하지 않는다.
inline bool AddTestReference(sparks::BytecodeModule& module, StringView name) noexcept {
    if (name.IsEmpty()) {
        return true;
    }

    sparks::BytecodeRef ref;
    ref.kind = sparks::BytecodeRefKind::ImportedFunction;
    return AddTestString(module, name, ref.name) && module.refs.TryPushBack(ref);
}

// folder에 `Program.sparkprogram.json`과 모듈 파일을 둔다. strip은 목록의 뺀 코드다(비면 칸이
// 없다). declarations는 선언 묶음 파일의 내용이다(비면 칸이 없다). modules의 문자열은 부르는 동안만
// 살아 있으면 된다.
inline bool PutTestProgram(ProgramTestFiles& files, Allocator& allocator, StringView folder,
                           Span<const TestListModule> modules, StringView strip = {},
                           StringView declarations = {}) noexcept {
    StringBuilder<1024> list(allocator);
    list.Append("{\"format\": 1, ");
    if (!strip.IsEmpty()) {
        list.AppendFormat("\"strip\": \"{}\", ", strip);
    }

    if (!declarations.IsEmpty()) {
        const Span<const uint8> content(reinterpret_cast<const uint8*>(declarations.Data()),
                                        declarations.ByteCount());
        StringBuilder<128> file(allocator);
        file.AppendFormat("{}/Modules/D.sparkdecl", folder);
        char hex[ContentHash::HexBytes + 1];
        ContentHasher::Hash(content).ToHex(hex);
        list.AppendFormat("\"declarations\": {{\"file\": \"Modules/D.sparkdecl\", "
                          "\"fileHash\": \"{}\"}}, ",
                          StringView(hex, ContentHash::HexBytes));
        if (file.HasFailed() || !files.Put(file.View(), content)) {
            return false;
        }
    }

    list.Append("\"modules\": [");
    for (usize at = 0; at < modules.Size(); ++at) {
        const TestListModule& entry = modules[at];
        sparks::BytecodeModule module(allocator);
        module.contentHash[0] = entry.source;
        module.interfaceHash[0] = entry.imports;
        Array<uint8> bytes(allocator);
        StringBuilder<128> file(allocator);
        file.AppendFormat("{}/Modules/M{}.sparkc", folder, at);
        if (!AddTestString(module, "test", module.compiler) ||
            !AddTestString(module, entry.path, module.path) ||
            !AddTestReference(module, entry.reference) || !WriteBytecodeFile(module, bytes) ||
            file.HasFailed() || !files.Put(file.View(), bytes.View())) {
            return false;
        }

        char hex[ContentHash::HexBytes + 1];
        ContentHasher::Hash(bytes.View()).ToHex(hex);
        list.AppendFormat("{}{{\"package\": \"{}\", \"path\": \"{}\", \"file\": "
                          "\"Modules/M{}.sparkc\", \"fileHash\": \"{}\"",
                          at == 0 ? "" : ", ", entry.package, entry.path, at,
                          StringView(hex, ContentHash::HexBytes));
        if (entry.cycle >= 0) {
            list.AppendFormat(", \"cycle\": {}", entry.cycle);
        }

        list.Append("}");
    }

    list.Append("]}\n");
    StringBuilder<128> path(allocator);
    path.AppendFormat("{}/Program.sparkprogram.json", folder);
    return !list.HasFailed() && !path.HasFailed() && files.PutText(path.View(), list.View());
}

} // namespace rocks::test::script_game
