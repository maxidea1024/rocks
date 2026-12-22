#include <LocalizationTools/TextCookCommandlet.h>

#include "TextToolCommand.h"

#include <Core/Algorithms.h>
#include <Core/Text/String.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/TextCook.h>
#include <TextCatalog/CatalogFiles.h>

// text-cook 명령 구현이다(Docs/Design/Localization 7.6절 "LZ5b2a 구현 규칙").
namespace rocks {

static_assert(TextCookCommandSuccess == TextToolExitSuccess &&
                  TextCookCommandFailed == TextToolExitFailed &&
                  TextCookCommandUsage == TextToolExitUsage,
              "text-cook uses the shared text tool exit codes");

namespace {

constexpr StringView TextCookName = "text-cook";
constexpr StringView TextCookUsageText =
    "usage: text-cook --out=<folder> [--root=<repository folder>] [--project=<project folder>] "
    "[--cultures=<tag>,<tag>...] [--domains=<name>,<name>...] [--tool-texts]\n";
constexpr StringView TextCookOutOption = "--out=";
constexpr StringView TextCookCulturesOption = "--cultures=";
constexpr StringView TextCookDomainsOption = "--domains=";
// 도구 모듈의 문구도 넣는다(기본은 게임 문구만 — 7.6절 "LZ5b2b 구현 규칙").
constexpr StringView TextCookToolTextsOption = "--tool-texts";
constexpr char TextCookListSeparator = ',';

// 명령 한 번의 실행이다.
class TextCookCommandRun {
public:
    explicit TextCookCommandRun(CommandletOutput& output) noexcept
        : tool_(TextCookName, TextCookUsageText, output), cultures_(tool_.TextMemory()),
          domains_(tool_.TextMemory()) {
    }

