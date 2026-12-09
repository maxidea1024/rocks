#include "ShellSelfTestProject.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Platform/File.h>

namespace rocks::editor {

namespace {

constexpr StringView SelfTestProjectFileName = "SelfTestProject.rocksproject";
constexpr StringView SelfTestContentDirectory = "Saved/RocksStrata/SelfTestProject/Content";
// 최소 프로젝트 기술자다(엔진 프로젝트 파일과 같은 필드 — 모듈 없음).
constexpr StringView SelfTestProjectText =
    "{\n"
    "  \"fileVersion\": 1,\n"
    "  \"engineVersion\": \"0.1\",\n"
    "  \"description\": \"Scratch project made by RocksStrata --self-test (recreated on every "
    "run)\",\n"
    "  \"modules\": []\n"
    "}\n";

} // namespace

Result<void> PrepareSelfTestProject(Allocator& allocator) noexcept {
    platform::FileSystem& files = platform::PhysicalFileSystem();
    const StringView directory = SelfTestProjectDirectory;
    bool exists = false;
    if (auto status = files.DirectoryExists(directory.Data(), directory.ByteCount(), exists);
        !status) {
        Log::Error(LogEditorFramework,
                   "The self-test project folder '{Path}' could not be read ({Error})", directory,
                   ErrorCodeName(FileErrorCode(status)));
        return Result<void>::Failure(FileErrorCode(status));
    }

    // 앞 실행의 임포트 결과·휴지통이 남지 않게 통째로 지운다.
    if (exists) {
        if (auto status =
                platform::DeleteDirectoryTree(files, directory.Data(), directory.ByteCount());
            !status) {
            Log::Error(LogEditorFramework,
                       "The previous self-test project '{Path}' could not be removed ({Error})",
                       directory, ErrorCodeName(FileErrorCode(status)));
            return Result<void>::Failure(FileErrorCode(status));
        }
    }

    const StringView content = SelfTestContentDirectory;
    if (auto status = platform::MakeDirectoryTree(files, content.Data(), content.ByteCount());
        !status) {
        Log::Error(LogEditorFramework,
                   "The self-test project folder '{Path}' could not be made ({Error})", content,
                   ErrorCodeName(FileErrorCode(status)));
        return Result<void>::Failure(FileErrorCode(status));
    }

    const StringView text = SelfTestProjectText;
    auto written = WriteFileAtomically(
        files, allocator, directory, SelfTestProjectFileName,
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    if (!written) {
        Log::Error(LogEditorFramework,
                   "The self-test project file '{Path}/{File}' could not be written ({Error})",
                   directory, SelfTestProjectFileName, ErrorCodeName(written.Error()));
        return Result<void>::Failure(written.Error());
    }

    Log::Info(LogEditorFramework, "The self-test runs on a fresh project at '{Path}'", directory);
    return Result<void>::Success();
}

} // namespace rocks::editor
