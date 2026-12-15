#include <AssetCommandlets/LevelDataCommandlet.h>

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssetsEditor/LevelEditing.h>

// level-data-drop 구현이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.3절 열기 5). 대조와
// 버리기는 LevelAssetsEditor가 맡고 여기서는 인수·잠금·출력만 다룬다.
namespace rocks::commandlet_host {

namespace {

constexpr StringView LevelDataDropName = "level-data-drop";

constexpr StringView LevelDataDropUsage =
    "usage: level-data-drop <level path|AssetId> (--mismatched | --entity=<Guid> "
    "--path=<subPath>)\n"
    "                       [--project=<dir>] [--wait=<seconds>]\n"
    "  Take the project write lock, drop component data rows of the level package and save it.\n"
    "  --mismatched drops every row that does not match its object when the level opens (no\n"
    "  object, another type, no native edit data hook, unreadable data, rejected data); a level\n"
    "  with such rows opens read-only. --entity= and --path= name one row (an empty --path= is\n"
    "  the actor itself). Each dropped row prints '<entity> '<path>''. Rows on objects whose\n"
    "  types this process does not register are kept and counted in an UncheckedRows warning.\n"
    "  Close the level in the editor first and open it again afterwards.\n";

// level-data-drop 인수다.
struct LevelDataDropArgs {
    StringView project;
    StringView wait;
    StringView level;
    StringView entity;
    StringView path;
    bool mismatched = false;
    bool hasEntity = false;
    bool hasPath = false;
    bool help = false;
};

// 인수를 읽는다(사용법 위반은 false).
bool ParseLevelDataDrop(Span<const StringView> args, LevelDataDropArgs& out) noexcept {
    if (args.Size() == 1 && args[0] == "--help") {
        out.help = true;
        return true;
    }

    for (StringView argument : args) {
        if (!argument.StartsWith("--", StringComparison::CaseSensitive)) {
            if (argument.IsEmpty() || !out.level.IsEmpty()) {
                return false;
            }

            out.level = argument;
            continue;
        }

        if (argument == "--mismatched") {
            if (out.mismatched) {
                return false;
            }

            out.mismatched = true;
            continue;
        }

        struct Option {
            StringView prefix;
            StringView* slot;
            bool* seen;
        };

        bool projectSeen = !out.project.IsEmpty();
        bool waitSeen = !out.wait.IsEmpty();
        const Option options[] = {{"--project=", &out.project, &projectSeen},
                                  {"--wait=", &out.wait, &waitSeen},
                                  {"--entity=", &out.entity, &out.hasEntity},
                                  {"--path=", &out.path, &out.hasPath}};
        bool matched = false;
        for (const Option& option : options) {
            if (!argument.StartsWith(option.prefix, StringComparison::CaseSensitive)) {
                continue;
            }

            if (*option.seen) {
                return false;
            }

            *option.slot = StringView(argument.Data() + option.prefix.ByteCount(),
                                      argument.ByteCount() - option.prefix.ByteCount());
            *option.seen = true;
            matched = true;
        }

        if (!matched) {
            return false;
        }
    }

    if (out.level.IsEmpty()) {
        return false;
    }

    // --mismatched와 --entity=·--path= 짝 가운데 하나만이다.
    if (out.mismatched) {
        return !out.hasEntity && !out.hasPath;
    }

    return out.hasEntity && out.hasPath && !out.entity.IsEmpty();
}

// level 인수(논리 경로 또는 AssetId)의 패키지 id다. 실패하면 실패 줄을 쓰고 failure에 둔다.
bool ResolveLevelDataTarget(CommandletOutput& output, Allocator& allocator, EditSession& session,
                            StringView level, AssetId& id, Result<int32>& failure) noexcept {
    if (!level.StartsWith("/", StringComparison::CaseSensitive)) {
        auto parsed = AssetId::TryParse(level);
        if (!parsed || parsed.Value().IsNull()) {
            failure = Fail(output, allocator, LevelDataDropName, 1,
                           "InvalidPath: {}: not a path or AssetId", level);
            return false;
        }

        id = parsed.Value();
        return true;
    }

    auto path = ParseLogicalPath(allocator, level);
    if (!path) {
        if (path.Error() == ErrorCode::OutOfMemory) {
            failure = Result<int32>::Failure(path.Error());
            return false;
        }

        failure =
            Fail(output, allocator, LevelDataDropName, 1, "InvalidPath: {}: not a path", level);
        return false;
    }

    auto entry = session.service->Index().FindByPath(path.Value());
    if (!entry) {
        failure = Fail(output, allocator, LevelDataDropName, 1, "{}: {}: no package",
                       ErrorCodeName(entry.Error()), level);
        return false;
    }

    id = entry.Value()->id;
    return true;
}

} // namespace

Result<int32> RunLevelDataDropCommand(void* context, Span<const StringView> args,
                                      CommandletOutput& output) noexcept {
    const AssetCommandContext& command = *static_cast<const AssetCommandContext*>(context);
    Allocator& allocator = *command.allocator;
    LevelDataDropArgs parsed;
    if (!ParseLevelDataDrop(args, parsed)) {
        return Write(output, CommandletStream::Error, LevelDataDropUsage, 2);
    }

    if (parsed.help) {
        return Write(output, CommandletStream::Output, LevelDataDropUsage, 0);
    }

    Array<EntityRef> keys(allocator);
    if (!parsed.mismatched) {
        auto entity = TryParseGuid(parsed.entity);
        if (!entity) {
            return Write(output, CommandletStream::Error, LevelDataDropUsage, 2);
        }

        EntityRef key(allocator);
        key.entity = entity.Value();
        if (auto assigned = key.subPath.TryAssign(parsed.path); !assigned) {
            return Result<int32>::Failure(assigned.Error());
        }

        if (auto pushed = keys.TryPushBack(Move(key)); !pushed) {
            return Result<int32>::Failure(pushed.Error());
        }
    }

    EditSession session(command);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenSession(output, allocator, LevelDataDropName, parsed.project, command.engineDirectory,
                     parsed.wait, true, session, failure)) {
        return failure;
    }

