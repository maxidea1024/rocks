#include <LocalizationTools/TextSyncCommandlet.h>

#include "TextToolCommand.h"

#include <Core/Algorithms.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/MetadataTextGather.h>
#include <LocalizationTools/TextSync.h>
#include <LocalizationTools/TextSyncAssetSource.h>
#include <Platform/Fatal.h>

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
// 메타데이터·에셋 범위 요약 줄에서 언어 뒤에 붙는 표지다.
constexpr StringView SyncCommandMetadataTag = " Meta";
constexpr StringView SyncCommandAssetsTag = " Assets";

// 에셋 마운트 하나다(7.3절 "LZ5c3d1 구현 규칙"): 마운트, 논리 경로 접두, 문구를 쓸 루트가 프로젝트
// 루트인지(아니면 엔진 루트).
struct SyncAssetMountRow {
    TextSyncAssetMount mount;
    StringView prefix;
    bool project;
};

constexpr SyncAssetMountRow SyncAssetMounts[] = {
    {TextSyncAssetMount::Engine, "/Engine/", false},
    {TextSyncAssetMount::Game, "/Game/", true},
};

constexpr char SyncAssetPathSeparator = '/';

// 마운트 접두 뒤 경로(rest)가 비지 않고 빈 구성 요소(`//`·끝 `/`)가 없는지 본다.
bool IsAssetPathRest(StringView rest) noexcept {
    if (rest.IsEmpty() || rest.Data()[rest.ByteCount() - 1] == SyncAssetPathSeparator) {
        return false;
    }

    for (usize index = 0; index < rest.ByteCount(); ++index) {
        const bool separator = rest.Data()[index] == SyncAssetPathSeparator;
        if (separator && (index == 0 || rest.Data()[index - 1] == SyncAssetPathSeparator)) {
            return false;
        }
    }

    return true;
}

// 접두 뒤 경로(rest — IsAssetPathRest를 통과한 것)의 domain 이름이다: 첫 구성 요소이고, 구성 요소가
// 하나뿐이면(마운트 바로 아래 에셋) TextSyncAssetsRootDomain이다.
StringView AssetDomainName(StringView rest) noexcept {
    for (usize index = 0; index < rest.ByteCount(); ++index) {
        if (rest.Data()[index] == SyncAssetPathSeparator) {
            return rest.SliceBytes(0, index);
        }
    }

    return TextSyncAssetsRootDomain;
}

// 요약 줄의 범위 표지다(코드 문구는 없음).
StringView SyncCommandScopeTag(TextSyncScope scope) noexcept {
    if (scope == TextSyncScope::Metadata) {
        return SyncCommandMetadataTag;
    }

    return scope == TextSyncScope::Assets ? SyncCommandAssetsTag : StringView();
}

// 명령 한 번의 실행이다.
class TextSyncCommandRun {
public:
    // types는 메타데이터를 모을 등록부다(없으면 nullptr — 메타데이터 범위는 Keep). assets는 에셋
    // 문구를 모을 호스트 공급이다(없으면 nullptr — 에셋 범위는 Keep, 있으면 types도 있다).
    TextSyncCommandRun(CommandletOutput& output, TypeRegistry* types,
                       TextSyncAssetSource* assets) noexcept
        : tool_(SyncCommandName, SyncCommandUsageText, output), date_(tool_.TextMemory()),
          types_(types), assets_(assets) {
    }

