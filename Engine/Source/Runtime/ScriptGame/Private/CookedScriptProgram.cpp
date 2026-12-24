#include <ScriptGame/CookedScriptProgram.h>

#include <AssetRuntime/CookedManifest.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include "ScriptGameAllocator.h"

// 게임이 읽을 Sparks 프로그램의 선택과 쿠킹한 묶음 읽기다(Docs/Design/SparksRelease.ko.md 5절).
namespace rocks {

namespace {

Result<ScriptProgramChoice> ChoiceFailure(ErrorCode error) noexcept {
    return Result<ScriptProgramChoice>::Failure(error);
}

Result<ScriptProgramChoice> Chosen(ScriptProgramPlace place) noexcept {
    ScriptProgramChoice choice;
    choice.place = place;
    return Result<ScriptProgramChoice>::Success(choice);
}

// 이 실행 파일이 돌릴 묶음의 뺀 코드를 고를 차례다. 두 코드가 다 있는 실행 파일은 빼지 않은 것만
// 돌린다.
sparks::CodeStrip PreferredStrip(const ScriptProgramQuery& query) noexcept {
    if (query.runsClient && !query.runsServer) {
        return sparks::CodeStrip::Server;
    }

    return query.runsServer && !query.runsClient ? sparks::CodeStrip::Client
                                                 : sparks::CodeStrip::None;
}

// 매니페스트에서 돌릴 묶음을 고른다. 묶음이 하나도 없으면 place가 None이다.
Result<ScriptProgramChoice> ChoosePack(const ScriptProgramQuery& query,
                                       StringBuilderBase& reason) noexcept {
    if (query.manifest == nullptr) {
        return Chosen(ScriptProgramPlace::None);
    }

    const sparks::CodeStrip preferred = PreferredStrip(query);
    const sparks::CodeStrip order[] = {preferred, sparks::CodeStrip::None};
    for (const sparks::CodeStrip strip : order) {
        const CookedManifestArtifact* row =
            query.manifest->FindArtifact(CookArtifactKind::ScriptProgram, CookedArtifactProjectName,
                                         CookedScriptProgramFormat(strip));
        if (row != nullptr) {
            ScriptProgramChoice choice;
            choice.place = ScriptProgramPlace::Pack;
            choice.pack = row;
            choice.strip = strip;
            return Result<ScriptProgramChoice>::Success(choice);
        }
    }

    bool any = false;
    for (const CookedManifestArtifact& row : query.manifest->Artifacts()) {
        if (row.kind == CookArtifactKind::ScriptProgram) {
            reason.Append(any ? ", " : "the cooked content has the Sparks program ");
            reason.Append(row.formatId.View());
            any = true;
        }
    }

    if (!any) {
        return Chosen(ScriptProgramPlace::None);
    }

    reason.Append(", but this executable needs ");
    if (preferred != sparks::CodeStrip::None) {
        reason.AppendFormat("{} or ", CookedScriptProgramFormat(preferred));
    }

    reason.AppendFormat("{}; cook again with the program list of this target",
                        CookedScriptProgramFormat(sparks::CodeStrip::None));
    return ChoiceFailure(ErrorCode::Unsupported);
}

Result<bool> ListExists(platform::FileSystem& files, StringView list,
                        StringBuilderBase& reason) noexcept {
    if (list.IsEmpty()) {
        reason.Append("script.program_file is empty and the executable path was not captured");
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    bool exists = false;
    if (const auto checked = files.FileExists(list.Data(), list.ByteCount(), exists); !checked) {
        const ErrorCode error = FileErrorCode(checked);
        reason.AppendFormat("{} could not be checked ({})", list, ErrorCodeName(error));
        return Result<bool>::Failure(error);
    }

    return Result<bool>::Success(exists);
}

} // namespace

StringView CookedScriptProgramFormat(sparks::CodeStrip strip) noexcept {
    switch (strip) {
    case sparks::CodeStrip::None:
        return CookedScriptProgramAll;
    case sparks::CodeStrip::Server:
        return CookedScriptProgramNoServer;
    case sparks::CodeStrip::Client:
        return CookedScriptProgramNoClient;
    }

    return CookedScriptProgramAll;
}

void AppendCookedScriptProgramName(StringBuilderBase& out, sparks::CodeStrip strip) noexcept {
    out.AppendFormat("{}-{}", CookedArtifactProjectName, CookedScriptProgramFormat(strip));
}

Result<ScriptProgramChoice> ChooseScriptProgram(platform::FileSystem& files,
                                                const ScriptProgramQuery& query,
                                                StringBuilderBase& reason) noexcept {
    if (query.configured) {
        if (!query.release) {
            return Chosen(ScriptProgramPlace::List);
        }

        reason.Append("script.program_file is set, but a release build reads the Sparks program "
                      "only from the cooked content");
        return ChoiceFailure(ErrorCode::InvalidArgument);
    }

    if (!query.release) {
        // 개발 중에는 방금 빌드한 목록이 먼저다(핫 리로드).
        auto exists = ListExists(files, query.list, reason);
        if (!exists) {
            return ChoiceFailure(exists.Error());
        }

        if (exists.Value()) {
            return Chosen(ScriptProgramPlace::List);
        }

        auto pack = ChoosePack(query, reason);
        // 둘 다 없으면 목록을 읽는 쪽이 스크립트 없는 게임으로 시작한다. 나중에 목록이 생기면 다시
        // 읽을 수 있다.
        return pack && pack.Value().place == ScriptProgramPlace::None
                   ? Chosen(ScriptProgramPlace::List)
                   : Move(pack);
    }

    auto pack = ChoosePack(query, reason);
    if (!pack || pack.Value().place == ScriptProgramPlace::Pack) {
        return pack;
    }

    auto exists = ListExists(files, query.list, reason);
    if (!exists) {
        return ChoiceFailure(exists.Error());
    }

    if (exists.Value()) {
        reason.AppendFormat("the cooked content has no Sparks program, but {} exists; cook again "
                            "with --sparks-program",
                            query.list);
        return ChoiceFailure(ErrorCode::NotFound);
    }

    return Chosen(ScriptProgramPlace::None);
}

Result<UniquePtr<ScriptProgram>> ReadCookedScriptProgram(platform::FileSystem& files,
                                                         StringView cookedRoot,
                                                         const ScriptProgramChoice& choice,
                                                         StringBuilderBase& reason) noexcept {
    const auto fail = [](ErrorCode error) noexcept {
        return Result<UniquePtr<ScriptProgram>>::Failure(error);
    };
    if (choice.place != ScriptProgramPlace::Pack || choice.pack == nullptr) {
        reason.Append("no cooked Sparks program was chosen");
        return fail(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = detail::ScriptGameAllocator();
    StringBuilder<256> path(allocator);
    path.AppendFormat("{}/", cookedRoot);
    if (auto built = AppendCookedArtifactPath(path, *choice.pack); !built) {
        return fail(built.Error());
    }

    if (path.HasFailed()) {
        return fail(ErrorCode::OutOfMemory);
    }

    Array<uint8> bytes(allocator);
    bool existed = false;
    if (auto read = ReadWholeFile(files, path.View(), choice.pack->bytes, bytes, existed);
        !read && read.Error() != ErrorCode::CapacityExceeded) {
        reason.AppendFormat("the cooked Sparks program {} could not be read ({})", path.View(),
                            ErrorCodeName(read.Error()));
        return fail(read.Error());
    } else if (!read || !existed || !CheckCookedArtifactFile(*choice.pack, bytes.View())) {
        // 행은 있는데 파일이 없는 것도 쿠킹 결과의 손상이다.
        reason.AppendFormat("the cooked Sparks program {} {}", path.View(),
                            read && !existed ? "is missing" : "does not match the cooked manifest");
        return fail(ErrorCode::CorruptData);
    }

    StringBuilder<32> name(allocator);
    AppendCookedScriptProgramName(name, choice.strip);
    auto program = ScriptProgram::LoadPack(bytes.View(), name.View(), reason);
    if (program && program.Value()->Strip() != choice.strip) {
        reason.AppendFormat("the cooked Sparks program {} was built as {}", path.View(),
                            CookedScriptProgramFormat(program.Value()->Strip()));
        return fail(ErrorCode::CorruptData);
    }

    return program;
}

} // namespace rocks
