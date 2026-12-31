#include <AssetCommandlets/AssetIndexCommandlet.h>
#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetRuntime/AssetDiagnosticCode.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetIndexCache.h>
#include <AssetDatabase/TemporaryFiles.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Build/BuildInfo.h>
#include <Core/FileError.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringBuilder.h>
#include <HostConfig/HostSettings.h>
#include <Object/AssetId.h>
#include <Platform/File.h>

// asset-list·asset-index-verify 명령 구현이다(Docs/Design/AssetSystem 13절, 7.1절 13 — A2b).
// 색인·진단은 AssetDatabase AssetIndex가 맡고, 여기서는 인수·프로젝트 찾기·출력만 다룬다.
namespace rocks::commandlet_host {

namespace {

constexpr StringView ListName = "asset-list";
constexpr StringView VerifyName = "asset-index-verify";
constexpr StringView OrphansListName = "asset-orphans-list";
constexpr StringView RebuildName = "asset-index-rebuild";

constexpr StringView RebuildUsage =
    "usage: asset-index-rebuild [--project=<dir>] [--wait=<seconds>]\n"
    "  Take the project write lock, scan Content/ without the index cache, delete the\n"
    "  temporary files that interrupted saves left behind and write a fresh index cache\n"
    "  (Intermediate/AssetIndex.cache). Diagnostics go to standard error like\n"
    "  asset-index-verify; the summary line goes to standard output. Exits 0 even when\n"
    "  there are diagnostics (asset-index-verify checks); lock, IO and cache failures exit 1.\n";

constexpr StringView ListUsage =
    "usage: asset-list [--type=<Type>] [--under=<path>] [--mount=<Game|Engine|plugin>]\n"
    "                  [--project=<dir>] [--wait=<seconds>]\n"
    "  List the editor packages of every mount (/Game: the project Content/, /Engine: the\n"
    "  engine Content/, /<plugin>: the Content/ of an enabled plugin) in logical path order,\n"
    "  one line each:\n"
    "  '<logical path> <AssetId> <representative type id>'. --type=<Type> keeps the packages\n"
    "  whose representative asset is that class or derives from it (a type tool name).\n"
    "  --under=<path> keeps the packages below a logical directory (/Game, /Engine or\n"
    "  /Game/...). --mount keeps one mount. --project=<dir> picks the project; without it the\n"
    "  nearest '*.rocksproject' from the current directory up is used. --wait is accepted like\n"
    "  the other asset commands; listing takes no lock.\n";

constexpr StringView VerifyUsage =
    "usage: asset-index-verify [--project=<dir>] [--wait=<seconds>]\n"
    "  Scan Content/ and check the packages: invalid names, package checks, duplicate asset\n"
    "  ids and paths, missing dependencies and type mismatches. Each problem is one line\n"
    "  '<diagnostic code>: <path>: <description>' on standard error; the exit code is 1 when\n"
    "  there is any problem other than a warning (an orphaned import output is a warning).\n"
    "  --wait is accepted like the other asset commands; checking takes no lock.\n";

constexpr StringView OrphansListUsage =
    "usage: asset-orphans-list [--project=<dir>] [--wait=<seconds>]\n"
    "  List the orphaned import outputs: packages whose import record points at an owner that\n"
    "  is not in the project, has no import record of its own or does not list them. One line\n"
    "  '<path> <AssetId> owner <owner path|AssetId|missing>' each, in path order (an AssetId\n"
    "  when several packages share the owner id). Listing takes no lock.\n";

// "--이름=값" 옵션이다. 모르는 이름·같은 이름 두 번·값 없음·위치 인수는 사용법 오류다.
struct Options {
    StringView project;
    StringView under;
    StringView type;
    // 목록 마운트 거르기(Docs/Design/AssetSystem 4.7절 4·4.8절 6 — 마운트 이름, 대소문자 무시)다.
    // 비면 모든 마운트다. 있는 이름인지는 프로젝트를 연 뒤 FindMountOption이 본다.
    StringView mount;
    // 13절 공통 옵션 --wait=<초>(쓰기 잠금 대기)다. 읽기 명령은 잠금을 잡지 않으므로 형식(10진
    // 숫자)만 검사하고 쓰지 않는다.
    StringView wait;
    bool help = false;

