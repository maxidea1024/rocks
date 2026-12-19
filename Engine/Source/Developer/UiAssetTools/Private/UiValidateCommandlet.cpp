#include "WidgetDiagnosticLine.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <UiAssetTools/EditorPackageWidgetAssetSource.h>
#include <UiAssetTools/UiValidateCommandlet.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>

// validate --ui 구현이다(Docs/Design/UiToolkit/51-Ut5Completion/51.09-Ug5Design.ko.md "검증 명령").
namespace rocks::commandlet_host {

namespace {

constexpr StringView ValidateName = "validate";

constexpr StringView ValidateUsage =
    "usage: validate --ui [--project=<dir>] [--wait=<seconds>] [<path>...]\n"
    "  Open the project for reading and compile every widget asset (or the given\n"
    "  packages) with the WidgetAsset::Compile rules, resolving list entry widget\n"
    "  assets the way the game does. Each failure prints\n"
    "  'validate: RUI<code>: <path>: <name>[: slot <name>][: widget <guid>][: field\n"
    "  <guid>]' to standard error; the summary 'validate: <n> widget assets, <m>\n"
    "  failed[, <k> skipped]' goes to standard output. Assets with event bindings (or\n"
    "  list entries with event bindings) are skipped (the game event catalog is not\n"
    "  loaded). Exit code 1 when an asset fails.\n";

struct ValidateArgs {
    StringView project;
    StringView wait;
    Array<StringView> paths;
    bool ui = false;
    bool help = false;

    explicit ValidateArgs(Allocator& allocator) noexcept : paths(allocator) {
    }
};

// 인수를 읽는다(사용법 위반은 false — --ui 없음, 모르는 옵션, 같은 옵션 둘, 잘못된 --wait=).
bool ParseValidate(Span<const StringView> args, ValidateArgs& out) noexcept {
    if (args.Size() == 1 && args[0] == "--help") {
        out.help = true;
        return true;
    }

    bool projectSeen = false;
    bool waitSeen = false;
    for (StringView argument : args) {
        if (argument == "--ui") {
            if (out.ui) {
                return false;
            }

            out.ui = true;
            continue;
        }

        if (argument.StartsWith("--project=", StringComparison::CaseSensitive) ||
            argument.StartsWith("--wait=", StringComparison::CaseSensitive)) {
            const bool project = argument.StartsWith("--project=", StringComparison::CaseSensitive);
            const StringView prefix = project ? StringView("--project=") : StringView("--wait=");
            const StringView value(argument.Data() + prefix.ByteCount(),
                                   argument.ByteCount() - prefix.ByteCount());
            bool& seen = project ? projectSeen : waitSeen;
            if (seen || value.IsEmpty()) {
                return false;
            }

            seen = true;
            (project ? out.project : out.wait) = value;
            continue;
        }

        if (argument.StartsWith("--", StringComparison::CaseSensitive) ||
            !out.paths.TryPushBack(argument)) {
            return false;
        }
    }

    uint32 milliseconds = 0;
    return out.ui && (out.wait.IsEmpty() || ParseWaitMilliseconds(out.wait, milliseconds));
}

// 검사할 에셋 하나다.
struct ValidateTarget {
    AssetId id;
    StringView path;
};

} // namespace

Result<int32> RunUiValidateCommand(void* context, Span<const StringView> args,
                                   CommandletOutput& output) noexcept {
    const AssetCommandContext& command = *static_cast<const AssetCommandContext*>(context);
    Allocator& allocator = *command.allocator;
    ValidateArgs parsed(allocator);
    if (!ParseValidate(args, parsed)) {
        return Write(output, CommandletStream::Error, ValidateUsage, 2);
    }

    if (parsed.help) {
        return Write(output, CommandletStream::Output, ValidateUsage, 0);
    }

    EditSession session(command);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenSession(output, allocator, ValidateName, parsed.project, command.engineDirectory,
                     parsed.wait, false, session, failure)) {
        return failure;
    }

