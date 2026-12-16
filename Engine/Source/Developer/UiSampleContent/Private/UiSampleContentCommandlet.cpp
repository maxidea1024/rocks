#include <UiSampleContent/UiSampleContentCommandlet.h>

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Platform/File.h>
#include <Core/Text/StringBuilder.h>
#include <UiSampleContent/SandboxHud.h>
#include <UiWidget/Core/WidgetAsset.generated.h>

// ui-sample-content 구현이다(Docs/Design/UiToolkit/51-Ut5Completion/51.05-Ug1Design.ko.md 51.5절
// "Sandbox HUD"). 패키지 만들기·저장은 에셋 서비스가 맡고 여기서는 인수·잠금·트리 짓기·출력만
// 다룬다.
namespace rocks::commandlet_host {

namespace {

constexpr StringView UiSampleContentName = "ui-sample-content";

constexpr StringView UiSampleContentUsage =
    "usage: ui-sample-content [--project=<dir>] [--replace] [--wait=<seconds>]\n"
    "  Take the project write lock and write the Sandbox HUD widget asset\n"
    "  /Game/Ui/W_SandboxHud with its fixed AssetId through the asset service. Prints\n"
    "  '<path> <AssetId>'. An existing package at the path fails with AlreadyExists;\n"
    "  --replace moves it to Saved/UiSampleContent/Trash (also while other packages\n"
    "  reference it - the id stays the same), writes it again and deletes the trash file.\n"
    "  If writing fails the original package is restored. Aliases that point to the\n"
    "  path are removed by the move and are not restored. A file with the fixed id at\n"
    "  another path fails with DuplicateAssetId; move or delete it first.\n";

// --replace가 원본을 옮기는 휴지통 디렉터리다(프로젝트 Saved 아래 — 같은 볼륨이어야 옮길 수 있다).
constexpr StringView UiSampleContentTrash = "/UiSampleContent/Trash";

// ui-sample-content 인수다.
struct UiSampleContentArgs {
    StringView project;
    StringView wait;
    bool replace = false;
    bool help = false;
};

// 인수를 읽는다(사용법 위반은 false — 모르는 인수·같은 옵션 둘·잘못된 --wait=).
bool ParseUiSampleContent(Span<const StringView> args, UiSampleContentArgs& out) noexcept {
    if (args.Size() == 1 && args[0] == "--help") {
        out.help = true;
        return true;
    }

    bool projectSeen = false;
    bool waitSeen = false;
    for (StringView argument : args) {
        if (argument == "--replace") {
            if (out.replace) {
                return false;
            }

            out.replace = true;
            continue;
        }

        struct Option {
            StringView prefix;
            StringView* slot;
            bool* seen;
        };

        const Option options[] = {{"--project=", &out.project, &projectSeen},
                                  {"--wait=", &out.wait, &waitSeen}};
        bool matched = false;
        for (const Option& option : options) {
            if (!argument.StartsWith(option.prefix, StringComparison::CaseSensitive)) {
                continue;
            }

            const StringView value(argument.Data() + option.prefix.ByteCount(),
                                   argument.ByteCount() - option.prefix.ByteCount());
            if (*option.seen || value.IsEmpty()) {
                return false;
            }

            *option.slot = value;
            *option.seen = true;
            matched = true;
            break;
        }

        if (!matched) {
            return false;
        }
    }

    uint32 milliseconds = 0;
    return out.wait.IsEmpty() || ParseWaitMilliseconds(out.wait, milliseconds);
}

// --replace: 경로에 패키지가 있으면 휴지통으로 옮긴다(없으면 trashFile이 빈 채 성공). 참조자가
// 있어도 옮긴다(force) — 같은 고정 id로 다시 쓰므로 참조가 그대로 이어진다. 이 경로를 가리키는
// 별칭은 지워지고 그 수를 aliases에 둔다(경고 줄은 여기서 쓴다). 실패하면 줄을 쓰고 failure에
// 종료 코드를 둔다.
bool MoveExistingHudToTrash(CommandletOutput& output, Allocator& allocator, EditSession& session,
                            const LogicalPath& path, String& trashFile, usize& aliases,
                            Result<int32>& failure) noexcept {
    if (!session.service->Index().FindByPath(path)) {
        return true;
    }

    String trash(allocator);
    if (auto appended = trash.TryAppend(session.layout.SavedDirectory()); !appended) {
        failure = Result<int32>::Failure(appended.Error());
        return false;
    }

    if (auto appended = trash.TryAppend(UiSampleContentTrash); !appended) {
        failure = Result<int32>::Failure(appended.Error());
        return false;
    }

    AssetDiagnostic diagnostic;
    AssetDeleteResult result(allocator);
    auto moved =
        session.service->DeleteToTrash(session.lock, ui::SandboxHudPath, true, trash.View(), result,
                                       &session.warnings, &diagnostic);
    // 옮기기 경고(지운 별칭 등)는 여기서 쓰고 비운다(저장 경고와 섞지 않는다).
    if (auto warned = WriteWarnings(output, allocator, UiSampleContentName, session.warnings);
        !warned) {
        failure = Move(warned);
        return false;
    }

    session.warnings.Clear();
    if (!moved) {
        failure = WriteFailure(output, allocator, UiSampleContentName, ui::SandboxHudPath,
                               session.diagnostics, diagnostic, moved.Error());
        return false;
    }

    trashFile = Move(result.trashFile);
    aliases = result.aliases;
    return true;
}

// 새 패키지를 만들고 트리를 지어 저장한다. 실패하면 줄을 쓰고 종료 코드(1)를 돌려준다. 저장 전에
// 실패하면 파일은 생기지 않는다(파일은 첫 Save가 만든다) — 저장하지 않은 새 패키지만 집합에 남는다.
Result<int32> WriteHudPackage(CommandletOutput& output, Allocator& allocator, EditSession& session,
                              const LogicalPath& path, SandboxHudBuildFunction build) noexcept {
    EditorPackageSet& set = session.service->Packages();
    AssetDiagnostic diagnostic;
    auto package =
        set.Create(path, GeneratedType<ui::WidgetAsset>::Id(), ui::SandboxHudAssetId, &diagnostic);
    if (!package) {
        return WriteFailure(output, allocator, UiSampleContentName, ui::SandboxHudPath,
                            session.diagnostics, diagnostic, package.Error());
    }

    // 대표 에셋은 패키지의 이름 없는 자식이다(EditorPackageSet::Create). 새 패키지는 이미 dirty다.
    auto asset = set.Registry().FindChild(set.Access(), package.Value(), StringView());
    if (!asset) {
        return Fail(output, allocator, UiSampleContentName, 1, "{}: {}: no widget asset",
                    ErrorCodeName(asset.Error()), ui::SandboxHudPath);
    }

    if (auto built = build(set.Registry(), asset.Value()); !built) {
        if (built.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(built.Error());
        }

        return Fail(output, allocator, UiSampleContentName, 1, "{}: {}: failed to build the HUD",
                    ErrorCodeName(built.Error()), ui::SandboxHudPath);
    }

    auto saved = set.Save(ui::SandboxHudAssetId, session.lock, EditorSaveOptions{},
                          &session.warnings, &diagnostic);
    if (auto warned = WriteWarnings(output, allocator, UiSampleContentName, session.warnings);
        !warned) {
        return warned;
    }

    if (!saved) {
        return WriteFailure(output, allocator, UiSampleContentName, ui::SandboxHudPath,
                            session.diagnostics, diagnostic, saved.Error());
    }

    return Result<int32>::Success(0);
}

// 다시 쓰기에 실패한 뒤 휴지통의 원본을 제자리로 되돌린다. 저장하지 않은 새 패키지가 남았으면 먼저
// 닫는다(Delete는 그런 패키지를 닫기만 한다 — 없으면 NotFound). 되돌리면 written(실패 코드·오류)을
// 그대로 돌려주고, 되돌리지 못하면 진단 줄과 휴지통 파일 경로를 알리고 1이다. 옮길 때 지운 별칭
// (aliases개)은 되살리지 않는다(AssetService::Restore 규칙) — 되돌림 줄에 그 수를 적는다.
Result<int32> RestoreHud(CommandletOutput& output, Allocator& allocator, EditSession& session,
                         StringView trashFile, usize aliases, Result<int32> written) noexcept {
    AssetDeleteResult closed(allocator);
    auto close =
        session.service->Delete(session.lock, ui::SandboxHudPath, true, closed, nullptr, nullptr);
    AssetDiagnostic diagnostic;
    AssetRestoreResult restored(allocator);
    auto restore = close || close.Error() == ErrorCode::NotFound
                       ? session.service->Restore(session.lock, trashFile, ui::SandboxHudPath,
                                                  restored, &diagnostic)
                       : Result<void>::Failure(close.Error());
    if (!restore) {
        // 새 패키지를 닫지 못했으면 그 원인을 따로 쓴다(되돌리기 진단은 비어 있다).
        if (!close && close.Error() != ErrorCode::NotFound) {
            auto line = Fail(output, allocator, UiSampleContentName, 1,
                             "{}: {}: the replacement package could not be removed",
                             ErrorCodeName(close.Error()), ui::SandboxHudPath);
            if (!line) {
                return line;
            }
        } else {
            // 앞선 대입 진단(session.diagnostics)이 되돌리기 원인을 가리지 않게 빈 진단을
            // 넘긴다(WriteFailure는 대입 진단이 있으면 그것만 쓴다).
            const reflection_text::TextDiagnostics none(allocator);
            if (auto reported = WriteFailure(output, allocator, UiSampleContentName,
                                             ui::SandboxHudPath, none, diagnostic, restore.Error());
                !reported) {
                return reported;
            }
        }

        return Fail(output, allocator, UiSampleContentName, 1,
                    "{}: the original package could not be restored; it is at {}",
                    ui::SandboxHudPath, trashFile);
    }

    auto line = aliases == 0 ? Fail(output, allocator, UiSampleContentName, 0,
                                    "{}: restored the original package", ui::SandboxHudPath)
                             : Fail(output, allocator, UiSampleContentName, 0,
                                    "{}: restored the original package ({} removed aliases are not "
                                    "restored)",
                                    ui::SandboxHudPath, aliases);
    if (!line) {
        return line;
    }

    return written;
}

} // namespace

Result<int32> RunUiSampleContentCommand(void* context, Span<const StringView> args,
                                        CommandletOutput& output) noexcept {
    return RunUiSampleContentCommandWith(context, args, output, &ui::BuildSandboxHud);
}

Result<int32> RunUiSampleContentCommandWith(void* context, Span<const StringView> args,
                                            CommandletOutput& output,
                                            SandboxHudBuildFunction build) noexcept {
    if (build == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetCommandContext& command = *static_cast<const AssetCommandContext*>(context);
    Allocator& allocator = *command.allocator;
    UiSampleContentArgs parsed;
    if (!ParseUiSampleContent(args, parsed)) {
        return Write(output, CommandletStream::Error, UiSampleContentUsage, 2);
    }

    if (parsed.help) {
        return Write(output, CommandletStream::Output, UiSampleContentUsage, 0);
    }

    auto path = ParseLogicalPath(allocator, ui::SandboxHudPath);
    if (!path) {
        return Result<int32>::Failure(path.Error());
    }

    EditSession session(command);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenSession(output, allocator, UiSampleContentName, parsed.project,
                     command.engineDirectory, parsed.wait, true, session, failure)) {
        return failure;
    }

    String trashFile(allocator);
    usize aliases = 0;
    if (parsed.replace && !MoveExistingHudToTrash(output, allocator, session, path.Value(),
                                                  trashFile, aliases, failure)) {
        return failure;
    }

    auto written = WriteHudPackage(output, allocator, session, path.Value(), build);
    if (!written || written.Value() != 0) {
        return trashFile.IsEmpty() ? Move(written)
                                   : RestoreHud(output, allocator, session, trashFile.View(),
                                                aliases, Move(written));
    }

    // 다시 쓰기가 끝났으니 휴지통 원본을 지운다. 남으면 다음 --replace가 같은 이름 때문에
    // 실패하므로 경고 줄로 알린다(새 패키지는 이미 저장됐다).
    if (!trashFile.IsEmpty()) {
        const platform::FileStatus removed =
            platform::PhysicalFileSystem().Delete(trashFile.View().Data(), trashFile.ByteCount());
        if (!removed) {
            if (auto line =
                    Fail(output, allocator, UiSampleContentName, 0,
                         "warning: {}: the replaced package stays at {} (file code {}, native {})",
                         ui::SandboxHudPath, trashFile.View(), static_cast<uint32>(removed.code),
                         removed.nativeError);
                !line) {
                return line;
            }
        }
    }

    StringBuilder<LineBytes> line(allocator);
    if (auto formatted = line.TryAppendFormat("{} {}\n", ui::SandboxHudPath, ui::SandboxHudAssetId);
        !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    if (auto lineWritten = Write(output, CommandletStream::Output, line.View(), 0); !lineWritten) {
        return lineWritten;
    }

    return FlushCache(output, allocator, UiSampleContentName, session);
}

} // namespace rocks::commandlet_host