    // allowUnder는 --under·--type·--mount를 받는지다(asset-list).
    bool Parse(Span<const StringView> args, bool allowUnder) noexcept {
        if (args.Size() == 1 && args[0] == "--help") {
            help = true;
            return true;
        }

        for (StringView argument : args) {
            StringView* slot = nullptr;
            StringView value;
            StringView* const slots[] = {&project, allowUnder ? &under : nullptr, &wait,
                                         allowUnder ? &type : nullptr,
                                         allowUnder ? &mount : nullptr};
            const StringView names[] = {"--project=", "--under=", "--wait=", "--type=", "--mount="};
            for (usize index = 0; index < sizeof(names) / sizeof(names[0]); ++index) {
                if (argument.StartsWith(names[index], StringComparison::CaseSensitive)) {
                    slot = slots[index];
                    value = StringView(argument.Data() + names[index].ByteCount(),
                                       argument.ByteCount() - names[index].ByteCount());
                }
            }

            if (slot == nullptr || !slot->IsEmpty() || value.IsEmpty()) {
                return false;
            }

            *slot = value;
        }

        for (char digit : wait) {
            if (digit < '0' || digit > '9') {
                return false;
            }
        }

        return true;
    }

    // --mount의 마운트를 찾아 out에 둔다(없으면 None — 모든 마운트). 모르는 이름이면 줄을 쓰고
    // failure에 종료 코드를 두고 거짓이다.
    bool FindMount(CommandletOutput& output, Allocator& allocator, const ProjectLayout& layout,
                   AssetMount& out, Result<int32>& failure) const noexcept {
        out = AssetMount::None;
        return mount.IsEmpty() ||
               FindMountOption(output, allocator, ListName, layout, mount, out, failure);
    }
};

// mount(None이면 모든 마운트)에 드는 항목을 한 줄씩 쓴다(`<논리 경로> <AssetId> <대표 타입 id>`).
Result<int32> WriteEntries(CommandletOutput& output, Allocator& allocator, AssetMount mount,
                           const Array<const AssetIndexEntry*>& entries) noexcept {
    for (const AssetIndexEntry* entry : entries) {
        if (mount != AssetMount::None && entry->mount != mount) {
            continue;
        }

        StringBuilder<LineBytes> line(allocator);
        if (auto formatted =
                line.TryAppendFormat("{} {} {}\n", entry->path.View(), entry->id, entry->type);
            !formatted) {
            return Result<int32>::Failure(formatted.Error());
        }

        if (auto written = Write(output, CommandletStream::Output, line.View(), 0); !written) {
            return written;
        }
    }

    return Result<int32>::Success(0);
}

// --type이 있는 목록이다: 에셋 타입을 등록하고 서비스(AssetService::List — 파생 포함)로 거른다.
Result<int32> ListByType(CommandletOutput& output, const AssetCommandContext& command,
                         const Options& options) noexcept {
    Allocator& allocator = *command.allocator;
    EditSession session(command);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenSession(output, allocator, ListName, options.project, command.engineDirectory,
                     options.wait, false, session, failure)) {
        return failure;
    }

    AssetMount mount = AssetMount::None;
    if (!options.FindMount(output, allocator, session.layout, mount, failure)) {
        return failure;
    }