    // 대상: 경로가 없으면 색인의 모든 WidgetAsset(파생 형식 포함), 있으면 그 패키지들.
    const AssetIndex& index = session.service->Index();
    const TypeId widgetType = TypeIdOf<ui::WidgetAsset>();
    const auto isWidget = [&](TypeId type) noexcept {
        auto lease = session.types.Types().Acquire(type);
        return lease && lease.Value().IsA(widgetType);
    };
    Array<ValidateTarget> targets(allocator);
    if (parsed.paths.IsEmpty()) {
        for (usize at = 0; at < index.Count(); ++at) {
            const AssetIndexEntry& entry = index.At(at);
            if (isWidget(entry.type)) {
                if (auto added = targets.TryPushBack({entry.id, entry.path.View()}); !added) {
                    return Result<int32>::Failure(added.Error());
                }
            }
        }
    } else {
        for (const StringView text : parsed.paths) {
            auto path = ParseLogicalPath(allocator, text);
            if (!path) {
                return Fail(output, allocator, ValidateName, 1,
                            "InvalidPath: {}: not a logical path", text);
            }

            auto found = index.FindByPath(path.Value());
            if (!found) {
                return Fail(output, allocator, ValidateName, 1, "{}: {}: no package at the path",
                            ErrorCodeName(found.Error()), text);
            }

            if (!isWidget(found.Value()->type)) {
                return Fail(output, allocator, ValidateName, 1,
                            "TypeMismatch: {}: the package is not a widget asset", text);
            }

            if (auto added = targets.TryPushBack({found.Value()->id, found.Value()->path.View()});
                !added) {
                return Result<int32>::Failure(added.Error());
            }
        }
    }

    EditorPackageSet& set = session.service->Packages();
    ui_asset_tools::EditorPackageWidgetAssetSource source(set, &session.warnings);
    ui::WidgetTemplateLibrary library(source, allocator);
    usize failed = 0;
    usize skipped = 0;
    for (const ValidateTarget& target : targets) {
        AssetDiagnostic opening;
        auto package = set.Open(target.id, &session.warnings, &opening);
        if (!package) {
            if (auto line = WriteFailure(output, allocator, ValidateName, target.path,
                                         session.diagnostics, opening, package.Error());
                !line) {
                return line;
            }

            ++failed;
            continue;
        }

        // 라이브러리로 만든다 — 목록 엔트리 에셋을 런타임과 같은 규칙으로 푼다(RUI1020·RUI1021).
        ui::WidgetCompileDiagnostic diagnostic(allocator);
        ErrorCode error = ErrorCode::None;
        if (auto made = library.FindOrCompile(target.id, &diagnostic); !made) {
            error = made.Error();
        }

        if (error == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(error);
        }

        // 이벤트 결합은 게임 모듈의 이벤트 카탈로그가 있어야 검사된다. 엔트리 에셋의 결합이면
        // 화면의 RUI1020 NotReady이고 원인 코드가 없다(엔트리의 다른 NotReady 실패는 원인 코드가
        // 있어 실패로 쓴다). 건너뛴 화면은 남은 엔트리를 검사하지 않는다(한 에셋에 첫 실패 하나).
        const bool waitsForEvents = diagnostic.code == ui::WidgetCompileDiagnosticCode::None;
        const bool entryWaitsForEvents =
            diagnostic.code == ui::WidgetCompileDiagnosticCode::ListEntryInvalid &&
            diagnostic.entryCode == ui::WidgetCompileDiagnosticCode::None;
        if (error == ErrorCode::NotReady && (waitsForEvents || entryWaitsForEvents)) {
            ++skipped;
            const StringView why = waitsForEvents
                                       ? StringView("event bindings need the game event catalog")
                                       : StringView("a list entry's event bindings need the game "
                                                    "event catalog");
            if (auto line =
                    Fail(output, allocator, ValidateName, 0, "{}: skipped ({})", target.path, why);
                !line) {
                return line;
            }

            continue;
        }

        if (error != ErrorCode::None) {
            ++failed;
            StringBuilder<LineBytes> line(allocator);
            auto appended = ui_asset_tools::AppendWidgetDiagnostic(line, ValidateName, target.path,
                                                                   error, diagnostic);
            if (appended) {
                appended = line.TryAppend("\n");
            }

            if (!appended) {
                return Result<int32>::Failure(appended.Error());
            }

            if (auto written = Write(output, CommandletStream::Error, line.View(), 1); !written) {
                return written;
            }
        }
    }

    // 패키지를 열며 모은 편집 경고(제외된 의존 등)를 쓴다 — 진단 코드 없는 Compile 실패의 원인일
    // 수 있다(asset-info와 같은 꼴).
    if (auto warned = WriteWarnings(output, allocator, ValidateName, session.warnings); !warned) {
        return warned;
    }

    session.warnings.Clear();
    StringBuilder<LineBytes> summary(allocator);
    auto formatted = summary.TryAppendFormat("{}: {} widget assets, {} failed", ValidateName,
                                             targets.Size(), failed);
    if (formatted && skipped != 0) {
        formatted = summary.TryAppendFormat(", {} skipped", skipped);
    }

    if (formatted) {
        formatted = summary.TryAppend("\n");
    }

    if (!formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    return Write(output, CommandletStream::Output, summary.View(), failed == 0 ? 0 : 1);
}

} // namespace rocks::commandlet_host