    Result<int32> Run(Span<const StringView> args) noexcept {
        auto parsed = ParseArguments(args);
        if (!parsed || parsed.Value() != TextToolExitSuccess) {
            return parsed;
        }

        if (auto collected = tool_.CollectRoots(); !collected) {
            return tool_.Failed(collected.Error());
        }

        // 루트를 다 찾지 못했으면(오류 줄은 이미 냈다) 문구가 빠진 catalog를 쓰지 않는다.
        if (tool_.ScanErrors() != 0) {
            return Result<int32>::Success(TextToolExitFailed);
        }

        if (!culturesGiven_) {
            if (auto listed = ListCultures(); !listed) {
                return tool_.Failed(listed.Error());
            }
        }

        Array<StringView> roots(tool_.TextMemory());
        if (auto folders = tool_.LocalizationFolders(roots); !folders) {
            return tool_.Failed(folders.Error());
        }

        TextCookDesc desc;
        desc.files = &tool_.Files();
        desc.roots = roots.View();
        desc.domains = domains_.View();
        desc.toolTexts = toolTexts_;
        desc.cultures = cultures_.View();
        desc.outputFolder = output_;
        TextCookResult result;
        if (auto cooked = CookTextCatalogs(desc, result); !cooked) {
            return tool_.Failed(cooked.Error());
        }

        for (const TextCatalogDiagnostic& diagnostic : result.diagnostics) {
            if (auto printed = tool_.PrintDiagnostic(
                    diagnostic.severity == TextCatalogSeverity::Error, diagnostic.file.View(),
                    diagnostic.line, diagnostic.column, diagnostic.message.View());
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        for (const String& path : result.written) {
            if (auto printed =
                    tool_.Print(CommandletStream::Output, "wrote {}\n", tool_.Shown(path.View()));
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        for (const String& path : result.removed) {
            if (auto printed =
                    tool_.Print(CommandletStream::Output, "removed {}\n", tool_.Shown(path.View()));
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        for (const String& path : result.notDurable) {
            if (auto printed = tool_.PrintDiagnostic(
                    false, path.View(), 0, 0,
                    "the file was replaced but the folder update could not be confirmed as "
                    "durable");
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        const usize warnings = result.diagnostics.Size() + result.omittedDiagnostics -
                               result.errorCount + listingWarnings_ + result.notDurable.Size();
        if (auto printed = tool_.Print(CommandletStream::Error,
                                       "text-cook: {} errors, {} warnings, {} files written\n",
                                       result.errorCount, warnings, result.written.Size());
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        return Result<int32>::Success(result.errorCount == 0 ? TextToolExitSuccess
                                                             : TextToolExitFailed);
    }

private:
    // 인자를 읽는다. 사용법 오류면 TextToolExitUsage다.
    Result<int32> ParseArguments(Span<const StringView> args) noexcept {
        bool outGiven = false;
        bool domainsGiven = false;
        for (const StringView arg : args) {
            bool taken = false;
            auto root = tool_.TakeRootOption(arg, taken);
            if (!root || root.Value() != TextToolExitSuccess) {
                return root;
            }

            if (taken) {
                continue;
            }

            if (arg == TextCookToolTextsOption) {
                if (toolTexts_) {
                    return tool_.Usage("an option is given twice");
                }

                toolTexts_ = true;
                continue;
            }

            const bool out = arg.StartsWith(TextCookOutOption, StringComparison::CaseSensitive);
            const bool cultures =
                arg.StartsWith(TextCookCulturesOption, StringComparison::CaseSensitive);
            const bool domains =
                arg.StartsWith(TextCookDomainsOption, StringComparison::CaseSensitive);
            if (!out && !cultures && !domains) {
                return tool_.Usage("unknown argument");
            }

            if ((out && outGiven) || (cultures && culturesGiven_) || (domains && domainsGiven)) {
                return tool_.Usage("an option is given twice");
            }

            StringView prefix = TextCookDomainsOption;
            if (out) {
                prefix = TextCookOutOption;
            } else if (cultures) {
                prefix = TextCookCulturesOption;
            }

            const StringView value =
                arg.SliceBytes(prefix.ByteCount(), arg.ByteCount() - prefix.ByteCount());
            if (value.IsEmpty()) {
                return tool_.Usage("an option has an empty value");
            }

            if (out) {
                outGiven = true;
                output_ = value;
                continue;
            }

            auto read = cultures ? ReadCultures(value) : ReadDomains(value);
            if (!read || read.Value() != TextToolExitSuccess) {
                return read;
            }

            culturesGiven_ = culturesGiven_ || cultures;
            domainsGiven = domainsGiven || domains;
        }

        if (!outGiven) {
            return tool_.Usage("--out is required");
        }

        return tool_.ResolveRoots();
    }

    // 쉼표로 나눈 값의 조각을 차례로 넘긴다(빈 조각은 사용법 오류).
    template <typename Visit>
    Result<int32> ForEachPiece(StringView value, Visit&& visit) noexcept {
        usize start = 0;
        while (start <= value.ByteCount()) {
            usize end = start;
            while (end < value.ByteCount() && value.Data()[end] != TextCookListSeparator) {
                ++end;
            }

            const StringView piece = value.SliceBytes(start, end - start);
            if (piece.IsEmpty()) {
                return tool_.Usage("a list option has an empty item");
            }

            auto visited = visit(piece);
            if (!visited || visited.Value() != TextToolExitSuccess) {
                return visited;
            }

            start = end + 1;
        }

        return Result<int32>::Success(TextToolExitSuccess);
    }

    // `--cultures` 값을 정규화해 cultures_에 담는다.
    Result<int32> ReadCultures(StringView value) noexcept {
        return ForEachPiece(value, [this](StringView piece) noexcept {
            auto tag = CultureTag::Parse(piece);
            if (!tag) {
                return tool_.Usage("--cultures has an invalid culture tag");
            }

            if (auto checked = tool_.CheckTranslationCulture("--cultures", tag.Value());
                !checked || checked.Value() != TextToolExitSuccess) {
                return checked;
            }

            for (const CultureTag& existing : cultures_) {
                if (existing.View() == tag.Value().View()) {
                    return tool_.Usage("--cultures names a culture twice");
                }
            }

            if (auto pushed = cultures_.TryPushBack(Move(tag.Value())); !pushed) {
                return tool_.Failed(pushed.Error());
            }

            return Result<int32>::Success(TextToolExitSuccess);
        });
    }

    // `--domains` 값을 domains_에 담고 byte 순으로 정렬한다(값은 args를 빌린다).
    Result<int32> ReadDomains(StringView value) noexcept {
        auto read = ForEachPiece(value, [this](StringView piece) noexcept {
            if (!IsValidTextCatalogDomain(piece)) {
                return tool_.Usage("--domains has an invalid domain name");
            }

            for (const StringView existing : domains_) {
                if (existing == piece) {
                    return tool_.Usage("--domains names a domain twice");
                }
            }

            if (auto pushed = domains_.TryPushBack(piece); !pushed) {
                return tool_.Failed(pushed.Error());
            }

            return Result<int32>::Success(TextToolExitSuccess);
        });
        if (!read || read.Value() != TextToolExitSuccess) {
            return read;
        }

        algo::Sort(domains_.View(), [](StringView left, StringView right) noexcept {
            return StringView::CompareBytes(left, right) < 0;
        });
        return read;
    }

    // 쿠킹할 언어 목록이다(--cultures가 없을 때). pseudo 폴더와 태그가 아닌 폴더는 경고한다.
    Result<void> ListCultures() noexcept {
        Array<String> skipped(tool_.TextMemory());
        Array<String> pseudoFolders(tool_.TextMemory());
        if (auto listed = tool_.ListCultures(cultures_, skipped, pseudoFolders); !listed) {
            return listed;
        }

        for (const String& folder : pseudoFolders) {
            ++listingWarnings_;
            if (auto reported = tool_.PrintDiagnostic(
                    false, folder.View(), 0, 0,
                    "the folder is a pseudo culture; it is not cooked (pseudo text is generated "
                    "from the source text at run time)");
                !reported) {
                return reported;
            }
        }

        for (const String& folder : skipped) {
            ++listingWarnings_;
            if (auto reported = tool_.PrintDiagnostic(
                    false, folder.View(), 0, 0,
                    "the folder name is not a normalized culture tag; it is not cooked (and not "
                    "read at run time)");
                !reported) {
                return reported;
            }
        }

        return Result<void>::Success();
    }

    TextToolCommand tool_;
    StringView output_;
    Array<CultureTag> cultures_;
    Array<StringView> domains_;
    bool culturesGiven_ = false;
    bool toolTexts_ = false;
    usize listingWarnings_ = 0;
};

} // namespace

Result<int32> RunTextCookCommand(void* context, Span<const StringView> args,
                                 CommandletOutput& output) noexcept {
    (void)context;
    if (output.write == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    TextCookCommandRun run(output);
    return run.Run(args);
}

} // namespace rocks