    Result<int32> Run(Span<const StringView> args) noexcept {
        auto parsed = ParseArguments(args);
        if (!parsed || parsed.Value() != TextSyncCommandSuccess) {
            return parsed;
        }

        if (types_ != nullptr) {
            tool_.IncludeMetadata();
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

        TextSyncMetadata metadata = TextSyncMetadata::Keep;
        if (types_ != nullptr) {
            auto gathered = GatherMetadata();
            if (!gathered || gathered.Value() != TextSyncCommandSuccess) {
                return gathered;
            }

            metadata = TextSyncMetadata::Sync;
        }

        TextSyncAssets assets = TextSyncAssets::Keep;
        if (assets_ != nullptr) {
            auto gathered = GatherAssets();
            if (!gathered || gathered.Value() != TextSyncCommandSuccess) {
                return gathered;
            }

            assets = TextSyncAssets::Sync;
        }

        TextSyncResult result;
        if (auto synced = SyncTextFiles(
                tool_.Files(), Span<const TextSyncRoot>(tool_.Roots().Data(), tool_.Roots().Size()),
                date_.View(), result, check_ ? TextSyncMode::Check : TextSyncMode::Write, metadata,
                assets);
            !synced) {
            return tool_.Failed(synced.Error());
        }

        return Report(result);
    }

private:
    // 루트마다 귀속 파일의 모듈로 메타데이터 문구를 모아 metadataDomains에 넣는다(7.3절 "LZ5a2d2a
    // 구현 규칙" — 모으기). 귀속 파일 오류(걷기가 이미 알렸다)와 모으지 못한 항목이 하나라도 있으면
    // 모두 알린 뒤 TextSyncCommandFailed다.
    Result<int32> GatherMetadata() noexcept {
        usize errors = tool_.MetadataErrors();
        Array<MetadataGatherProblem> problems(tool_.TextMemory());
        Array<TextSyncRoot>& roots = tool_.Roots();
        for (usize index = 0; index < roots.Size(); ++index) {
            const Span<const MetadataGatherModule> modules = tool_.MetadataModules(index);
            if (auto gathered =
                    GatherMetadataTexts(*types_, modules, roots[index].metadataDomains, problems);
                !gathered) {
                return tool_.Failed(gathered.Error());
            }

            for (const MetadataGatherProblem& problem : problems) {
                ++errors;
                auto message = ProblemMessage(problem);
                if (!message) {
                    return tool_.Failed(message.Error());
                }

                if (auto printed = tool_.PrintDiagnostic(true, ProblemFile(modules, problem), 0, 0,
                                                         message.Value().View());
                    !printed) {
                    return Result<int32>::Failure(printed.Error());
                }
            }

            for (const TextSyncDomain& domain : roots[index].metadataDomains) {
                metadataTexts_ += domain.texts.Size();
            }
        }

        if (errors != 0) {
            return tool_.Finish(
                CommandletStream::Error,
                "text-sync: {} errors in the reflection metadata; no file was changed\n", errors);
        }

        return Result<int32>::Success(TextSyncCommandSuccess);
    }

    // 모으지 못한 항목을 알릴 귀속 파일 경로다. problem의 모듈은 늘 입력 모듈 가운데 하나다
    // (GatherMetadataTexts 계약 — 아니면 Fatal).
    static StringView ProblemFile(Span<const MetadataGatherModule> modules,
                                  const MetadataGatherProblem& problem) noexcept {
        for (const MetadataGatherModule& module : modules) {
            if (module.name.View() == problem.module.View()) {
                return module.idsFile.View();
            }
        }

        platform::Fatal("A text-sync metadata gather problem names a module that was not given");
    }

    // 모으지 못한 항목의 영어 메시지다(7.3절 "LZ5a2d2a 구현 규칙").
    Result<String> ProblemMessage(const MetadataGatherProblem& problem) noexcept {
        if (problem.error == ErrorCode::NotFound) {
            return TryFormat(tool_.TextMemory(),
                             "type '{}' of module {} is not registered; the text-sync host must "
                             "load every reflection module",
                             problem.context.View(), problem.module.View());
        }

        if (problem.error == ErrorCode::AlreadyExists) {
            return TryFormat(tool_.TextMemory(),
                             "type '{}' is listed again in module {}; a type belongs to one module",
                             problem.context.View(), problem.module.View());
        }

        return TryFormat(tool_.TextMemory(),
                         "the metadata texts of '{}' in module {} could not be gathered ({})",
                         problem.context.View(), problem.module.View(),
                         StringView(ErrorCodeName(problem.error)));
    }

    // 마운트마다 공급에게 에셋을 묻고 모아 그 루트 assetDomains에 넣는다(7.3절 "LZ5c3d1 구현
    // 규칙"). 모으지 못한 에셋이 있으면 모두 알린 뒤 TextSyncCommandFailed다. 공급 계약 위반은
    // Result 실패 InvalidArgument다.
    Result<int32> GatherAssets() noexcept {
        usize failures = 0;
        for (const SyncAssetMountRow& row : SyncAssetMounts) {
            const usize rootIndex = row.project ? tool_.ProjectRoot() : TextToolCommand::EngineRoot;
            if (rootIndex == IndexNone) {
                continue;
            }

            String content(tool_.TextMemory());
            if (auto folder = tool_.ContentFolder(row.project, content); !folder) {
                return tool_.Failed(folder.Error());
            }

            Array<TextSyncAssetEntry> entries(tool_.TextMemory());
            if (auto listed = assets_->ListAssets(row.mount, content.View(), entries); !listed) {
                return tool_.Failed(listed.Error());
            }

            algo::Sort(entries.View(), [](const TextSyncAssetEntry& left,
                                          const TextSyncAssetEntry& right) noexcept {
                return StringView::CompareBytes(left.path.View(), right.path.View()) < 0;
            });

            if (auto valid = CheckAssetEntries(entries.View(), row.prefix); !valid) {
                return Result<int32>::Failure(valid.Error());
            }

            for (const TextSyncAssetEntry& entry : entries) {
                auto gathered = GatherAsset(entry, row.prefix, tool_.Roots()[rootIndex], failures);
                if (!gathered || gathered.Value() != TextSyncCommandSuccess) {
                    return gathered;
                }
            }
        }

        if (failures != 0) {
            return tool_.Finish(CommandletStream::Error,
                                "text-sync: {} assets could not be gathered; no file was changed\n",
                                failures);
        }

        return Result<int32>::Success(TextSyncCommandSuccess);
    }

    // 정렬한 entries가 공급 계약(마운트 접두·빈 구성 요소 없음·경로 하나에 항목 하나)을 지키는지
    // 본다. 어기면 InvalidArgument다.
    static Result<void> CheckAssetEntries(Span<const TextSyncAssetEntry> entries,
                                          StringView prefix) noexcept {
        for (usize index = 0; index < entries.Size(); ++index) {
            const StringView path = entries[index].path.View();
            if (!path.StartsWith(prefix, StringComparison::CaseSensitive) ||
                !IsAssetPathRest(
                    path.SliceBytes(prefix.ByteCount(), path.ByteCount() - prefix.ByteCount()))) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (index > 0 && path == entries[index - 1].path.View()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        return Result<void>::Success();
    }

    // 에셋 하나를 모아 root의 domain에 붙인다. 공급의 실패는 진단 뒤 failures를 늘리고 계속한다
    // (OutOfMemory는 명령 실패).
    Result<int32> GatherAsset(const TextSyncAssetEntry& entry, StringView prefix,
                              TextSyncRoot& root, usize& failures) noexcept {
        ++assetCount_;
        auto asset = TryFormat(tool_.TextMemory(), "{} {}", entry.path.View(), entry.id);
        if (!asset) {
            return tool_.Failed(asset.Error());
        }

        AssetTextGatherResult gathered;
        String reason(tool_.TextMemory());
        if (auto got = assets_->GatherAsset(entry, asset.Value().View(), gathered, reason); !got) {
            if (got.Error() == ErrorCode::OutOfMemory) {
                return tool_.Failed(got.Error());
            }

            ++failures;
            auto message = TryFormat(
                tool_.TextMemory(), "the texts of asset {} could not be gathered ({}){}{}",
                entry.path.View(), StringView(ErrorCodeName(got.Error())),
                reason.View().IsEmpty() ? StringView() : StringView(": "), reason.View());
            if (!message) {
                return tool_.Failed(message.Error());
            }

            if (auto printed =
                    tool_.PrintDiagnostic(true, entry.file.View(), 0, 0, message.Value().View());
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }

            return Result<int32>::Success(TextSyncCommandSuccess);
        }

        // 공급은 받은 asset 글자와 entry.file을 그대로 쓴다(어기면 계약 위반 — 다른 에셋의 문구로
        // 조용히 합쳐지지 않게).
        for (const TextSyncText& text : gathered.texts) {
            if (text.asset.View() != asset.Value().View() ||
                text.file.View() != entry.file.View()) {
                return Result<int32>::Failure(ErrorCode::InvalidArgument);
            }
        }

        const StringView path = entry.path.View();
        const StringView name = AssetDomainName(
            path.SliceBytes(prefix.ByteCount(), path.ByteCount() - prefix.ByteCount()));
        TextSyncDomain* domain = nullptr;
        for (TextSyncDomain& existing : root.assetDomains) {
            if (existing.name.View() == name) {
                domain = &existing;
                break;
            }
        }

        if (domain == nullptr) {
            TextSyncDomain added;
            if (auto named = added.name.TryAssign(name); !named) {
                return tool_.Failed(named.Error());
            }

            if (auto pushed = root.assetDomains.TryPushBack(Move(added)); !pushed) {
                return tool_.Failed(pushed.Error());
            }

            domain = &root.assetDomains[root.assetDomains.Size() - 1];
        }

        assetTexts_ += gathered.texts.Size();
        for (TextSyncText& text : gathered.texts) {
            if (auto pushed = domain->texts.TryPushBack(Move(text)); !pushed) {
                return tool_.Failed(pushed.Error());
            }
        }

        return Result<int32>::Success(TextSyncCommandSuccess);
    }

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

        return tool_.ResolveDate(date_);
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

            // 메타데이터 범위의 줄은 언어 뒤에 ` Meta`를 붙인다(7.3절 "LZ5a2a 구현 규칙").
            if (auto printed = tool_.Print(
                    CommandletStream::Output,
                    "{} {}{}: added {}, needs-review {}, renamed {}, retired {}, dropped {}, "
                    "revived {}\n",
                    tool_.Shown(summary.localizationFolder.View()), summary.culture.View(),
                    SyncCommandScopeTag(summary.scope), summary.added, summary.needsReview,
                    summary.renamed, summary.retired, summary.dropped, summary.revived);
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        // 메타데이터를 모았으면 그 문구 수를, 에셋도 모았으면 에셋·에셋 문구 수를 붙인다(7.3절
        // "LZ5a2d2a 구현 규칙"·"LZ5c3d1 구현 규칙" — 끝줄).
        if (assets_ != nullptr) {
            if (auto printed = tool_.Print(CommandletStream::Output,
                                           "text-sync: {} modules, {} texts, {} metadata texts, {} "
                                           "assets, {} asset texts, {} written, {} removed\n",
                                           tool_.Modules(), tool_.Texts(), metadataTexts_,
                                           assetCount_, assetTexts_, written, removed);
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        } else if (types_ != nullptr) {
            if (auto printed = tool_.Print(
                    CommandletStream::Output,
                    "text-sync: {} modules, {} texts, {} metadata texts, {} written, {} removed\n",
                    tool_.Modules(), tool_.Texts(), metadataTexts_, written, removed);
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        } else if (auto printed =
                       tool_.Print(CommandletStream::Output,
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
    TypeRegistry* types_ = nullptr;
    TextSyncAssetSource* assets_ = nullptr;
    // 모은 메타데이터 문구 수다(모든 루트 domain 문구의 합).
    usize metadataTexts_ = 0;
    // 열거한 에셋 수와 모은 에셋 문구 수다(모든 마운트의 합).
    usize assetCount_ = 0;
    usize assetTexts_ = 0;
    bool check_ = false;
};

} // namespace

TextSyncAssetEntry::TextSyncAssetEntry() noexcept : path(TextAllocator()), file(TextAllocator()) {
}

Result<int32> RunTextSyncCommand(void* context, Span<const StringView> args,
                                 CommandletOutput& output) noexcept {
    if (output.write == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    TypeRegistry* types = nullptr;
    TextSyncAssetSource* assets = nullptr;
    if (context != nullptr) {
        const TextSyncCommandContext& given = *static_cast<TextSyncCommandContext*>(context);
        types = given.types;
        assets = given.assets;
        if (types == nullptr) {
            return Result<int32>::Failure(ErrorCode::InvalidArgument);
        }
    }

    TextSyncCommandRun run(output, types, assets);
    return run.Run(args);
}

} // namespace rocks
