#pragma once

#include "../../ScriptRuntime/Tests/ScriptRuntimeTestSupport.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/BytecodeFile.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// Sparks 프로그램 시험 폴더다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.111절 — ScriptGame 시험이
// 같이 쓴다): 실제 파일 시스템의 `rocks-<prefix>-<tag>-<pid>` 폴더에 목록
// (Program.sparkprogram.json)과 모듈 파일(`Modules/M<번호>.sparkc`)을 쓰고 소멸 때 지운다. 모듈은
// 호출자가 컴파일해 넘긴다.
namespace rocks::test::script_game {

// 목록 파일 이름이다(ScriptProgramHost가 읽는 경로의 끝).
constexpr StringView ProgramListName = "Program.sparkprogram.json";

struct ProgramFolderFiles {
    ProgramFolderFiles(const char* prefix, const char* tag) noexcept
        : listPath(allocator), lastBytes(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-%s-%s-%u", prefix, tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        char modulesFolder[FolderBytes];
        const int folderCount = snprintf(modulesFolder, sizeof(modulesFolder), "%s/Modules", root);
        made = rootBytes != 0 && rootBytes < sizeof(root) && folderCount > 0 &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), modulesFolder,
                                           static_cast<usize>(folderCount));
        listPath.AppendFormat("{}/{}", StringView(root, rootBytes), ProgramListName);
    }

    ~ProgramFolderFiles() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
        }
    }

    ProgramFolderFiles(const ProgramFolderFiles&) = delete;
    ProgramFolderFiles& operator=(const ProgramFolderFiles&) = delete;

    // 모듈 파일(`Modules/M<번호>.sparkc`)과 목록을 쓴다(목록 순은 modules 순, 묶음은 packages).
    // hashOf는 첫 모듈의 목록 hash를 바꾼다(섞인 읽기 장면).
    bool WriteProgram(Span<const sparks::BytecodeModule* const> modules,
                      Span<const uint8> hashOf) noexcept {
        StringBuilder<1024> list(allocator);
        list.Append("{\"format\": 1, ");
        if (!strip.IsEmpty()) {
            list.AppendFormat("\"strip\": \"{}\", ", strip);
        }

        if (!declarations.IsEmpty()) {
            StringBuilder<192> path(allocator);
            path.AppendFormat("{}/Modules/D.sparkdecl", StringView(root, rootBytes));
            char hex[ContentHash::HexBytes + 1];
            ContentHasher::Hash(declarations).ToHex(hex);
            list.AppendFormat("\"declarations\": {{\"file\": \"Modules/D.sparkdecl\", "
                              "\"fileHash\": \"{}\"}}, ",
                              StringView(hex, ContentHash::HexBytes));
            if (!WriteBytes(path.View(), declarations)) {
                return false;
            }
        }

        list.Append("\"modules\": [");
        Array<uint8> first(allocator);
        for (usize at = 0; at < modules.Size(); ++at) {
            const sparks::BytecodeModule& module = *modules[at];
            Array<uint8> bytes(allocator);
            if (!WriteBytecodeFile(module, bytes).IsOk()) {
                return script_runtime::FailWith("bytecode", "write");
            }

            StringBuilder<32> file(allocator);
            file.AppendFormat("Modules/M{}.sparkc", at);
            StringBuilder<192> modulePath(allocator);
            modulePath.AppendFormat("{}/{}", StringView(root, rootBytes), file.View());
            char hex[ContentHash::HexBytes + 1];
            ContentHasher::Hash(at == 0 && hashOf.Size() != 0 ? hashOf : bytes.View()).ToHex(hex);
            const StringView package = at < packages.Size() ? packages[at] : StringView("Game");
            list.AppendFormat("{}{{\"package\": \"{}\", \"path\": \"{}\", \"file\": \"{}\", "
                              "\"fileHash\": \"{}\"}}",
                              at == 0 ? "" : ", ", package, module.String(module.path), file.View(),
                              StringView(hex, ContentHash::HexBytes));
            if (!WriteBytes(modulePath.View(), bytes.View())) {
                return false;
            }

            if (at == 0) {
                first = Move(bytes);
            }
        }

        list.Append("]}\n");
        if (list.HasFailed() || !WriteList(list.View())) {
            return script_runtime::FailWith("list", "write");
        }

        // 다음 Write의 섞인 읽기 장면이 쓸 byte다(hash는 위에서 이미 셌다).
        lastBytes = Move(first);
        return true;
    }

    // 목록 자리에 text를 쓴다(깨진 목록).
    bool WriteList(StringView text) noexcept {
        return WriteBytes(
            listPath.View(),
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    }

    static bool WriteBytes(StringView path, Span<const uint8> bytes) noexcept {
        platform::File file;
        if (!file.Open(platform::PhysicalFileSystem(), path.Data(), path.ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return script_runtime::FailWith("open", path);
        }

        auto written = file.WriteAll(bytes.Data(), bytes.Size());
        return written.status && written.bytes == bytes.Size() && file.Close();
    }

    // 폴더 경로 버퍼 크기다(root와 "/Modules").
    static constexpr usize FolderBytes = 160;

    SystemAllocator allocator;
    StringBuilder<192> listPath;
    Array<uint8> lastBytes;
    // 다음 WriteProgram이 목록에 적을 뺀 코드(`server`·`client`)다. 비면 적지 않는다.
    StringView strip;
    // 다음 WriteProgram이 함께 쓸 선언 묶음(`.sparkdecl`)이다. 비면 적지 않는다.
    Span<const uint8> declarations;
    // 다음 WriteProgram이 모듈마다 적을 패키지 이름이다. 모자라면 "Game"이다.
    Span<const StringView> packages;
    char root[96]{};
    usize rootBytes = 0;
    bool made = false;
};

} // namespace rocks::test::script_game
