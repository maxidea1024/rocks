#include <UiSampleContent/UiSampleContentCommandlet.h>

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Text/StringBuilder.h>
#include <UiSampleContent/SandboxHud.h>
#include <UiWidget/Core/WidgetAsset.generated.h>

// ui-sample-content 구현이다(Docs/Design/UiToolkit/51-Ut5Completion.ko.md 51.5절 "Sandbox HUD").
// 패키지 만들기·저장은 에셋 서비스가 맡고 여기서는 인수·잠금·트리 짓기·출력만 다룬다.
namespace rocks::commandlet_host {

namespace {

constexpr StringView UiSampleContentName = "ui-sample-content";

constexpr StringView UiSampleContentUsage =
    "usage: ui-sample-content [--project=<dir>] [--replace] [--wait=<seconds>]\n"
    "  Take the project write lock and write the Sandbox HUD widget asset\n"
    "  /Game/Ui/W_SandboxHud with its fixed AssetId through the asset service. Prints\n"
    "  '<path> <AssetId>'. An existing package at the path fails with AlreadyExists;\n"
    "  --replace deletes it first (refused while other packages reference it) and writes\n"
    "  it again with the same id.\n";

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

// --replace: 경로에 패키지가 있으면 지운다(없으면 아무것도 하지 않는다). 실패하면 줄을 쓰고
// failure에 종료 코드를 둔다.
bool DeleteExistingHud(CommandletOutput& output, Allocator& allocator, EditSession& session,
                       const LogicalPath& path, Result<int32>& failure) noexcept {
    if (!session.service->Index().FindByPath(path)) {
        return true;
    }

    AssetDiagnostic diagnostic;
    AssetDeleteResult result(allocator);
    auto deleted = session.service->Delete(session.lock, ui::SandboxHudPath, false, result,
                                           &session.warnings, &diagnostic);
    // 지우기를 막은 참조자다(UE처럼 참조가 남은 에셋은 강제 없이 지우지 않는다).
    for (usize index = 0; index < result.referencerIds.Size(); ++index) {
        auto written = Fail(
            output, allocator, UiSampleContentName, 0, "ReferencedBy: {}: {} references {}",
            result.referencerPaths[index].View(), result.referencerIds[index], ui::SandboxHudPath);
        if (!written) {
            failure = Move(written);
            return false;
        }
    }

    // 지우기 경고(지운 별칭 등)는 여기서 쓰고 비운다(저장 경고와 섞지 않는다).
    if (auto warned = WriteWarnings(output, allocator, UiSampleContentName, session.warnings);
        !warned) {
        failure = Move(warned);
        return false;
    }

    session.warnings.Clear();
    if (!deleted) {
        failure = WriteFailure(output, allocator, UiSampleContentName, ui::SandboxHudPath,
                               session.diagnostics, diagnostic, deleted.Error());
        return false;
    }

    return true;
}

} // namespace

Result<int32> RunUiSampleContentCommand(void* context, Span<const StringView> args,
                                        CommandletOutput& output) noexcept {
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

    if (parsed.replace && !DeleteExistingHud(output, allocator, session, path.Value(), failure)) {
        return failure;
    }

    EditorPackageSet& set = session.service->Packages();
    AssetDiagnostic diagnostic;
    auto package = set.Create(path.Value(), GeneratedType<ui::WidgetAsset>::Id(),
                              ui::SandboxHudAssetId, &diagnostic);
    if (!package) {
        return WriteFailure(output, allocator, UiSampleContentName, ui::SandboxHudPath,
                            session.diagnostics, diagnostic, package.Error());
    }

    // 대표 에셋은 패키지의 이름 없는 자식이다(EditorPackageSet::Create).
    auto asset = set.Registry().FindChild(set.Access(), package.Value(), StringView());
    if (!asset) {
        return Fail(output, allocator, UiSampleContentName, 1, "{}: {}: no widget asset",
                    ErrorCodeName(asset.Error()), ui::SandboxHudPath);
    }

    if (auto built = ui::BuildSandboxHud(set.Registry(), asset.Value()); !built) {
        if (built.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(built.Error());
        }

        return Fail(output, allocator, UiSampleContentName, 1, "{}: {}: failed to build the HUD",
                    ErrorCodeName(built.Error()), ui::SandboxHudPath);
    }

    if (auto dirty = set.MarkDirty(ui::SandboxHudAssetId); !dirty) {
        return Result<int32>::Failure(dirty.Error());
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

    StringBuilder<LineBytes> line(allocator);
    if (auto formatted = line.TryAppendFormat("{} {}\n", ui::SandboxHudPath, ui::SandboxHudAssetId);
        !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    if (auto written = Write(output, CommandletStream::Output, line.View(), 0); !written) {
        return written;
    }

    return FlushCache(output, allocator, UiSampleContentName, session);
}

} // namespace rocks::commandlet_host