    Array<const AssetIndexEntry*> entries(allocator);
    AssetDiagnostic diagnostic;
    if (auto listed = session.service->List(options.type, options.under, entries, &diagnostic);
        !listed) {
        if (listed.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(listed.Error());
        }

        if (diagnostic.code == AssetDiagnosticCode::InvalidPath) {
            return Fail(output, allocator, ListName, 1,
                        "InvalidPath: '{}' is not a logical directory", options.under);
        }

        // List의 NotFound(진단 None)는 --type 이름 찾기뿐이다(없는 디렉터리는 빈 목록이다).
        const bool unknownType =
            diagnostic.code == AssetDiagnosticCode::None && listed.Error() == ErrorCode::NotFound;
        const char* description = unknownType ? "unknown type"
                                  : diagnostic.code == AssetDiagnosticCode::TypeMismatch
                                      ? "not a class"
                                      : "failed";
        return Fail(output, allocator, ListName, 1, "{}: {}: {}",
                    diagnostic.code == AssetDiagnosticCode::None
                        ? ErrorCodeName(listed.Error())
                        : AssetDiagnosticName(diagnostic.code),
                    options.type, description);
    }

    return WriteEntries(output, allocator, mount, entries);
}

} // namespace

Result<int32> RunAssetListCommand(void* context, Span<const StringView> args,
                                  CommandletOutput& output) noexcept {
    const AssetCommandContext& command = *static_cast<const AssetCommandContext*>(context);
    Allocator& allocator = *command.allocator;
    Options options;
    if (!options.Parse(args, true)) {
        return Write(output, CommandletStream::Error, ListUsage, 2);
    }

    if (options.help) {
        return Write(output, CommandletStream::Output, ListUsage, 0);
    }

    if (!options.type.IsEmpty()) {
        return ListByType(output, command, options);
    }

    ProjectLayout layout(allocator);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenProject(output, allocator, ListName, options.project, command.engineDirectory, layout,
                     failure)) {
        return failure;
    }

    AssetMount mount = AssetMount::None;
    if (!options.FindMount(output, allocator, layout, mount, failure)) {
        return failure;
    }

    // 목록은 색인 캐시를 읽는다(쓰지 않는다 — 잠금을 잡지 않는 명령, 7.1절 16).
    AssetIndexCache cache(allocator);
    auto loaded = cache.Load(platform::PhysicalFileSystem(), layout, IndexReadOptions());
    if (!loaded) {
        return Result<int32>::Failure(loaded.Error());
    }

    ScanScheduler scan(allocator, command.workerLimit);
    AssetIndex index(allocator, layout, scan.Get());
    if (auto rebuilt = index.Rebuild(platform::PhysicalFileSystem(), IndexReadOptions(),
                                     loaded.Value() ? &cache : nullptr);
        !rebuilt) {
        if (rebuilt.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(rebuilt.Error());
        }

        return Fail(output, allocator, ListName, 1, "cannot scan '{}' ({})", layout.Root(),
                    ErrorCodeName(rebuilt.Error()));
    }

    // --under가 없으면 모든 마운트다(4.7절 4).
    Array<const AssetIndexEntry*> entries(allocator);
    if (auto listed = index.ListUnder(options.under, true, entries); !listed) {
        if (listed.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(listed.Error());
        }

        return Fail(output, allocator, ListName, 1, "InvalidPath: '{}' is not a logical directory",
                    options.under);
    }

    return WriteEntries(output, allocator, mount, entries);
}

