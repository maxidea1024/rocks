#include <PlumeCommandlets/PlumeRefreshStaticValuesCommandlet.h>

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetCooker/CookTargets.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <PlumeCook/PlumeRefreshRendererStaticValues.h>
#include <PlumeCook/PlumeSystemCook.h>

// plume-refresh-static-values
// 구현이다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.4.4절). 컴파일은
// PlumeSystemCookProcessor, 칸 맞추기는 PlumeRefreshRendererStaticValues가 맡고 여기서는
// 인수·잠금·출력·저장만 다룬다.
namespace rocks::commandlet_host {

namespace {

constexpr StringView RefreshUsage =
    "usage: plume-refresh-static-values <system path|AssetId>... [--apply]\n"
    "                                   [--project=<dir>] [--wait=<seconds>]\n"
    "  Compile each particle system as the cook does and compare the saved static values of\n"
    "  its renderers (resolvedStaticEnabled, and resolvedStaticValue of each sprite, ribbon and\n"
    "  mesh material static bool binding) with the compiled values. Each value that differs "
    "prints\n"
    "  '<system>: slot <n> renderer <n>: resolvedStaticEnabled <old> -> <new>' or\n"
    "  '<system>: slot <n> renderer <n> static bool <n>: resolvedStaticValue <old> -> <new>'.\n"
    "  --apply takes the project write lock, writes the compiled values and saves each changed\n"
    "  system (its cook tags are written again). Without --apply nothing changes.\n";

constexpr int32 RefreshFailed = 1;
constexpr int32 RefreshUsageError = 2;

// plume-refresh-static-values 인수다.
struct RefreshArgs {
    explicit RefreshArgs(Allocator& allocator) noexcept : systems(allocator) {
    }

