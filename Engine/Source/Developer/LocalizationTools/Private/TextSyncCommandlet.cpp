#include <LocalizationTools/TextSyncCommandlet.h>

#include "TextToolCommand.h"

#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>
#include <LocalizationTools/TextSync.h>

namespace rocks {

static_assert(TextSyncCommandSuccess == TextToolExitSuccess &&
                  TextSyncCommandFailed == TextToolExitFailed &&
                  TextSyncCommandUsage == TextToolExitUsage,
              "text-sync uses the shared text tool exit codes");

namespace {

constexpr StringView SyncCommandName = "text-sync";
constexpr StringView SyncCommandUsageText =
    "usage: text-sync [--root=<repository folder>] [--project=<project folder>] "
    "[--date=YYYY-MM-DD] [--check]\n";
constexpr StringView SyncCommandDateOption = "--date=";
constexpr StringView SyncCommandCheckOption = "--check";

// 오늘 날짜를 `YYYY-MM-DD`로 쓸 때 월·일의 십의 자리와 조립 버퍼 크기다.
constexpr int32 SyncCommandDecimalRadix = 10;
constexpr usize SyncCommandDateBytes = 16;

// 명령 한 번의 실행이다.
class TextSyncCommandRun {
public:
    explicit TextSyncCommandRun(CommandletOutput& output) noexcept
        : tool_(SyncCommandName, SyncCommandUsageText, output), date_(tool_.TextMemory()) {
    }

    Result<int32> Run(Span<const StringView> args) noexcept {
        auto parsed = ParseArguments(args);
        if (!parsed || parsed.Value() != TextSyncCommandSuccess) {
            return parsed;
        }

        auto collected = tool_.Collect(false);
        if (!collected) {
            return tool_.Failed(collected.Error());
        }

        if (tool_.ScanErrors() != 0) {
            return tool_.Finish(CommandletStream::Error,
                                "text-sync: {} errors in code texts; no file was changed\n",
                                tool_.ScanErrors());
        }

        TextSyncResult result;
        if (auto synced = SyncTextFiles(
                tool_.Files(), Span<const TextSyncRoot>(tool_.Roots().Data(), tool_.Roots().Size()),
                date_.View(), result, check_ ? TextSyncMode::Check : TextSyncMode::Write);
            !synced) {
            return tool_.Failed(synced.Error());
        }

        return Report(result);
    }

private:
    // 인자를 읽고 저장소 폴더·날짜를 정한다. 사용법 오류면 TextSyncCommandUsage다.
    Result<int32> ParseArguments(Span<const StringView> args) noexcept {
        bool dateGiven = false;
        for (const StringView arg : args) {
            bool taken = false;
            auto root = tool_.TakeRootOption(arg, taken);
            if (!root || root.Value() != TextSyncCommandSuccess) {
                return root;
            }

            if (taken) {
                continue;
            }

            if (arg == SyncCommandCheckOption) {
                if (check_) {
                    return tool_.Usage("--check is given twice");
                }

                check_ = true;
                continue;
            }

            if (!arg.StartsWith(SyncCommandDateOption, StringComparison::CaseSensitive)) {
                return tool_.Usage("unknown argument");
            }

            const StringView value =
                arg.SliceBytes(SyncCommandDateOption.ByteCount(),
                               arg.ByteCount() - SyncCommandDateOption.ByteCount());
            if (dateGiven) {
                return tool_.Usage("an option is given twice");
            }

            if (value.IsEmpty()) {
                return tool_.Usage("an option has an empty value");
            }

            dateGiven = true;
            if (auto assigned = date_.TryAssign(value); !assigned) {
                return tool_.Failed(assigned.Error());
            }
        }

        auto resolved = tool_.ResolveRoots();
        if (!resolved || resolved.Value() != TextSyncCommandSuccess) {
            return resolved;
        }

        if (!dateGiven) {
            int32 year = 0;
            int32 month = 0;
            int32 day = 0;
            DateTime::UtcNow().GetDate(year, month, day);
            StringBuilder<SyncCommandDateBytes> today(tool_.TextMemory());
            if (auto formatted = today.TryAppendFormat(
                    "{}-{}{}-{}{}", year, month / SyncCommandDecimalRadix,
                    month % SyncCommandDecimalRadix, day / SyncCommandDecimalRadix,
                    day % SyncCommandDecimalRadix);
                !formatted) {
                return tool_.Failed(formatted.Error());
            }

            if (auto assigned = date_.TryAssign(today.View()); !assigned) {
                return tool_.Failed(assigned.Error());
            }
        }

        if (!IsValidTextSyncDate(date_.View())) {
            return tool_.Usage("--date must be a calendar date YYYY-MM-DD");
        }

        return Result<int32>::Success(TextSyncCommandSuccess);
    }

    Result<int32> Report(const TextSyncResult& result) noexcept {
        for (const TextSyncDiagnostic& diagnostic : result.diagnostics) {
            if (auto printed = tool_.PrintDiagnostic(diagnostic.severity == TextSyncSeverity::Error,
                                                     diagnostic.file.View(), diagnostic.line,
                                                     diagnostic.column, diagnostic.message.View());
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        if (result.errorCount != 0) {
            return tool_.Finish(CommandletStream::Error,
                                "text-sync: {} errors in the texts or translation files; no file "
                                "was changed\n",
                                result.errorCount);
        }

        usize written = 0;
        usize removed = 0;
        for (const TextSyncChange& change : result.changes) {
            const bool write = change.kind == TextSyncChangeKind::Written;
            written += write ? 1 : 0;
            removed += write ? 0 : 1;
            const StringView verb =
                check_ ? (write ? StringView("would write") : StringView("would remove"))
                       : (write ? StringView("wrote") : StringView("removed"));
            if (auto printed = tool_.Print(CommandletStream::Output, "{} {}\n", verb,
                                           tool_.Shown(change.path.View()));
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        for (const TextSyncCultureSummary& summary : result.cultures) {
            if (summary.added + summary.needsReview + summary.renamed + summary.retired +
                    summary.dropped + summary.revived ==
                0) {
                continue;
            }

            if (auto printed =
                    tool_.Print(CommandletStream::Output,
                                "{} {}: added {}, needs-review {}, renamed {}, retired {}, "
                                "dropped {}, revived {}\n",
                                tool_.Shown(summary.localizationFolder.View()),
                                summary.culture.View(), summary.added, summary.needsReview,
                                summary.renamed, summary.retired, summary.dropped, summary.revived);
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        if (auto printed = tool_.Print(CommandletStream::Output,
                                       "text-sync: {} modules, {} texts, {} written, {} removed\n",
                                       tool_.Modules(), tool_.Texts(), written, removed);
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        if (check_ && !result.changes.IsEmpty()) {
            return tool_.Finish(
                CommandletStream::Error,
                "text-sync: the translation files do not match the code; run text-sync\n");
        }

        return Result<int32>::Success(TextSyncCommandSuccess);
    }

    TextToolCommand tool_;
    String date_;
    bool check_ = false;
};

} // namespace

Result<int32> RunTextSyncCommand(void*, Span<const StringView> args,
                                 CommandletOutput& output) noexcept {
    if (output.write == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    TextSyncCommandRun run(output);
    return run.Run(args);
}

} // namespace rocks