    AssetId id{};
    if (!ResolveLevelDataTarget(output, allocator, session, parsed.level, id, failure)) {
        return failure;
    }

    EditorPackageSet& set = session.service->Packages();
    AssetDiagnostic diagnostic;
    if (parsed.mismatched) {
        uint32 unchecked = 0;
        if (auto found =
                FindMismatchedLevelComponentData(allocator, set, id, keys, unchecked, &diagnostic);
            !found) {
            if (found.Error() == ErrorCode::OutOfMemory) {
                return Result<int32>::Failure(found.Error());
            }

            return Fail(output, allocator, LevelDataDropName, 1, "{}: {}: {}",
                        diagnostic.code != AssetDiagnosticCode::None
                            ? AssetDiagnosticName(diagnostic.code)
                            : ErrorCodeName(found.Error()),
                        parsed.level, ErrorCodeName(found.Error()));
        }

        // 이 프로세스가 등록하지 않은 형의 객체에 붙은 행은 맞는지 알 수 없어 남긴다.
        if (unchecked != 0) {
            if (auto warned = Fail(output, allocator, LevelDataDropName, 0,
                                   "{}: warning UncheckedRows: {} rows were not checked because "
                                   "their objects have types this process does not register",
                                   parsed.level, unchecked);
                !warned) {
                return warned;
            }
        }

        if (keys.IsEmpty()) {
            StringBuilder<LineBytes> line(allocator);
            if (auto formatted = line.TryAppendFormat("{}: no mismatched rows in {}\n",
                                                      LevelDataDropName, parsed.level);
                !formatted) {
                return Result<int32>::Failure(formatted.Error());
            }

            return Write(output, CommandletStream::Output, line.View(), 0);
        }
    }

    auto dropped =
        DropLevelComponentData(allocator, set, session.lock, id, keys.View(), &diagnostic);
    if (!dropped) {
        if (dropped.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(dropped.Error());
        }

        return Fail(output, allocator, LevelDataDropName, 1, "{}: {}: {}",
                    diagnostic.code != AssetDiagnosticCode::None
                        ? AssetDiagnosticName(diagnostic.code)
                        : ErrorCodeName(dropped.Error()),
                    parsed.level, ErrorCodeName(dropped.Error()));
    }

    StringBuilder<LineBytes> text(allocator);
    for (const EntityRef& key : keys) {
        if (auto formatted = text.TryAppendFormat("{} '{}'\n", key.entity, key.subPath.View());
            !formatted) {
            return Result<int32>::Failure(formatted.Error());
        }
    }

    if (auto formatted = text.TryAppendFormat("{}: dropped {} rows from {}\n", LevelDataDropName,
                                              dropped.Value(), parsed.level);
        !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    if (auto written = Write(output, CommandletStream::Output, text.View(), 0); !written) {
        return written;
    }

    auto flushed = session.service->FlushCache(session.lock);
    if (!flushed && flushed.Error() == ErrorCode::OutOfMemory) {
        return Result<int32>::Failure(flushed.Error());
    }

    if (!flushed) {
        return Fail(output, allocator, LevelDataDropName, 0, "{}: {}: warning CacheNotWritten",
                    ErrorCodeName(flushed.Error()), session.layout.IntermediateDirectory());
    }

    return Result<int32>::Success(0);
}

} // namespace rocks::commandlet_host