    Array<StringView> systems;
    StringView project;
    StringView wait;
    bool apply = false;
    bool help = false;
};

// 인수를 읽는다(사용법 위반은 false, 할당 실패는 그 오류).
Result<bool> ParseRefresh(Span<const StringView> args, RefreshArgs& out) noexcept {
    if (args.Size() == 1 && args[0] == "--help") {
        out.help = true;
        return Result<bool>::Success(true);
    }

    bool projectSeen = false;
    bool waitSeen = false;
    for (StringView argument : args) {
        if (!argument.StartsWith("--", StringComparison::CaseSensitive)) {
            if (argument.IsEmpty()) {
                return Result<bool>::Success(false);
            }

            if (auto pushed = out.systems.TryPushBack(argument); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }

            continue;
        }

        if (argument == "--apply") {
            if (out.apply) {
                return Result<bool>::Success(false);
            }

            out.apply = true;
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

            if (*option.seen) {
                return Result<bool>::Success(false);
            }

            *option.slot = StringView(argument.Data() + option.prefix.ByteCount(),
                                      argument.ByteCount() - option.prefix.ByteCount());
            *option.seen = true;
            matched = true;
        }

        if (!matched) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(!out.systems.IsEmpty());
}

StringView StaticValueText(const Optional<bool>& value) noexcept {
    if (!value.HasValue()) {
        return "empty";
    }

    return value.Value() ? StringView("true") : StringView("false");
}

// 시스템 하나의 결과다.
struct RefreshSystemResult {
    usize changes = 0;
    bool saved = false;
    // 진단 줄을 썼다(종료 코드 1).
    bool failed = false;
};

// 시스템 하나를 컴파일하고 칸을 견주며(apply면 고치고 저장한다) 줄을 쓴다.
Result<void> RefreshSystem(CommandletOutput& output, EditSession& session,
                           const PlumeSystemCookProcessor& processor, StringView argument,
                           bool apply, RefreshSystemResult& result) noexcept {
    Allocator& allocator = *session.context->allocator;
    Result<int32> failure = Result<int32>::Success(RefreshFailed);
    AssetId id{};
    if (!ResolveAssetArgument(output, allocator, PlumeRefreshStaticValuesName, session, argument,
                              id, failure)) {
        if (!failure) {
            return Result<void>::Failure(failure.Error());
        }

        result.failed = true;
        return Result<void>::Success();
    }

    EditorPackageSet& set = session.service->Packages();
    AssetDiagnostic diagnostic;
    const auto fail = [&](ErrorCode error) noexcept -> Result<void> {
        if (error == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(error);
        }

        auto written = WriteFailure(output, allocator, PlumeRefreshStaticValuesName, argument,
                                    session.diagnostics, diagnostic, error);
        if (!written) {
            return Result<void>::Failure(written.Error());
        }

        result.failed = true;
        return Result<void>::Success();
    };

    auto package = set.Open(id, &session.warnings, &diagnostic);
    if (!package) {
        return fail(package.Error());
    }

    auto entry = session.service->Index().FindById(id);
    uint64 opens = 0;
    EditorDependencyOpener dependencies(set, opens);
    Array<CookDiagnostic> warnings(allocator);
    CookContext context;
    context.allocator = &allocator;
    context.registry = &set.Registry();
    context.access = set.Access();
    context.package = package.Value();
    context.entry = entry ? entry.Value() : nullptr;
    context.index = &session.service->Index();
    context.dependencies = &dependencies;
    context.failure = &diagnostic;
    context.warnings = &warnings;
    Array<uint8> format(allocator);
    const Result<void> compiledFormat = processor.Compile(context, format);
    // 컴파일 경고(PlumeSystemCompileWarning 등)는 성공·실패 모두 `<명령>: <코드>: <대상>: warning`
    // 줄로 쓴다.
    for (const CookDiagnostic& warning : warnings) {
        const char* code = warning.code != AssetDiagnosticCode::None
                               ? AssetDiagnosticName(warning.code)
                               : ErrorCodeName(warning.error);
        auto written = Fail(output, allocator, PlumeRefreshStaticValuesName, 0,
                            "{}: {}: warning (setting {})", code, argument, warning.setting);
        if (!written) {
            return Result<void>::Failure(written.Error());
        }
    }

    if (!compiledFormat) {
        return fail(compiledFormat.Error());
    }

    PlumeCompiledSystemData compiled;
    if (auto read = ReadPlumeCompiledSystemData(format.View(), compiled); !read) {
        diagnostic = AssetDiagnostic{};
        return fail(read.Error());
    }

    auto system = set.Registry().FindChild(set.Access(), package.Value(), "");
    if (!system) {
        diagnostic = AssetDiagnostic{};
        return fail(system.Error());
    }

    Array<PlumeRendererStaticValueChange> changes(allocator);
    if (auto refreshed = PlumeRefreshRendererStaticValues(set.Registry(), set.Access(),
                                                          system.Value(), compiled, apply, changes);
        !refreshed) {
        diagnostic = AssetDiagnostic{};
        return fail(refreshed.Error());
    }

    StringBuilder<LineBytes> text(allocator);
    for (const PlumeRendererStaticValueChange& change : changes) {
        const Result<void> formatted =
            change.binding < 0
                ? text.TryAppendFormat("{}: slot {} renderer {}: resolvedStaticEnabled {} -> {}\n",
                                       argument, change.slot, change.renderer,
                                       StaticValueText(change.before),
                                       StaticValueText(change.after))
                : text.TryAppendFormat(
                      "{}: slot {} renderer {} static bool {}: resolvedStaticValue {} -> {}\n",
                      argument, change.slot, change.renderer, change.binding,
                      StaticValueText(change.before), StaticValueText(change.after));
        if (!formatted) {
            return Result<void>::Failure(formatted.Error());
        }
    }

    if (!text.View().IsEmpty()) {
        auto written = Write(output, CommandletStream::Output, text.View(), 0);
        if (!written) {
            return Result<void>::Failure(written.Error());
        }
    }

    result.changes = changes.Size();
    if (!apply || changes.IsEmpty()) {
        return Result<void>::Success();
    }

    diagnostic = AssetDiagnostic{};
    if (auto saved =
            set.Save(id, session.lock, EditorSaveOptions{}, &session.warnings, &diagnostic);
        !saved) {
        return fail(saved.Error());
    }

    result.saved = true;
    return Result<void>::Success();
}

} // namespace

Result<int32> RunPlumeRefreshStaticValuesCommand(void* context, Span<const StringView> args,
                                                 CommandletOutput& output) noexcept {
    const AssetCommandContext& command = *static_cast<const AssetCommandContext*>(context);
    Allocator& allocator = *command.allocator;
    RefreshArgs parsed(allocator);
    auto valid = ParseRefresh(args, parsed);
    if (!valid) {
        return Result<int32>::Failure(valid.Error());
    }

    if (!valid.Value()) {
        return Write(output, CommandletStream::Error, RefreshUsage, RefreshUsageError);
    }

    if (parsed.help) {
        return Write(output, CommandletStream::Output, RefreshUsage, 0);
    }

    EditSession session(command);
    Result<int32> failure = Result<int32>::Success(RefreshFailed);
    if (!OpenSession(output, allocator, PlumeRefreshStaticValuesName, parsed.project,
                     command.engineDirectory, parsed.wait, parsed.apply, session, failure)) {
        return failure;
    }

    PlumeSystemCookProcessor processor(allocator);
    usize changes = 0;
    usize differing = 0;
    usize saved = 0;
    bool failed = false;
    for (StringView argument : parsed.systems) {
        RefreshSystemResult result;
        if (auto refreshed =
                RefreshSystem(output, session, processor, argument, parsed.apply, result);
            !refreshed) {
            return Result<int32>::Failure(refreshed.Error());
        }

        changes += result.changes;
        differing += result.changes != 0 ? 1 : 0;
        saved += result.saved ? 1 : 0;
        failed = failed || result.failed;
    }

    if (auto warned =
            WriteWarnings(output, allocator, PlumeRefreshStaticValuesName, session.warnings);
        !warned) {
        return warned;
    }

    StringBuilder<LineBytes> line(allocator);
    if (auto formatted = line.TryAppendFormat("{}: {} values differ in {} of {} systems",
                                              PlumeRefreshStaticValuesName, changes, differing,
                                              parsed.systems.Size());
        !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    if (parsed.apply) {
        if (auto formatted = line.TryAppendFormat(", saved {} systems", saved); !formatted) {
            return Result<int32>::Failure(formatted.Error());
        }
    }

    if (auto formatted = line.TryAppend("\n"); !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    if (auto written = Write(output, CommandletStream::Output, line.View(), 0); !written) {
        return written;
    }

    if (parsed.apply && saved != 0) {
        if (auto flushed = FlushCache(output, allocator, PlumeRefreshStaticValuesName, session);
            !flushed) {
            return flushed;
        }
    }

    return Result<int32>::Success(failed ? RefreshFailed : 0);
}

} // namespace rocks::commandlet_host