Result<int32> RunAssetIndexVerifyCommand(void* context, Span<const StringView> args,
                                         CommandletOutput& output) noexcept {
    Allocator& allocator = *static_cast<Allocator*>(context);
    Options options;
    if (!options.Parse(args, false)) {
        return Write(output, CommandletStream::Error, VerifyUsage, 2);
    }

    if (options.help) {
        return Write(output, CommandletStream::Output, VerifyUsage, 0);
    }

    ProjectLayout layout(allocator);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenProject(output, allocator, VerifyName, options.project, StringView(), layout,
                     failure)) {
        return failure;
    }

    ScanScheduler scan(allocator);
    AssetIndex index(allocator, layout, scan.Get());
    if (auto rebuilt = index.Rebuild(platform::PhysicalFileSystem(), IndexReadOptions());
        !rebuilt) {
        if (rebuilt.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(rebuilt.Error());
        }

        return Fail(output, allocator, VerifyName, 1, "cannot scan '{}' ({})", layout.Root(),
                    ErrorCodeName(rebuilt.Error()));
    }

    // 타입 Registry 없이 대조한다(명령은 타입을 등록하지 않는다 — 파생 판정은 정확 일치).
    Array<AssetIndexDiagnostic> verified(allocator);
    if (auto checked = index.Verify(nullptr, verified); !checked) {
        return Result<int32>::Failure(checked.Error());
    }

    const Span<const AssetIndexDiagnostic> groups[] = {index.Diagnostics(), verified.View()};
    for (Span<const AssetIndexDiagnostic> group : groups) {
        for (const AssetIndexDiagnostic& diagnostic : group) {
            StringBuilder<LineBytes> line(allocator);
            if (auto formatted = AppendAssetIndexDiagnosticLine(line, layout, diagnostic);
                !formatted) {
                return Result<int32>::Failure(formatted.Error());
            }

            if (auto written = Write(output, CommandletStream::Error, line.View(), 1); !written) {
                return written;
            }
        }
    }

    // 경고(고아 출력)만이면 종료 0이다(13절).
    const usize problems = index.Diagnostics().Size() + verified.Size();
    bool errors = !index.Diagnostics().IsEmpty();
    for (const AssetIndexDiagnostic& diagnostic : verified) {
        errors = errors || !AssetIndexDiagnosticIsWarning(diagnostic);
    }

    StringBuilder<LineBytes> summary(allocator);
    if (auto formatted = summary.TryAppendFormat("{}: {} packages, {} diagnostics\n", VerifyName,
                                                 index.Count(), problems);
        !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    return Write(output, CommandletStream::Output, summary.View(), errors ? 1 : 0);
}

Result<int32> RunAssetOrphansListCommand(void* context, Span<const StringView> args,
                                         CommandletOutput& output) noexcept {
    Allocator& allocator = *static_cast<Allocator*>(context);
    Options options;
    if (!options.Parse(args, false)) {
        return Write(output, CommandletStream::Error, OrphansListUsage, 2);
    }

    if (options.help) {
        return Write(output, CommandletStream::Output, OrphansListUsage, 0);
    }

    ProjectLayout layout(allocator);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenProject(output, allocator, OrphansListName, options.project, StringView(), layout,
                     failure)) {
        return failure;
    }

    // 목록은 색인 캐시를 읽는다(쓰지 않는다 — 잠금을 잡지 않는 명령, asset-list와 같다).
    AssetIndexCache cache(allocator);
    auto loaded = cache.Load(platform::PhysicalFileSystem(), layout, IndexReadOptions());
    if (!loaded) {
        return Result<int32>::Failure(loaded.Error());
    }

    ScanScheduler scan(allocator);
    AssetIndex index(allocator, layout, scan.Get());
    if (auto rebuilt = index.Rebuild(platform::PhysicalFileSystem(), IndexReadOptions(),
                                     loaded.Value() ? &cache : nullptr);
        !rebuilt) {
        if (rebuilt.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(rebuilt.Error());
        }

        return Fail(output, allocator, OrphansListName, 1, "cannot scan '{}' ({})", layout.Root(),
                    ErrorCodeName(rebuilt.Error()));
    }

    Array<const AssetIndexEntry*> orphans(allocator);
    if (auto listed = index.Orphans(orphans); !listed) {
        return Result<int32>::Failure(listed.Error());
    }

    for (const AssetIndexEntry* orphan : orphans) {
        // owner: 색인에 하나면 그 경로, 같은 id가 둘 이상이면 AssetId, 없으면 missing.
        auto owner = index.FindById(orphan->importRecord.owner);
        StringBuilder<LineBytes> line(allocator);
        Result<void> formatted =
            owner ? line.TryAppendFormat("{} {} owner {}\n", orphan->path.View(), orphan->id,
                                         owner.Value()->path.View())
            : owner.Error() == ErrorCode::NotFound
                ? line.TryAppendFormat("{} {} owner missing\n", orphan->path.View(), orphan->id)
                : line.TryAppendFormat("{} {} owner {}\n", orphan->path.View(), orphan->id,
                                       orphan->importRecord.owner);
        if (!formatted) {
            return Result<int32>::Failure(formatted.Error());
        }

        if (auto written = Write(output, CommandletStream::Output, line.View(), 0); !written) {
            return written;
        }
    }

    return Result<int32>::Success(0);
}

