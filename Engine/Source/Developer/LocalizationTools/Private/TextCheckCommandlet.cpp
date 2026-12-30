#include <LocalizationTools/TextCheckCommandlet.h>

#include "SourceLiteralText.h"
#include "TextToolCommand.h"
#include "TextWaivers.h"

#include <Core/Algorithms.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/CodeTextId.h>
#include <Localization/RichTextMarkup.h>
#include <Localization/TextKey.h>
#include <Localization/TextMemory.h>
#include <Localization/TextPatternOutline.h>
#include <LocalizationTools/TextSync.h>
#include <LocalizationTools/TextSyncAssetSource.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <Platform/Fatal.h>
#include <TextCatalog/CatalogFiles.h>
#include <TextCatalog/CatalogInspection.h>

namespace rocks {

static_assert(TextCheckCommandSuccess == TextToolExitSuccess &&
                  TextCheckCommandFailed == TextToolExitFailed &&
                  TextCheckCommandUsage == TextToolExitUsage,
              "text-check uses the shared text tool exit codes");

namespace {

constexpr StringView TextCheckName = "text-check";
constexpr StringView TextCheckUsageText =
    "usage: text-check [--root=<repository folder>] [--project=<project folder>] "
    "[--cultures=<tag>,<tag>...] [--strict] [--invariants] [--formats] [--assets]\n";
constexpr StringView TextCheckCulturesOption = "--cultures=";
constexpr StringView TextCheckAssetsOption = "--assets";
constexpr StringView TextCheckInvariantsOption = "--invariants";
constexpr StringView TextCheckFormatsOption = "--formats";
constexpr StringView TextCheckStrictOption = "--strict";
constexpr char TextCheckCultureSeparator = ',';

// 동기화 비교(SyncTextFiles Check)에 넘기는 날짜다. 날짜는 새로 Retired로 옮기는 항목의 내용에만
// 들어가고, 옮길 항목이 있으면 언어 파일도 바뀌므로 바뀜 여부를 바꾸지 않는다.
constexpr StringView TextCheckSyncDate = "2000-01-01";

// CommonText 키의 접두와 그 키를 가진 루트(엔진 — 루트 목록의 처음)다.
constexpr StringView TextCheckCommonPrefix = "Common.";
constexpr usize TextCheckEngineRoot = 0;

// ASCII 대문자를 소문자로 바꾸는 거리다.
constexpr char TextCheckUpperToLower = 'a' - 'A';
// 개수 줄의 범위 이름(` Assets` 등) 버퍼 크기다.
constexpr usize TextCheckLabelBytes = 32;

// --invariants 줄에서 그대로 적는 ASCII 범위의 처음과 그 밖의 DEL이다(나머지 제어 문자는 \xNN).
constexpr unsigned char TextCheckFirstPrintable = 0x20;
constexpr unsigned char TextCheckDelete = 0x7F;

// 메시지 조립 버퍼의 처음 크기다(넘치면 allocator로 자란다).
constexpr usize TextCheckMessageBytes = 256;

// 모은 코드 문구 하나의 자리다(TextToolCommand::Roots의 색인).
struct TextCheckUse {
    usize root = 0;
    usize domain = 0;
    usize text = 0;
};

// 승인으로 경고가 하나라도 꺼진 언어 항목 수다(범위마다 — 개수 줄이 범위마다다).
struct TextCheckWaived {
    usize code = 0;
    usize metadata = 0;
    usize assets = 0;

    usize& Of(TextCatalogScope scope) noexcept {
        if (scope == TextCatalogScope::Metadata) {
            return metadata;
        }

        return scope == TextCatalogScope::Assets ? assets : code;
    }
};

// 출시 문(--strict)의 언어 몫 규칙을 받는 범위인지다(메타데이터는 게임에 쿠킹되지 않아 뺀다 —
// 7.7절 "LZ5a2c1 구현 규칙"·"LZ5c3b2 구현 규칙").
bool TextCheckShips(TextCatalogScope scope) noexcept {
    return scope != TextCatalogScope::Metadata;
}

// 언어 항목이 출시 문의 언어 몫 규칙을 받는지다. 도구 모듈만 쓰는 코드 문구도 게임에 쿠킹되지 않아
// 뺀다(7.6절 "LZ5b2b 구현 규칙"). 원문을 찾지 못한 항목은 범위로만 본다(이미 오류다).
bool TextCheckEntryShips(const TextCatalogInspection& inspection,
                         const TextEntryInspection& entry) noexcept {
    return TextCheckShips(entry.scope) &&
           (entry.source == IndexNone || !inspection.sources[entry.source].toolOnly);
}

// 범위의 하위 폴더 이름(TextCatalogScopeFolder) 앞에 붙일 구분 글자다(개수 줄은 공백, Waivers
// 경로는 `/`). 코드 문구는 하위 폴더가 없어 빈 값이다.
StringView TextCheckFolderSeparator(TextCatalogScope scope, StringView separator) noexcept {
    return TextCatalogScopeFolder(scope).IsEmpty() ? StringView() : separator;
}

char TextCheckFoldAscii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? char(c + TextCheckUpperToLower) : c;
}

// ASCII 대소문자를 무시한 byte 비교다.
int TextCheckCompareFolded(StringView left, StringView right) noexcept {
    const usize shared =
        left.ByteCount() < right.ByteCount() ? left.ByteCount() : right.ByteCount();
    for (usize index = 0; index < shared; ++index) {
        const unsigned char a = static_cast<unsigned char>(TextCheckFoldAscii(left.Data()[index]));
        const unsigned char b = static_cast<unsigned char>(TextCheckFoldAscii(right.Data()[index]));
        if (a != b) {
            return a < b ? -1 : 1;
        }
    }

    if (left.ByteCount() == right.ByteCount()) {
        return 0;
    }

    return left.ByteCount() < right.ByteCount() ? -1 : 1;
}

// 원문의 마지막 글자가 공백 글자인지다(잘못된 UTF-8이면 거짓 — 원문 검사는 동기화 몫).
bool TextCheckEndsWithSpace(StringView source) noexcept {
    auto points = source.TryCodePoints();
    if (!points) {
        return false;
    }

    char32_t last = 0;
    bool any = false;
    for (const char32_t point : points.Value()) {
        last = point;
        any = true;
    }

    return any && IsSourceSpace(last);
}

// 엔진 에셋이 프로젝트에만 있는 코드 문구 키를 쓸 때 메시지에 붙는 말이다(7.3절 "LZ5c3e1 구현
// 규칙").
constexpr StringView TextCheckEngineSuffix = " in the engine";

bool TextCheckKeyLess(StringView left, StringView right) noexcept {
    return StringView::CompareBytes(left, right) < 0;
}

// byte 순으로 정렬한 keys에 key가 있는지다.
bool TextCheckHasKey(Span<const StringView> keys, StringView key) noexcept {
    const usize at = algo::LowerBound(keys, key, TextCheckKeyLess);
    return at < keys.Size() && keys[at] == key;
}

// 명령 한 번의 실행이다.
class TextCheckCommandRun {
public:
    // assets는 에셋 행을 볼 호스트 공급이다(없으면 nullptr — 에셋 행 없음, 7.3절 "LZ5c3e1 구현
    // 규칙").
    TextCheckCommandRun(CommandletOutput& output, TextSyncAssetSource* assets) noexcept
        : tool_(TextCheckName, TextCheckUsageText, output), cultures_(tool_.TextMemory()),
          assets_(assets), codeUses_(tool_.TextMemory()), uses_(tool_.TextMemory()),
          literals_(tool_.TextMemory()), markup_(tool_.TextMemory()) {
    }

    Result<int32> Run(Span<const StringView> args) noexcept {
        auto parsed = ParseArguments(args);
        if (!parsed || parsed.Value() != TextCheckCommandSuccess) {
            return parsed;
        }

        tool_.IncludeFormats();
        if (auto collected = tool_.Collect(invariants_); !collected) {
            return tool_.Failed(collected.Error());
        }

        errors_ += tool_.ScanErrors();
        if (tool_.ScanErrors() == 0) {
            // 에셋은 비교 직전에 모은다(비교를 건너뛰면 열지 않는다 — 느리다).
            TextSyncAssets assetScope = TextSyncAssets::Keep;
            if (assets_ != nullptr) {
                auto gathered = GatherAssets(assetScope);
                if (!gathered || gathered.Value() != TextCheckCommandSuccess) {
                    return gathered;
                }
            }

            if (auto compared = CompareWithCode(assetScope); !compared) {
                return tool_.Failed(compared.Error());
            }

            compared_ = true;
            if (auto checked = CheckCodeTextKeys(); !checked) {
                return tool_.Failed(checked.Error());
            }
        } else if (auto printed = tool_.Print(CommandletStream::Error,
                                              "text-check: the translation files were not "
                                              "compared with the code because of the errors "
                                              "above\n");
                   !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        if (auto checked = CheckCodeTexts(); !checked) {
            return tool_.Failed(checked.Error());
        }

        if (auto checked = CheckFormats(); !checked) {
            return tool_.Failed(checked.Error());
        }

        if (!culturesGiven_) {
            if (auto listed = ListCultures(); !listed) {
                return tool_.Failed(listed.Error());
            }
        }

        if (localizedAssets_) {
            auto reported = tool_.ReportLocalizedAssets(*assets_, cultures_.View(), errors_);
            if (!reported || reported.Value() != TextCheckCommandSuccess) {
                return reported;
            }
        }

        for (const CultureTag& culture : cultures_) {
            auto checked = CheckCulture(culture);
            if (!checked) {
                return tool_.Failed(checked.Error());
            }

            if (!checked.Value()) {
                break;
            }
        }

        if (invariants_) {
            if (auto listed = PrintInvariants(); !listed) {
                return Result<int32>::Failure(listed.Error());
            }
        }

        if (errors_ != 0) {
            return tool_.Finish(CommandletStream::Error, "text-check: {} errors, {} warnings\n",
                                errors_, warnings_);
        }

        if (auto printed = tool_.Print(CommandletStream::Error,
                                       "text-check: {} errors, {} warnings\n", errors_, warnings_);
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        return Result<int32>::Success(TextCheckCommandSuccess);
    }

private:
    // 검사할 언어 목록을 만든다(--cultures가 없을 때). 이름이 정규화한 태그가 아닌 폴더와 의사
    // culture 폴더는 동기화 비교가 이미 경고했으면 그대로 두고, 비교를 건너뛰었으면(lexer 오류)
    // 여기서 경고한다.
    Result<void> ListCultures() noexcept {
        Array<String> skipped(tool_.TextMemory());
        Array<String> pseudoFolders(tool_.TextMemory());
        if (auto listed = tool_.ListCultures(cultures_, skipped, pseudoFolders); !listed) {
            return listed;
        }

        if (compared_) {
            return Result<void>::Success();
        }

        for (const String& folder : skipped) {
            if (auto reported = Report(false, folder.View(), 0, 0,
                                       "the folder name is not a normalized culture tag; it is "
                                       "not checked (and not read at run time)");
                !reported) {
                return reported;
            }
        }

        for (const String& folder : pseudoFolders) {
            if (auto reported = Report(false, folder.View(), 0, 0,
                                       "the folder is a pseudo culture; pseudo text is generated "
                                       "from the source text, so it is not checked (and not read "
                                       "at run time)");
                !reported) {
                return reported;
            }
        }

        return Result<void>::Success();
    }

    // Invariant 자리마다 한 줄을 낸다. 원문은 C 문자열 이스케이프로 적는다(`"`·`\`·제어 문자 —
    // 한 줄에 한 자리라 기계로 읽을 수 있게).
    Result<void> PrintInvariants() noexcept {
        StringBuilder<TextCheckMessageBytes> escaped(tool_.TextMemory());
        for (const TextToolInvariant& invariant : tool_.Invariants()) {
            escaped.Clear();
            AppendEscaped(escaped, invariant.source.View());
            if (auto built = escaped.Status(); !built) {
                return built;
            }

            if (auto printed = tool_.Print(CommandletStream::Output, "{}:{}:{}: invariant \"{}\"\n",
                                           invariant.file.View(), invariant.line, invariant.column,
                                           escaped.View());
                !printed) {
                return printed;
            }
        }

        return Result<void>::Success();
    }

    // 이스케이프할 글자 사이는 통째로 붙인다(byte 하나씩 붙이면 여러 byte 글자가 잘못된 UTF-8로
    // 거절된다). 실패는 out의 Status에 남는다.
    static void AppendEscaped(StringBuilderBase& out, StringView source) noexcept {
        usize start = 0;
        for (usize index = 0; index < source.ByteCount(); ++index) {
            const char c = source.Data()[index];
            const unsigned char code = static_cast<unsigned char>(c);
            const bool quoted = c == '"' || c == '\\';
            if (!quoted && code >= TextCheckFirstPrintable && code != TextCheckDelete) {
                continue;
            }

            out.Append(source.SliceBytes(start, index - start));
            start = index + 1;
            if (quoted) {
                out.Append("\\").Append(source.SliceBytes(index, 1));
            } else if (c == '\n') {
                out.Append("\\n");
            } else if (c == '\t') {
                out.Append("\\t");
            } else if (c == '\r') {
                out.Append("\\r");
            } else {
                out.AppendFormat("\\x{:02X}", uint32(code));
            }
        }

        out.Append(source.SliceBytes(start, source.ByteCount() - start));
    }

    // 진단 한 줄을 내고 센다.
    template <typename... Args>
    Result<void> Report(bool error, StringView file, uint32 line, uint32 column, StringView format,
                        const Args&... args) noexcept {
        StringBuilder<TextCheckMessageBytes> message(tool_.TextMemory());
        if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        ++(error ? errors_ : warnings_);
        return tool_.PrintDiagnostic(error, file, line, column, message.View());
    }

    // 인자를 읽는다. 사용법 오류면 TextCheckCommandUsage다.
    Result<int32> ParseArguments(Span<const StringView> args) noexcept {
        for (const StringView arg : args) {
            bool taken = false;
            auto root = tool_.TakeRootOption(arg, taken);
            if (!root || root.Value() != TextCheckCommandSuccess) {
                return root;
            }

            if (taken) {
                continue;
            }

            if (arg == TextCheckInvariantsOption) {
                if (invariants_) {
                    return tool_.Usage("--invariants is given twice");
                }

                invariants_ = true;
                continue;
            }

            if (arg == TextCheckFormatsOption) {
                if (formats_) {
                    return tool_.Usage("--formats is given twice");
                }

                formats_ = true;
                continue;
            }

            if (arg == TextCheckStrictOption) {
                if (strict_) {
                    return tool_.Usage("--strict is given twice");
                }

                strict_ = true;
                continue;
            }

            if (arg == TextCheckAssetsOption) {
                if (localizedAssets_) {
                    return tool_.Usage("--assets is given twice");
                }

                if (assets_ == nullptr) {
                    return tool_.Usage("--assets needs a host that lists assets");
                }

                localizedAssets_ = true;
                continue;
            }

            if (!arg.StartsWith(TextCheckCulturesOption, StringComparison::CaseSensitive)) {
                return tool_.Usage("unknown argument");
            }

            if (culturesGiven_) {
                return tool_.Usage("an option is given twice");
            }

            culturesGiven_ = true;
            const StringView value =
                arg.SliceBytes(TextCheckCulturesOption.ByteCount(),
                               arg.ByteCount() - TextCheckCulturesOption.ByteCount());
            if (value.IsEmpty()) {
                return tool_.Usage("an option has an empty value");
            }

            auto read = ReadCultures(value);
            if (!read || read.Value() != TextCheckCommandSuccess) {
                return read;
            }
        }

        return tool_.ResolveRoots();
    }

    // `--cultures` 값(쉼표로 나눈 태그)을 정규화해 cultures_에 담는다.
    Result<int32> ReadCultures(StringView value) noexcept {
        usize start = 0;
        while (start <= value.ByteCount()) {
            usize end = start;
            while (end < value.ByteCount() && value.Data()[end] != TextCheckCultureSeparator) {
                ++end;
            }

            const StringView piece = value.SliceBytes(start, end - start);
            if (piece.IsEmpty()) {
                return tool_.Usage("--cultures has an empty culture tag");
            }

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

            start = end + 1;
        }

        return Result<int32>::Success(TextCheckCommandSuccess);
    }

    // 에셋 문구를 모은다(7.3절 "LZ5c3e1 구현 규칙"). 모두 모았으면 scope는 Sync, 하나라도
    // 모으지 못했으면 그 진단을 오류로 세고 에셋 범위를 비우고 Keep이다(빠진 에셋의 문구를 지울
    // 것으로 보는 가짜 오류를 내지 않게). 에셋 줄은 표준 출력이다.
    Result<int32> GatherAssets(TextSyncAssets& scope) noexcept {
        TextAssetCounts counts;
        auto gathered = tool_.GatherAssets(*assets_, &codeUses_, counts);
        if (!gathered || gathered.Value() != TextCheckCommandSuccess) {
            return gathered;
        }

        errors_ += counts.failures;
        if (auto printed = tool_.Print(CommandletStream::Output,
                                       "text-check: {} assets, {} asset texts, {} code text uses\n",
                                       counts.assets, counts.texts, codeUses_.Size());
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        if (counts.failures == 0) {
            scope = TextSyncAssets::Sync;
            return Result<int32>::Success(TextCheckCommandSuccess);
        }

        for (TextSyncRoot& root : tool_.Roots()) {
            root.assetDomains.Clear();
        }

        scope = TextSyncAssets::Keep;
        if (auto printed = tool_.Print(CommandletStream::Error,
                                       "text-check: {} assets could not be gathered; the asset "
                                       "translation files were not compared\n",
                                       counts.failures);
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        return Result<int32>::Success(TextCheckCommandSuccess);
    }

    // 에셋의 CodeLiteral 키마다 정의하는 코드 문구가 있는지 본다(7.3절 "LZ5c3e1 구현 규칙", 4.9절):
    // `/Engine` 에셋은 엔진 쪽 루트(프로젝트 루트 앞)의 코드 문구, `/Game` 에셋은 모든 루트의 코드
    // 문구다. 도구 모듈만 정의하는 키도 오류다(쿠킹한 게임의 등록부에 없다 — 7.6절 "LZ5b2c 구현
    // 규칙").
    Result<void> CheckCodeTextKeys() noexcept {
        if (codeUses_.IsEmpty()) {
            return Result<void>::Success();
        }

        const usize engineRoots =
            tool_.ProjectRoot() == IndexNone ? tool_.Roots().Size() : tool_.ProjectRoot();
        Array<StringView> engineKeys(tool_.TextMemory());
        Array<StringView> allKeys(tool_.TextMemory());
        // 그 가운데 게임 모듈이 정의하는 키다.
        Array<StringView> engineGameKeys(tool_.TextMemory());
        Array<StringView> allGameKeys(tool_.TextMemory());
        for (usize index = 0; index < tool_.Roots().Size(); ++index) {
            for (const TextSyncDomain& domain : tool_.Roots()[index].domains) {
                const bool game = domain.use == TextDomainUse::Game;
                for (const TextSyncText& text : domain.texts) {
                    if (index < engineRoots) {
                        if (auto pushed = engineKeys.TryPushBack(text.key.View()); !pushed) {
                            return pushed;
                        }
                    }

                    if (auto pushed = allKeys.TryPushBack(text.key.View()); !pushed) {
                        return pushed;
                    }

                    if (!game) {
                        continue;
                    }

                    if (index < engineRoots) {
                        if (auto pushed = engineGameKeys.TryPushBack(text.key.View()); !pushed) {
                            return pushed;
                        }
                    }

                    if (auto pushed = allGameKeys.TryPushBack(text.key.View()); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        algo::Sort(engineKeys.View(), TextCheckKeyLess);
        algo::Sort(allKeys.View(), TextCheckKeyLess);
        algo::Sort(engineGameKeys.View(), TextCheckKeyLess);
        algo::Sort(allGameKeys.View(), TextCheckKeyLess);
        for (const TextAssetCodeUse& use : codeUses_) {
            const StringView key = use.key.View();
            if (TextCheckHasKey(use.engine ? engineGameKeys.View() : allGameKeys.View(), key)) {
                continue;
            }

            if (TextCheckHasKey(use.engine ? engineKeys.View() : allKeys.View(), key)) {
                if (auto reported =
                        Report(true, use.file.View(), 0, 0,
                               "asset {} uses the code text key '{}' at {}, but only tool "
                               "modules define it; tool texts are not cooked into the game",
                               use.asset.View(), key, use.field.View());
                    !reported) {
                    return reported;
                }

                continue;
            }

            const bool projectOnly = use.engine && TextCheckHasKey(allKeys.View(), key);
            if (auto reported =
                    Report(true, use.file.View(), 0, 0,
                           "asset {} uses the code text key '{}' at {}, but no Loc call{} "
                           "defines it",
                           use.asset.View(), key, use.field.View(),
                           projectOnly ? TextCheckEngineSuffix : StringView());
                !reported) {
                return reported;
            }
        }

        return Result<void>::Success();
    }

    // 번역 파일이 코드와 맞는지 본다(7.7절 text-check (2) — 동기화 계획과 비교만 한다). assets는
    // 에셋 범위다(Sync면 모은 에셋 문구와도 비교한다 — 7.3절 "LZ5c3e1 구현 규칙").
    Result<void> CompareWithCode(TextSyncAssets assets) noexcept {
        TextSyncResult result;
        if (auto synced = SyncTextFiles(
                tool_.Files(), Span<const TextSyncRoot>(tool_.Roots().Data(), tool_.Roots().Size()),
                TextCheckSyncDate, result, TextSyncMode::Check, TextSyncMetadata::Keep, assets);
            !synced) {
            return synced;
        }

        for (const TextSyncDiagnostic& diagnostic : result.diagnostics) {
            if (auto reported =
                    Report(diagnostic.severity == TextSyncSeverity::Error, diagnostic.file.View(),
                           diagnostic.line, diagnostic.column, "{}", diagnostic.message.View());
                !reported) {
                return reported;
            }
        }

        for (const TextSyncChange& change : result.changes) {
            if (auto reported = Report(true, change.path.View(), 0, 0,
                                       "the file does not match the code; run text-sync");
                !reported) {
                return reported;
            }
        }

        return Result<void>::Success();
    }

    const TextSyncText& TextOf(const TextCheckUse& use) noexcept {
        return tool_.Roots()[use.root].domains[use.domain].texts[use.text];
    }

    // 코드 문구 검사(7.7절 text-check (3)): 대소문자만 다른 키, 플러그인 접두, CommonText와 같은
    // 원문, 문장 조각.
    Result<void> CheckCodeTexts() noexcept {
        uses_.Clear();
        const Array<TextSyncRoot>& roots = tool_.Roots();
        for (usize root = 0; root < roots.Size(); ++root) {
            for (usize domain = 0; domain < roots[root].domains.Size(); ++domain) {
                for (usize text = 0; text < roots[root].domains[domain].texts.Size(); ++text) {
                    if (auto pushed = uses_.TryPushBack(TextCheckUse{root, domain, text});
                        !pushed) {
                        return pushed;
                    }
                }
            }
        }

        // 대소문자를 무시한 키 순, 그 안은 키 byte 순, 그 안은 모은 순이다.
        Array<usize> order(tool_.TextMemory());
        if (auto sized = order.TryResize(uses_.Size()); !sized) {
            return sized;
        }

        for (usize index = 0; index < order.Size(); ++index) {
            order[index] = index;
        }

        algo::Sort(order.View(), [this](usize left, usize right) noexcept {
            const StringView leftKey = TextOf(uses_[left]).key.View();
            const StringView rightKey = TextOf(uses_[right]).key.View();
            if (const int folded = TextCheckCompareFolded(leftKey, rightKey); folded != 0) {
                return folded < 0;
            }

            if (const int exact = StringView::CompareBytes(leftKey, rightKey); exact != 0) {
                return exact < 0;
            }

            return left < right;
        });

        if (auto cased = CheckLetterCase(order); !cased) {
            return cased;
        }

        if (auto prefixed = CheckPluginPrefixes(); !prefixed) {
            return prefixed;
        }

        return CheckSources(order);
    }

    // 대소문자만 다른 키를 쓰인 자리마다 오류로 낸다.
    Result<void> CheckLetterCase(const Array<usize>& order) noexcept {
        usize begin = 0;
        while (begin < order.Size()) {
            const StringView first = TextOf(uses_[order[begin]]).key.View();
            usize end = begin + 1;
            while (end < order.Size() &&
                   TextCheckCompareFolded(TextOf(uses_[order[end]]).key.View(), first) == 0) {
                ++end;
            }

            const StringView last = TextOf(uses_[order[end - 1]]).key.View();
            if (first != last) {
                for (usize index = begin; index < end; ++index) {
                    const TextSyncText& text = TextOf(uses_[order[index]]);
                    const StringView other = text.key.View() == first ? last : first;
                    if (auto reported = Report(true, text.file.View(), text.line, text.column,
                                               "text key '{}' differs from '{}' only in letter "
                                               "case",
                                               text.key.View(), other);
                        !reported) {
                        return reported;
                    }
                }
            }

            begin = end;
        }

        return Result<void>::Success();
    }

    // 플러그인 루트의 키는 첫 segment가 플러그인 이름이어야 한다(4.3절). 플러그인 이름은 기술자
    // 읽기가 식별자로 확인했다(모듈 찾기 — 키 segment 문법보다 좁다).
    Result<void> CheckPluginPrefixes() noexcept {
        const Span<const String> plugins = tool_.PluginNames();
        for (const TextCheckUse& use : uses_) {
            const StringView plugin = plugins[use.root].View();
            const TextSyncText& text = TextOf(use);
            if (plugin.IsEmpty() || TextKeyArea(text.key.View()) == plugin) {
                continue;
            }

            if (auto reported = Report(true, text.file.View(), text.line, text.column,
                                       "text key '{}' must start with the plugin name '{}.'",
                                       text.key.View(), plugin);
                !reported) {
                return reported;
            }
        }

        return Result<void>::Success();
    }

    // 키마다 첫 자리에서 인용한 인자 자리를 오류로, CommonText와 같은 원문·문장 조각을 경고로 낸다.
    Result<void> CheckSources(const Array<usize>& order) noexcept {
        // 엔진 루트의 CommonText 키(원문 byte 순)다.
        Array<usize> commons(tool_.TextMemory());
        for (usize index = 0; index < uses_.Size(); ++index) {
            if (uses_[index].root == TextCheckEngineRoot &&
                TextOf(uses_[index])
                    .key.View()
                    .StartsWith(TextCheckCommonPrefix, StringComparison::CaseSensitive)) {
                if (auto pushed = commons.TryPushBack(index); !pushed) {
                    return pushed;
                }
            }
        }

        algo::Sort(commons.View(), [this](usize left, usize right) noexcept {
            const int compared = StringView::CompareBytes(TextOf(uses_[left]).source.View(),
                                                          TextOf(uses_[right]).source.View());
            return compared != 0 ? compared < 0 : left < right;
        });

        StringView previous;
        bool any = false;
        for (const usize index : order) {
            const TextSyncText& text = TextOf(uses_[index]);
            if (any && text.key.View() == previous) {
                continue;
            }

            any = true;
            previous = text.key.View();
            if (auto quoted = CheckQuotedArgument(text); !quoted) {
                return quoted;
            }

            if (auto common = CheckCommonSource(commons, text); !common) {
                return common;
            }

            if (auto fragment = CheckFragment(text); !fragment) {
                return fragment;
            }
        }

        return Result<void>::Success();
    }

    Result<void> CheckCommonSource(const Array<usize>& commons, const TextSyncText& text) noexcept {
        if (text.key.View().StartsWith(TextCheckCommonPrefix, StringComparison::CaseSensitive)) {
            return Result<void>::Success();
        }

        const usize position = algo::LowerBound(
            commons.View(), text.source.View(), [this](usize index, StringView wanted) noexcept {
                return StringView::CompareBytes(TextOf(uses_[index]).source.View(), wanted) < 0;
            });
        if (position == commons.Size() ||
            TextOf(uses_[commons[position]]).source.View() != text.source.View()) {
            return Result<void>::Success();
        }

        return Report(false, text.file.View(), text.line, text.column,
                      "text '{}' has the same source as the common text '{}'; use CommonText",
                      text.key.View(), TextOf(uses_[commons[position]]).key.View());
    }

    // 원문이 인자 자리를 따옴표로 인용했으면(`'{Name}'`) 오류로 낸다. 그 자리는 값으로 바뀌지
    // 않는다. 인용 밖에서 쓰지 않는 인자면 그 인자를 주는 Text::Format도 실패한다.
    Result<void> CheckQuotedArgument(const TextSyncText& text) noexcept {
        auto found = FindQuotedArgument(text.source.View());
        if (!found) {
            // 잘못된 UTF-8·서식 오류는 lexer·동기화가 알린다.
            return found.Error() == ErrorCode::InvalidArgument
                       ? Result<void>::Success()
                       : Result<void>::Failure(found.Error());
        }

        const StringView name = found.Value();
        if (name.IsEmpty()) {
            return Result<void>::Success();
        }

        return Report(true, text.file.View(), text.line, text.column,
                      "text '{}' quotes the argument '{}', so its value is not shown there; "
                      "remove the single quotes, or double them ('') to show quotation marks",
                      text.key.View(), name);
    }

    // 원문이 문장 조각으로 보이면(끝이 공백, 인자 없이 문자·숫자가 없음) 경고한다.
    Result<void> CheckFragment(const TextSyncText& text) noexcept {
        const StringView source = text.source.View();
        if (TextCheckEndsWithSpace(source)) {
            return Report(false, text.file.View(), text.line, text.column,
                          "text '{}' looks like a sentence fragment: the source ends with white "
                          "space; write whole sentences and put values in arguments",
                          text.key.View());
        }

        auto read = outline_.Read(source);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        // 서식 오류는 동기화 진단이 알린다.
        if (read.Value().Failed() || !outline_.Arguments().IsEmpty()) {
            return Result<void>::Success();
        }

        if (auto collected = CollectSourceLiterals(source, markup_, literals_); !collected) {
            // 잘못된 UTF-8 원문은 lexer·동기화가 알린다.
            if (collected.Error() == ErrorCode::InvalidArgument) {
                return Result<void>::Success();
            }

            return collected;
        }

        if (HasLetterOrDigit(literals_.View())) {
            return Result<void>::Success();
        }

        return Report(false, text.file.View(), text.line, text.column,
                      "text '{}' looks like a sentence fragment: the source has no letters or "
                      "digits; write whole sentences and put values in arguments",
                      text.key.View());
    }

    // `Format` 호출마다 넘긴 인자 이름을 패턴의 인자 이름과 견준다(7.7절 text-check (3a)). 틀린
    // 후보마다 오류를 내고, 끝에 호출 수와 다 대조하지 못한 수를 표준 출력에 낸다.
    Result<void> CheckFormats() noexcept {
        const Span<const CodeFormatFile> files = tool_.Formats();
        const CodeFormatMatcher matcher(files);
        ResolvedFormatCall resolved;
        usize calls = 0;
        usize gaps = 0;
        for (const CodeFormatFile& file : files) {
            for (const CodeFormatCall& call : file.scan.calls) {
                if (auto done = matcher.Resolve(file, call, resolved); !done) {
                    return done;
                }

                if (!resolved.isTextCall) {
                    continue;
                }

                ++calls;

                for (const CodeFormatPattern* pattern : resolved.patterns) {
                    if (auto checked = CheckFormat(file, call, *pattern, resolved.arguments.View());
                        !checked) {
                        return checked;
                    }
                }

                if (resolved.gap == CodeFormatGap::None) {
                    continue;
                }

                ++gaps;
                if (!formats_) {
                    continue;
                }

                if (auto printed = tool_.Print(
                        CommandletStream::Output, "{}:{}:{}: format call not compared: {}\n",
                        file.path.View(), call.line, call.column, CodeFormatGapText(resolved.gap));
                    !printed) {
                    return printed;
                }
            }
        }

        if (calls == 0) {
            return Result<void>::Success();
        }

        return tool_.Print(CommandletStream::Output,
                           "text-check: {} format calls, {} not compared\n", calls, gaps);
    }

    // 후보 하나를 견준다.
    Result<void> CheckFormat(const CodeFormatFile& file, const CodeFormatCall& call,
                             const CodeFormatPattern& pattern,
                             Span<const StringView> arguments) noexcept {
        StringBuilder<TextCheckMessageBytes> problem(tool_.TextMemory());
        auto compared = CompareFormatArguments(pattern.source.View(), arguments, problem);
        if (!compared) {
            return Result<void>::Failure(compared.Error());
        }

        const bool isValid = compared.Value();
        if (isValid && problem.View().IsEmpty()) {
            return Result<void>::Success();
        }

        if (!pattern.key.IsEmpty()) {
            // Loc의 문법은 lexer가 이미 보았다.
            return isValid ? Report(true, file.path.View(), call.line, call.column,
                                    "the format arguments do not match text '{}': {}",
                                    pattern.key.View(), problem.View())
                           : Result<void>::Success();
        }

        // 원문은 --invariants처럼 한 줄로 적는다.
        StringBuilder<TextCheckMessageBytes> source(tool_.TextMemory());
        AppendEscaped(source, pattern.source.View());
        if (auto built = source.Status(); !built) {
            return built;
        }

        if (!isValid) {
            return Report(true, file.path.View(), call.line, call.column,
                          "the Invariant text \"{}\" is not a valid format pattern", source.View());
        }

        return Report(true, file.path.View(), call.line, call.column,
                      "the format arguments do not match the Invariant text \"{}\": {}",
                      source.View(), problem.View());
    }

    // 언어 하나를 검사한다(7.7절 text-check (4)). 원문 파일을 합칠 수 없으면 거짓(나머지 언어도
    // 같은 실패라 읽지 않는다).
    Result<bool> CheckCulture(const CultureTag& culture) noexcept {
        Array<StringView> folders(tool_.TextMemory());
        if (auto listed = tool_.LocalizationFolders(folders); !listed) {
            return Result<bool>::Failure(listed.Error());
        }

        auto inspected = InspectCultureFiles(
            tool_.Files(), Span<const StringView>(folders.Data(), folders.Size()), culture);
        if (!inspected) {
            if (inspected.Error() != ErrorCode::AlreadyExists) {
                return Result<bool>::Failure(inspected.Error());
            }

            // 원인(같은 키 다른 원문의 두 파일)은 catalog 읽기의 오류 로그(도구 로그는 stderr)와,
            // 코드 문구면 동기화 진단도 알린다(메타데이터는 비교하지 않는다 — Keep). 비교를
            // 건너뛰었으면(lexer 오류) 동기화 진단이 없으므로 다시 돌리라고 안내한다.
            ++errors_;
            const StringView hint = compared_ ? StringView("see the errors above")
                                              : StringView("fix the errors above and run "
                                                           "text-check again to see the "
                                                           "conflicting texts");
            if (auto printed = tool_.Print(CommandletStream::Error,
                                           "text-check: error: the source language files could "
                                           "not be merged; {}\n",
                                           hint);
                !printed) {
                return Result<bool>::Failure(printed.Error());
            }

            return Result<bool>::Success(false);
        }

        const TextCatalogInspection& inspection = inspected.Value();
        TextWaiverSet waivers;
        if (auto read = ReadTextWaivers(tool_.Files(),
                                        Span<const StringView>(folders.Data(), folders.Size()),
                                        culture, waivers);
            !read) {
            if (!waivers.failedPath.IsEmpty()) {
                return Result<bool>::Failure(
                    tool_.FailedAt(waivers.failedPath.View(), read.Error()).Error());
            }

            return Result<bool>::Failure(read.Error());
        }

        Array<bool> used(tool_.TextMemory());
        if (auto sized = used.TryResize(waivers.waivers.Size()); !sized) {
            return Result<bool>::Failure(sized.Error());
        }

        for (usize index = 0; index < used.Size(); ++index) {
            used[index] = false;
        }

        TextCheckWaived waived;
        if (auto reported = ReportInspection(culture, inspection, waivers, used, waived);
            !reported) {
            return Result<bool>::Failure(reported.Error());
        }

        if (auto reported = ReportWaiverDiagnostics(culture, waivers); !reported) {
            return Result<bool>::Failure(reported.Error());
        }

        if (auto unused = ReportUnusedWaivers(inspection, waivers, used); !unused) {
            return Result<bool>::Failure(unused.Error());
        }

        constexpr TextCatalogScope Scopes[] = {TextCatalogScope::Code, TextCatalogScope::Metadata,
                                               TextCatalogScope::Assets};
        for (const TextCatalogScope scope : Scopes) {
            if (auto counted = PrintCounts(culture, inspection, waived.Of(scope), scope);
                !counted) {
                return Result<bool>::Failure(counted.Error());
            }
        }

        return Result<bool>::Success(true);
    }

    // Waivers 파일 진단을 낸다. 상한을 넘어 목록에 없는 진단도 오류 수에 센다(모두 Error다).
    Result<void> ReportWaiverDiagnostics(const CultureTag& culture,
                                         const TextWaiverSet& waivers) noexcept {
        for (const TextCatalogDiagnostic& diagnostic : waivers.diagnostics) {
            if (auto reported = Report(diagnostic.severity == TextCatalogSeverity::Error,
                                       diagnostic.file.View(), diagnostic.line, diagnostic.column,
                                       "{}", diagnostic.message.View());
                !reported) {
                return reported;
            }
        }

        if (waivers.omittedDiagnostics == 0) {
            return Result<void>::Success();
        }

        errors_ += waivers.omittedDiagnostics;
        return tool_.Print(CommandletStream::Error,
                           "text-check {}: {} more waiver diagnostics are not shown\n",
                           culture.View(), waivers.omittedDiagnostics);
    }

    // Warning 발견에 맞는 승인(지금 원문 revision과 지금 번역문 확정 해시가 승인의 것과 같음)의
    // 색인이다(없으면 IndexNone). entry.source는 호출자가 확인했다.
    static usize WaiverOf(const TextCatalogInspection& inspection, const TextWaiverSet& waivers,
                          const TextFindingInspection& finding) noexcept {
        const TextEntryInspection& entry = inspection.entries[finding.entry];
        if (finding.severity != TextCatalogSeverity::Warning) {
            return IndexNone;
        }

        const usize waiver = waivers.Find(entry.key, finding.issue);
        if (waiver == IndexNone) {
            return IndexNone;
        }

        const TextWaiver& found = waivers.waivers[waiver];
        if (found.scope != entry.scope ||
            found.sourceRevision !=
                CodeTextSourceRevision(inspection.sources[entry.source].source) ||
            found.translation.View() != TextAcceptanceHash(entry.text).View()) {
            return IndexNone;
        }

        return waiver;
    }

    // 검사하지 않은 언어 항목 상태의 이름이다(안 쓰인 승인 이유).
    static StringView UncheckedStatusName(TextEntryStatus status) noexcept {
        switch (status) {
        case TextEntryStatus::NoText:
            return "no translation";
        case TextEntryStatus::Stale:
            return "stale";
        case TextEntryStatus::Rejected:
            return "rejected";
        case TextEntryStatus::Duplicate:
            return "duplicate";
        case TextEntryStatus::UnknownKey:
        case TextEntryStatus::SourceRejected:
        case TextEntryStatus::Current:
        case TextEntryStatus::Unaccepted:
            break;
        }

        platform::Fatal("An unused waiver names an entry status that is checked or has no source");
    }

    // 쓰이지 않은 승인을 경고한다(지울지는 사람이 정한다 — text-sync는 Waivers를 건드리지 않는다).
    // 이유는 7.7절 순서대로 처음 맞는 것이다.
    Result<void> ReportUnusedWaivers(const TextCatalogInspection& inspection,
                                     const TextWaiverSet& waivers,
                                     const Array<bool>& used) noexcept {
        bool anyUnused = false;
        for (const bool once : used) {
            anyUnused = anyUnused || !once;
        }

        if (!anyUnused) {
            return Result<void>::Success();
        }

        const Array<TextEntryInspection>& entries = inspection.entries;
        Array<usize> order(tool_.TextMemory());
        if (auto sized = order.TryResize(entries.Size()); !sized) {
            return sized;
        }

        for (usize index = 0; index < order.Size(); ++index) {
            order[index] = index;
        }

        algo::Sort(order.View(), [&entries](usize left, usize right) noexcept {
            const int compared = StringView::CompareBytes(entries[left].key, entries[right].key);
            return compared != 0 ? compared < 0 : left < right;
        });

        for (usize index = 0; index < waivers.waivers.Size(); ++index) {
            if (used[index]) {
                continue;
            }

            const TextWaiver& waiver = waivers.waivers[index];
            const StringView key = waiver.key.View();
            const usize rejectedAt =
                algo::LowerBound(inspection.rejectedSources.View(), key,
                                 [](StringView rejected, StringView wanted) noexcept {
                                     return StringView::CompareBytes(rejected, wanted) < 0;
                                 });
            const bool sourceRejected = rejectedAt < inspection.rejectedSources.Size() &&
                                        inspection.rejectedSources[rejectedAt] == key;

            // 원문이 있는 키의 언어 항목은 SourceRejected·UnknownKey가 아니다(검사한 것과 나머지).
            usize checked = IndexNone;
            usize other = IndexNone;
            for (usize at = algo::LowerBound(order.View(), key,
                                             [&entries](usize entry, StringView wanted) noexcept {
                                                 return StringView::CompareBytes(entries[entry].key,
                                                                                 wanted) < 0;
                                             });
                 at < order.Size() && entries[order[at]].key == key; ++at) {
                const TextEntryStatus status = entries[order[at]].status;
                if (status == TextEntryStatus::Current || status == TextEntryStatus::Unaccepted) {
                    checked = checked == IndexNone ? order[at] : checked;
                } else {
                    other = other == IndexNone ? order[at] : other;
                }
            }

            const usize source =
                algo::LowerBound(inspection.sources.View(), key,
                                 [](const TextSourceInspection& text, StringView wanted) noexcept {
                                     return StringView::CompareBytes(text.key, wanted) < 0;
                                 });
            const bool known =
                source < inspection.sources.Size() && inspection.sources[source].key == key;
            StringBuilder<TextCheckMessageBytes> why(tool_.TextMemory());
            if (sourceRejected) {
                why.AppendFormat("the source entry was rejected");
            } else if (!known) {
                why.AppendFormat("the key is not in the source language files");
            } else if (waiver.scope != inspection.sources[source].scope) {
                why.AppendFormat(
                    "the text belongs in the {} folder, so its waiver belongs there too",
                    TextCatalogScopeFolder(inspection.sources[source].scope));
            } else if (waiver.sourceRevision !=
                       CodeTextSourceRevision(inspection.sources[source].source)) {
                why.AppendFormat("the source text has changed since it was waived");
            } else if (checked == IndexNone) {
                why.AppendFormat("the translation was not checked ({})",
                                 UncheckedStatusName(other == IndexNone ? TextEntryStatus::NoText
                                                                        : entries[other].status));
            } else if (waiver.translation.View() !=
                       TextAcceptanceHash(entries[checked].text).View()) {
                why.AppendFormat("the translation has changed since it was waived");
            } else {
                why.AppendFormat("the translation no longer has this warning");
            }

            if (auto built = why.Status(); !built) {
                return built;
            }

            if (auto reported =
                    Report(false, waivers.files[waiver.file].View(), waiver.line, waiver.column,
                           "the waiver for '{}' {} no longer applies ({})", key,
                           TranslatedTextIssueName(waiver.issue), why.View());
                !reported) {
                return reported;
            }
        }

        return Result<void>::Success();
    }

    // 파일 진단(앞 언어와 같은 것은 빼고), 항목 검사 발견(승인한 경고는 빼고 waived로 센다 — 범위
    // 마다), 확정 전 항목을 낸다. --strict면 코드 문구의 승인하지 않은 경고 발견과 모든 확정 전
    // 항목이 오류다(메타데이터는 출시 문 밖 — 7.7절 "LZ5a2c1 구현 규칙").
    Result<void> ReportInspection(const CultureTag& culture,
                                  const TextCatalogInspection& inspection,
                                  const TextWaiverSet& waivers, Array<bool>& used,
                                  TextCheckWaived& waived) noexcept {
        usize listedErrors = 0;
        for (const TextCatalogDiagnostic& diagnostic : inspection.diagnostics) {
            const bool error = diagnostic.severity == TextCatalogSeverity::Error;
            listedErrors += error ? 1 : 0;
            auto first = tool_.FirstDiagnostic(diagnostic);
            if (!first) {
                return Result<void>::Failure(first.Error());
            }

            if (!first.Value()) {
                continue;
            }

            if (auto reported = Report(error, diagnostic.file.View(), diagnostic.line,
                                       diagnostic.column, "{}", diagnostic.message.View());
                !reported) {
                return reported;
            }
        }

        // 상한을 넘어 목록에 없는 진단도 끝줄 개수에 센다(오류와 경고 모두).
        if (inspection.omittedDiagnostics != 0) {
            const usize omittedErrors = inspection.errorCount - listedErrors;
            errors_ += omittedErrors;
            warnings_ += inspection.omittedDiagnostics - omittedErrors;
            if (auto printed =
                    tool_.Print(CommandletStream::Error,
                                "text-check {}: {} more translation file diagnostics are not "
                                "shown\n",
                                culture.View(), inspection.omittedDiagnostics);
                !printed) {
                return printed;
            }
        }

        // waived는 승인으로 경고가 하나라도 꺼진 항목 수다(발견은 항목 순이다).
        usize lastWaived = IndexNone;
        for (const TextFindingInspection& finding : inspection.findings) {
            const TextEntryInspection& entry = inspection.entries[finding.entry];
            if (entry.source == IndexNone) {
                platform::Fatal("A translated text finding belongs to an entry without a source");
            }

            if (const usize waiver = WaiverOf(inspection, waivers, finding); waiver != IndexNone) {
                used[waiver] = true;
                waived.Of(entry.scope) += finding.entry == lastWaived ? 0 : 1;
                lastWaived = finding.entry;
                continue;
            }

            const StringView file = inspection.files[entry.file].View();
            if (finding.severity == TextCatalogSeverity::Error || !strict_ ||
                !TextCheckEntryShips(inspection, entry)) {
                if (auto reported =
                        Report(finding.severity == TextCatalogSeverity::Error, file, entry.textLine,
                               entry.textColumn, "{}", finding.message.View());
                    !reported) {
                    return reported;
                }

                continue;
            }

            // 출시 문: 승인하지 않은 경고는 오류이고, 승인하는 법을 함께 적는다.
            if (auto reported = Report(
                    true, file, entry.textLine, entry.textColumn,
                    "{}; waive it in {}{}{}/Waivers.json5: \"{}\": {{ \"{}\": {{ sourceRevision: "
                    "\"{}\", translation: \"{}\", reason: \"...\" }} }}",
                    finding.message.View(), culture.View(),
                    TextCheckFolderSeparator(entry.scope, "/"), TextCatalogScopeFolder(entry.scope),
                    entry.key, TranslatedTextIssueName(finding.issue),
                    FormatTextWaiverRevision(
                        CodeTextSourceRevision(inspection.sources[entry.source].source))
                        .View(),
                    TextAcceptanceHash(entry.text).View());
                !reported) {
                return reported;
            }
        }

        for (const TextEntryInspection& entry : inspection.entries) {
            const StringView file = inspection.files[entry.file].View();
            const bool strict = strict_ && TextCheckEntryShips(inspection, entry);
            // 출시 문의 "needs-review 0": text-sync가 붙인 확인 요청은 확정 항목이어도 오류다.
            if (strict && entry.status == TextEntryStatus::Current &&
                entry.state == TextCatalogStateNeedsReview) {
                if (auto reported = Report(true, file, entry.line, entry.column,
                                           "text '{}' needs review (state: needs-review); check "
                                           "it and run text-accept",
                                           entry.key);
                    !reported) {
                    return reported;
                }

                continue;
            }

            if (entry.status != TextEntryStatus::Unaccepted || (!entry.stale && !strict)) {
                continue;
            }

            if (entry.stale) {
                if (auto reported = Report(strict, file, entry.line, entry.column,
                                           "text '{}' was edited on an old source and is not "
                                           "accepted; check it against the new source and run "
                                           "text-accept",
                                           entry.key);
                    !reported) {
                    return reported;
                }

                continue;
            }

            if (auto reported =
                    Report(true, file, entry.line, entry.column,
                           "text '{}' is not accepted; check it and run text-accept", entry.key);
                !reported) {
                return reported;
            }
        }

        return Result<void>::Success();
    }

    // 범위 하나(scope)의 개수 줄을 낸다(7.7절 text-check 개수 줄, "LZ5a2c1 구현 규칙"·"LZ5c3b2 구현
    // 규칙"). 메타데이터·에셋 줄은 그 범위의 원문이나 항목이 있을 때만이다. --strict면 코드·에셋
    // 문구의 new·stale이 있을 때 범위마다 오류 한 줄씩이다(메타데이터와 도구 문구는 출시 문 밖 —
    // 개수 줄에는 도구 문구도 세고, 오류 줄은 게임에 쿠킹되는 것만 센다).
    Result<void> PrintCounts(const CultureTag& culture, const TextCatalogInspection& inspection,
                             usize waived, TextCatalogScope scope) noexcept {
        Array<bool> translated(tool_.TextMemory());
        if (auto sized = translated.TryResize(inspection.sources.Size()); !sized) {
            return sized;
        }

        usize texts = 0;
        for (usize index = 0; index < translated.Size(); ++index) {
            // 다른 범위의 원문은 번역된 것으로 두어 new에 세지 않는다.
            const bool inScope = inspection.sources[index].scope == scope;
            translated[index] = !inScope;
            texts += inScope ? 1 : 0;
        }

        // 중복 키(Duplicate 항목이 하나라도 있는 키)는 그 키의 항목을 모두 합쳐 하나로 센다.
        const Array<TextEntryInspection>& entries = inspection.entries;
        usize scopeEntries = 0;
        Array<StringView> duplicates(tool_.TextMemory());
        for (const TextEntryInspection& entry : entries) {
            scopeEntries += entry.scope == scope ? 1 : 0;
            if (entry.scope == scope && entry.status == TextEntryStatus::Duplicate) {
                if (auto pushed = duplicates.TryPushBack(entry.key); !pushed) {
                    return pushed;
                }
            }
        }

        algo::Sort(duplicates.View(), [](StringView left, StringView right) noexcept {
            return StringView::CompareBytes(left, right) < 0;
        });

        usize duplicateKeys = 0;
        for (usize index = 0; index < duplicates.Size(); ++index) {
            const bool repeat = index != 0 && duplicates[index - 1] == duplicates[index];
            if (!repeat) {
                duplicates[duplicateKeys] = duplicates[index];
                ++duplicateKeys;
            }
        }

        if (auto sized = duplicates.TryResize(duplicateKeys); !sized) {
            return sized;
        }

        usize current = 0;
        usize stale = 0;
        usize shippedStale = 0;
        usize unaccepted = 0;
        usize rejected = duplicateKeys;
        for (const TextEntryInspection& entry : entries) {
            if (entry.scope != scope) {
                continue;
            }

            const bool usable = entry.status == TextEntryStatus::Current ||
                                entry.status == TextEntryStatus::Stale ||
                                entry.status == TextEntryStatus::Unaccepted;
            if (usable && entry.source != IndexNone) {
                translated[entry.source] = true;
            }

            const usize position = algo::LowerBound(
                duplicates.View(), entry.key, [](StringView key, StringView wanted) noexcept {
                    return StringView::CompareBytes(key, wanted) < 0;
                });
            if (position < duplicates.Size() && duplicates[position] == entry.key) {
                continue;
            }

            if (entry.findingErrors != 0 || entry.status == TextEntryStatus::Rejected ||
                entry.status == TextEntryStatus::UnknownKey ||
                entry.status == TextEntryStatus::SourceRejected) {
                ++rejected;
                continue;
            }

            current += entry.status == TextEntryStatus::Current ? 1 : 0;
            if (entry.status == TextEntryStatus::Stale) {
                ++stale;
                shippedStale += TextCheckEntryShips(inspection, entry) ? 1 : 0;
            }

            unaccepted += entry.status == TextEntryStatus::Unaccepted ? 1 : 0;
        }

        usize fresh = 0;
        usize shippedFresh = 0;
        for (usize index = 0; index < translated.Size(); ++index) {
            if (translated[index]) {
                continue;
            }

            ++fresh;
            shippedFresh += inspection.sources[index].toolOnly ? 0 : 1;
        }

        if (scope != TextCatalogScope::Code && texts == 0 && scopeEntries == 0) {
            return Result<void>::Success();
        }

        // 개수 줄 헤더의 언어 뒤 범위 이름이다(` Meta`·` Assets`, 코드 문구는 없다).
        StringBuilder<TextCheckLabelBytes> labelText(tool_.TextMemory());
        labelText.Append(TextCheckFolderSeparator(scope, " "))
            .Append(TextCatalogScopeFolder(scope));
        if (auto built = labelText.Status(); !built) {
            return built;
        }

        const StringView label = labelText.View();
        if (auto printed = tool_.Print(
                CommandletStream::Output,
                "text-check {}{}: {} texts, current {}, stale {}, new {}, unaccepted {}, "
                "rejected {}, waived {}\n",
                culture.View(), label, texts, current, stale, fresh, unaccepted, rejected, waived);
            !printed) {
            return printed;
        }

        const bool strict = strict_ && TextCheckShips(scope);
        if (strict && shippedFresh != 0) {
            ++errors_;
            if (auto printed =
                    tool_.Print(CommandletStream::Error,
                                "text-check {}{}: error: {} texts have no {} translation\n",
                                culture.View(), label, shippedFresh, culture.View());
                !printed) {
                return printed;
            }
        }

        if (strict && shippedStale != 0) {
            ++errors_;
            if (auto printed = tool_.Print(CommandletStream::Error,
                                           "text-check {}{}: error: {} {} translations are stale\n",
                                           culture.View(), label, shippedStale, culture.View());
                !printed) {
                return printed;
            }
        }

        return Result<void>::Success();
    }

    TextToolCommand tool_;
    Array<CultureTag> cultures_;
    TextSyncAssetSource* assets_ = nullptr;
    // 모은 에셋의 코드 문구 자리다(에셋 행이 있을 때).
    Array<TextAssetCodeUse> codeUses_;
    bool culturesGiven_ = false;
    bool invariants_ = false;
    // 대조하지 못한 `Format` 호출을 적는지다(--formats).
    bool formats_ = false;
    bool strict_ = false;
    // 언어별 에셋 판을 보는지다(--assets — 6.5절 "LZ5d1 구현 규칙").
    bool localizedAssets_ = false;
    // 번역 파일을 코드와 비교했는지다(lexer 오류면 건너뛴다).
    bool compared_ = false;
    Array<TextCheckUse> uses_;
    Array<char32_t> literals_;
    RichTextMarkup markup_;
    TextPatternOutline outline_;
    usize errors_ = 0;
    usize warnings_ = 0;
};

} // namespace

Result<int32> RunTextCheckCommand(void* context, Span<const StringView> args,
                                  CommandletOutput& output) noexcept {
    if (output.write == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    TextSyncAssetSource* assets = nullptr;
    if (context != nullptr) {
        assets = static_cast<TextSyncCommandContext*>(context)->assets;
    }

    TextCheckCommandRun run(output, assets);
    return run.Run(args);
}

} // namespace rocks