Result<int32> RunAssetIndexRebuildCommand(void* context, Span<const StringView> args,
                                          CommandletOutput& output) noexcept {
    Allocator& allocator = *static_cast<Allocator*>(context);
    Options options;
    uint32 milliseconds = 0;
    if (!options.Parse(args, false) || !ParseWaitMilliseconds(options.wait, milliseconds)) {
        return Write(output, CommandletStream::Error, RebuildUsage, 2);
    }

    if (options.help) {
        return Write(output, CommandletStream::Output, RebuildUsage, 0);
    }

    ProjectLayout layout(allocator);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenProject(output, allocator, RebuildName, options.project, StringView(), layout,
                     failure)) {
        return failure;
    }

    AssetDatabaseLock lock;
    if (auto held = lock.Acquire(layout, milliseconds); !held) {
        return held.Error() == ErrorCode::Busy
                   ? Fail(output, allocator, RebuildName, 1,
                          "Busy: {}: the project is locked by another process; use "
                          "--wait=<seconds>",
                          layout.Root())
                   : Fail(output, allocator, RebuildName, 1, "{}: {}: cannot lock the project",
                          ErrorCodeName(held.Error()), layout.Root());
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    ScanScheduler scan(allocator);
    AssetIndex index(allocator, layout, scan.Get());
    if (auto rebuilt = index.Rebuild(files, IndexReadOptions()); !rebuilt) {
        if (rebuilt.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(rebuilt.Error());
        }

        return Fail(output, allocator, RebuildName, 1, "{}: {}: cannot scan the content directory",
                    ErrorCodeName(rebuilt.Error()), layout.Root());
    }

    usize removed = 0;
    Array<TemporaryFileFailure> failures(allocator);
    if (auto cleaned = DeleteTemporaryOrphans(files, layout, lock, removed, failures); !cleaned) {
        if (cleaned.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(cleaned.Error());
        }

        return Fail(output, allocator, RebuildName, 1, "{}: {}: cannot clean temporary files",
                    ErrorCodeName(cleaned.Error()), layout.Root());
    }

    for (const AssetIndexDiagnostic& diagnostic : index.Diagnostics()) {
        StringBuilder<LineBytes> line(allocator);
        if (auto formatted = AppendAssetIndexDiagnosticLine(line, layout, diagnostic); !formatted) {
            return Result<int32>::Failure(formatted.Error());
        }

        if (auto written = Write(output, CommandletStream::Error, line.View(), 0); !written) {
            return written;
        }
    }

    for (const TemporaryFileFailure& orphan : failures) {
        if (auto written =
                Fail(output, allocator, RebuildName, 0, "{}: {}: warning OrphanNotDeleted",
                     ErrorCodeName(orphan.error), orphan.path.View());
            !written) {
            return written;
        }
    }

    if (auto cached = WriteAssetIndexCache(files, layout, lock, index, IndexReadOptions());
        !cached) {
        if (cached.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(cached.Error());
        }

        return Fail(output, allocator, RebuildName, 1, "{}: {}: cannot write the index cache",
                    ErrorCodeName(cached.Error()), layout.IntermediateDirectory());
    }

    StringBuilder<LineBytes> summary(allocator);
    if (auto formatted = summary.TryAppendFormat(
            "{}: {} packages, {} diagnostics, {} orphans removed\n", RebuildName, index.Count(),
            index.Diagnostics().Size(), removed);
        !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    return Write(output, CommandletStream::Output, summary.View(), 0);
}

} // namespace rocks::commandlet_host
