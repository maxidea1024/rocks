#include <LocalizationTools/TextFixIdsCommandlet.h>

#include "TextToolCommand.h"

#include <AssetRuntime/DuplicatedTextId.h>
#include <Core/Algorithms.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/MetadataTextId.h>
#include <LocalizationTools/TextSync.h>
#include <LocalizationTools/TextSyncAssetSource.h>
#include <LocalizationTools/TextSyncAssetWriter.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <Object/AssetId.h>

namespace rocks {

static_assert(TextFixIdsCommandSuccess == TextToolExitSuccess &&
                  TextFixIdsCommandFailed == TextToolExitFailed &&
                  TextFixIdsCommandUsage == TextToolExitUsage,
              "text-fix-ids uses the shared text tool exit codes");

namespace {

constexpr StringView FixIdsCommandName = "text-fix-ids";
constexpr StringView FixIdsUsageText =
    "usage: text-fix-ids [--root=<repository folder>] [--project=<project folder>] "
    "[--keep=<asset path>]... [--apply]\n";
constexpr StringView FixIdsKeepOption = "--keep=";
constexpr StringView FixIdsApplyOption = "--apply";
// 바뀜 줄의 동사다(미리보기·저장).
constexpr StringView FixIdsPreviewVerb = "would change";
constexpr StringView FixIdsAppliedVerb = "changed";
// asset 글자(`<경로> <AssetId>`)의 경로와 id 사이 구분자다.
constexpr char FixIdsAssetSeparator = ' ';

// 에셋 하나가 쓰는 에셋 문구 id 하나다(문자열은 루트의 assetDomains를 빌린다).
struct FixIdsUse {
    // 에셋 문구 id 표준형(TextSyncText::key)이다.
    StringView id;
    // `<경로> <AssetId>`다.
    StringView asset;
    // 에셋 파일(진단 위치)이다.
    StringView file;
};

// 바뀔 자리 하나다.
struct FixIdsChange {
    usize use = 0;
    // 메타데이터 문구 id와 겹친 id다(남긴 에셋이 없다).
    bool metadata = false;
    // 남긴 에셋 경로다(metadata면 비어 있다).
    StringView kept;
    // 바뀌는 에셋의 AssetId다(한 묶음에서 겹치는지 본다).
    Guid asset;
    Guid fresh;
};

// 표준형이 아닌 에셋 문구 id 진단이다(text-sync MergeAssets와 같은 조건).
constexpr StringView FixIdsBadIdFormat =
    "asset text id '{}' of {} is not a non-zero text id in the "
    "standard form (36 lowercase characters with hyphens)";
constexpr StringView FixIdsSameAssetIdFormat =
    "{} has the same AssetId {} as {}; run asset-fix-duplicate-id on one of them first (it also "
    "gives its asset texts new ids)";
constexpr StringView FixIdsKeepOutsideFormat =
    "'{}{}' does not name an asset that shares a text id";
constexpr StringView FixIdsKeepMetadataFormat =
    "'{}{}' only shares text ids that are also metadata text ids; --keep does not apply";
// writer가 에셋 하나를 못 쓴 진단이다(경로, 오류 이름, 이유가 있으면 ": ", 이유).
constexpr StringView FixIdsSaveFailedFormat =
    "the text ids of asset {} could not be saved ({}){}{}";

bool FixIdsKeyLess(StringView left, StringView right) noexcept {
    return StringView::CompareBytes(left, right) < 0;
}

bool FixIdsHasKey(Span<const StringView> keys, StringView key) noexcept {
    const usize at = algo::LowerBound(keys, key, FixIdsKeyLess);
    return at < keys.Size() && keys[at] == key;
}

// asset 글자의 마지막 구분자 자리다(GatherAssetEntry가 `<경로> <AssetId>`로 짓는다 — 없으면
// IndexNone).
usize FixIdsSeparatorAt(StringView asset) noexcept {
    for (usize index = asset.ByteCount(); index > 0; --index) {
        if (asset.Data()[index - 1] == FixIdsAssetSeparator) {
            return index - 1;
        }
    }

    return IndexNone;
}

// asset 글자의 경로 부분이다(구분자가 없으면 전체 — FixIdsAssetId가 그 경우를 거부한다).
StringView FixIdsAssetPath(StringView asset) noexcept {
    const usize at = FixIdsSeparatorAt(asset);
    return at == IndexNone ? asset : asset.SliceBytes(0, at);
}

// asset 글자의 AssetId다. 꼴이 틀리면 InvalidArgument다(명령이 지은 글자라 일어나지 않는다).
Result<AssetId> FixIdsAssetId(StringView asset) noexcept {
    const usize at = FixIdsSeparatorAt(asset);
    if (at == IndexNone) {
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    auto parsed = TryParseGuid(asset.SliceBytes(at + 1, asset.ByteCount() - at - 1));
    if (!parsed) {
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<AssetId>::Success(AssetId{parsed.Value()});
}

// id 순, 같은 id 안은 에셋 경로 byte 순(같으면 asset 글자 byte 순)이다. 경로를 먼저 보므로 경로의
// 공백이 순서를 바꾸지 않는다.
bool FixIdsUseLess(const FixIdsUse& left, const FixIdsUse& right) noexcept {
    const int byId = StringView::CompareBytes(left.id, right.id);
    if (byId != 0) {
        return byId < 0;
    }

    const int byPath =
        StringView::CompareBytes(FixIdsAssetPath(left.asset), FixIdsAssetPath(right.asset));
    if (byPath != 0) {
        return byPath < 0;
    }

    return StringView::CompareBytes(left.asset, right.asset) < 0;
}

// 명령 한 번의 실행이다.
class TextFixIdsCommandRun {
public:
    // writer는 null이어도 된다(그러면 `--apply`는 사용법 오류다).
    TextFixIdsCommandRun(CommandletOutput& output, TypeRegistry& types, TextSyncAssetSource& assets,
                         TextSyncAssetWriter* writer) noexcept
        : tool_(FixIdsCommandName, FixIdsUsageText, output), keeps_(tool_.TextMemory()),
          types_(types), assets_(assets), writer_(writer) {
    }

    Result<int32> Run(Span<const StringView> args) noexcept {
        auto parsed = ParseArguments(args);
        if (!parsed || parsed.Value() != TextFixIdsCommandSuccess) {
            return parsed;
        }

        tool_.IncludeMetadata();
        if (auto collected = tool_.Collect(false); !collected) {
            return tool_.Failed(collected.Error());
        }

        if (tool_.ScanErrors() != 0) {
            return tool_.Finish(
                CommandletStream::Error,
                "text-fix-ids: {} errors in code texts or module descriptors; no plan was made\n",
                tool_.ScanErrors());
        }

        usize metadataTexts = 0;
        usize metadataErrors = 0;
        auto metadata = tool_.GatherMetadata(types_, metadataTexts, metadataErrors);
        if (!metadata || metadata.Value() != TextFixIdsCommandSuccess) {
            return metadata;
        }

        if (metadataErrors != 0) {
            return tool_.Finish(
                CommandletStream::Error,
                "text-fix-ids: {} errors in the reflection metadata; no plan was made\n",
                metadataErrors);
        }

        TextAssetCounts counts;
        auto gathered = tool_.GatherAssets(assets_, nullptr, counts);
        if (!gathered || gathered.Value() != TextFixIdsCommandSuccess) {
            return gathered;
        }

        if (counts.failures != 0) {
            return tool_.Finish(CommandletStream::Error,
                                "text-fix-ids: {} assets could not be gathered; no plan was made\n",
                                counts.failures);
        }

        return Plan();
    }

private:
    // 인자를 읽고 저장소 폴더를 정한다. 사용법 오류면 TextFixIdsCommandUsage다.
    Result<int32> ParseArguments(Span<const StringView> args) noexcept {
        for (const StringView arg : args) {
            bool taken = false;
            auto root = tool_.TakeRootOption(arg, taken);
            if (!root || root.Value() != TextFixIdsCommandSuccess) {
                return root;
            }

            if (taken) {
                continue;
            }

            if (arg == FixIdsApplyOption) {
                if (apply_) {
                    return tool_.Usage("the same --apply is given twice");
                }

                if (writer_ == nullptr) {
                    return tool_.Usage("this host cannot save assets");
                }

                apply_ = true;
                continue;
            }

            if (!arg.StartsWith(FixIdsKeepOption, StringComparison::CaseSensitive)) {
                return tool_.Usage("unknown argument");
            }

            const StringView value = arg.SliceBytes(FixIdsKeepOption.ByteCount(),
                                                    arg.ByteCount() - FixIdsKeepOption.ByteCount());
            if (value.IsEmpty()) {
                return tool_.Usage("an option has an empty value");
            }

            for (const String& given : keeps_) {
                if (given.View() == value) {
                    return tool_.Usage("the same --keep is given twice");
                }
            }

            String keep(tool_.TextMemory());
            if (auto assigned = keep.TryAssign(value); !assigned) {
                return tool_.Failed(assigned.Error());
            }

            if (auto pushed = keeps_.TryPushBack(Move(keep)); !pushed) {
                return tool_.Failed(pushed.Error());
            }
        }

        return tool_.ResolveRoots();
    }

    // 모은 에셋 문구로 바꿀 자리를 정해 출력한다(7.3절 "LZ5c3e2a 구현 규칙" — 계획·출력).
    Result<int32> Plan() noexcept {
        Array<FixIdsUse> uses(tool_.TextMemory());
        Array<StringView> metadataIds(tool_.TextMemory());
        for (const TextSyncRoot& root : tool_.Roots()) {
            for (const TextSyncDomain& domain : root.assetDomains) {
                for (const TextSyncText& text : domain.texts) {
                    if (auto pushed = uses.TryPushBack(
                            FixIdsUse{text.key.View(), text.asset.View(), text.file.View()});
                        !pushed) {
                        return tool_.Failed(pushed.Error());
                    }
                }
            }

            for (const TextSyncDomain& domain : root.metadataDomains) {
                for (const TextSyncText& text : domain.texts) {
                    if (auto pushed = metadataIds.TryPushBack(text.key.View()); !pushed) {
                        return tool_.Failed(pushed.Error());
                    }
                }
            }
        }

        algo::Sort(uses.View(), FixIdsUseLess);
        algo::Sort(metadataIds.View(), FixIdsKeyLess);

        // 한 에셋 안 같은 id의 여러 자리는 하나로 줄인다.
        usize unique = 0;
        for (usize index = 0; index < uses.Size(); ++index) {
            if (unique > 0 && uses[unique - 1].id == uses[index].id &&
                uses[unique - 1].asset == uses[index].asset) {
                continue;
            }

            uses[unique] = uses[index];
            ++unique;
        }

        // 표준형이 아닌 id는 (id, 에셋) 쌍마다 진단하고 계획을 내지 않는다.
        usize errors = 0;
        for (usize index = 0; index < unique; ++index) {
            if (TryParseMetadataTextKey(uses[index].id)) {
                continue;
            }

            ++errors;
            auto reported = Diagnose(uses[index].file, FixIdsBadIdFormat, uses[index].id,
                                     FixIdsAssetPath(uses[index].asset));
            if (!reported || reported.Value() != TextFixIdsCommandSuccess) {
                return reported;
            }
        }

        Array<FixIdsChange> changes(tool_.TextMemory());
        Array<bool> keepUsed(tool_.TextMemory());
        Array<bool> keepMetadata(tool_.TextMemory());
        if (auto sized = keepUsed.TryResize(keeps_.Size()); !sized) {
            return tool_.Failed(sized.Error());
        }

        if (auto sized = keepMetadata.TryResize(keeps_.Size()); !sized) {
            return tool_.Failed(sized.Error());
        }

        usize ids = 0;
        for (usize begin = 0, end = 0; begin < unique; begin = end) {
            end = begin + 1;
            while (end < unique && uses[end].id == uses[begin].id) {
                ++end;
            }

            const bool metadata = FixIdsHasKey(metadataIds.View(), uses[begin].id);
            if (end - begin < 2 && !metadata) {
                continue;
            }

            ++ids;
            usize kept = IndexNone;
            if (metadata) {
                MarkKeeps(uses.View(), begin, end, keepMetadata);
            } else {
                auto chosen = ChooseKept(uses.View(), begin, end, keepUsed, kept);
                if (!chosen || chosen.Value() != TextFixIdsCommandSuccess) {
                    return chosen;
                }
            }

            auto added = AddChanges(uses.View(), begin, end, kept, metadata, changes, errors);
            if (!added || added.Value() != TextFixIdsCommandSuccess) {
                return added;
            }
        }

        for (usize index = 0; index < keeps_.Size(); ++index) {
            if (keepUsed[index]) {
                continue;
            }

            const StringView format =
                keepMetadata[index] ? FixIdsKeepMetadataFormat : FixIdsKeepOutsideFormat;
            auto reason =
                TryFormat(tool_.TextMemory(), format, FixIdsKeepOption, keeps_[index].View());
            if (!reason) {
                return tool_.Failed(reason.Error());
            }

            return tool_.Usage(reason.Value().View());
        }

        if (errors != 0) {
            return tool_.Finish(CommandletStream::Error,
                                "text-fix-ids: {} errors in the asset texts; no plan was made\n",
                                errors);
        }

        if (apply_) {
            return Apply(uses.View(), changes.View(), ids);
        }

        for (const FixIdsChange& change : changes) {
            if (auto printed = PrintChange(uses[change.use], change, FixIdsPreviewVerb); !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        if (auto printed = tool_.Print(CommandletStream::Output,
                                       "text-fix-ids: {} text ids, {} changes (preview; nothing "
                                       "was saved)\n",
                                       ids, changes.Size());
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        return Result<int32>::Success(TextFixIdsCommandSuccess);
    }

    // 바뀜 줄 하나를 표준 출력에 쓴다(verb는 미리보기·저장의 동사).
    Result<void> PrintChange(const FixIdsUse& use, const FixIdsChange& change,
                             StringView verb) noexcept {
        const StringView path = FixIdsAssetPath(use.asset);
        if (change.metadata) {
            return tool_.Print(CommandletStream::Output,
                               "{}: {} text id {} of {} to {} (also a metadata text id)\n",
                               tool_.Shown(use.file), verb, use.id, path, change.fresh);
        }

        return tool_.Print(CommandletStream::Output,
                           "{}: {} text id {} of {} to {} (shared with {})\n",
                           tool_.Shown(use.file), verb, use.id, path, change.fresh, change.kept);
    }

    // 바뀜을 에셋별로 묶어 writer로 저장한다(7.3절 "LZ5c3e2b2 구현 규칙" — 쓰기·끝줄). 에셋
    // 차례(경로 먼저, 같은 에셋 안은 id 순)로 에셋마다 한 번 부른다. 못 쓴 에셋은 진단하고 남은
    // 에셋을 계속 쓴다.
    Result<int32> Apply(Span<const FixIdsUse> uses, Span<const FixIdsChange> changes,
                        usize ids) noexcept {
        Array<usize> order(tool_.TextMemory());
        for (usize index = 0; index < changes.Size(); ++index) {
            if (auto pushed = order.TryPushBack(index); !pushed) {
                return tool_.Failed(pushed.Error());
            }
        }

        algo::Sort(order.View(), [&](usize left, usize right) noexcept {
            const FixIdsUse& first = uses[changes[left].use];
            const FixIdsUse& second = uses[changes[right].use];
            const int byPath = StringView::CompareBytes(FixIdsAssetPath(first.asset),
                                                        FixIdsAssetPath(second.asset));
            if (byPath != 0) {
                return byPath < 0;
            }

            const int byAsset = StringView::CompareBytes(first.asset, second.asset);
            if (byAsset != 0) {
                return byAsset < 0;
            }

            return StringView::CompareBytes(first.id, second.id) < 0;
        });

        usize saved = 0;
        usize failed = 0;
        for (usize begin = 0, end = 0; begin < order.Size(); begin = end) {
            const FixIdsUse& head = uses[changes[order[begin]].use];
            end = begin + 1;
            while (end < order.Size() && uses[changes[order[end]].use].asset == head.asset) {
                ++end;
            }

            bool written = false;
            auto wrote = SaveAsset(uses, changes, order.View().Slice(begin, end - begin), written);
            if (!wrote || wrote.Value() != TextFixIdsCommandSuccess) {
                return wrote;
            }

            if (!written) {
                ++failed;
                continue;
            }

            ++saved;
            for (usize index = begin; index < end; ++index) {
                const FixIdsChange& change = changes[order[index]];
                if (auto printed = PrintChange(uses[change.use], change, FixIdsAppliedVerb);
                    !printed) {
                    return Result<int32>::Failure(printed.Error());
                }
            }
        }

        if (failed != 0) {
            return tool_.Finish(
                CommandletStream::Error,
                "text-fix-ids: {} assets could not be saved; {} assets were saved\n", failed,
                saved);
        }

        if (auto printed = tool_.Print(CommandletStream::Output,
                                       "text-fix-ids: {} text ids, {} changes saved in {} assets; "
                                       "run text-sync to update the source files\n",
                                       ids, changes.Size(), saved);
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        return Result<int32>::Success(TextFixIdsCommandSuccess);
    }

    // 한 에셋의 바뀜(changes[group[i]] — 같은 에셋, id 순)을 writer로 저장한다. 저장했으면
    // written이 true다. writer 실패는 진단을 쓰고 written이 false다. 반환:
    // TextFixIdsCommandSuccess, 할당 실패·writer의 OutOfMemory·계약 위반(계획을 지난 id가
    // 표준형이 아님 — InvalidArgument)이면 그 오류를 알린 TextFixIdsCommandFailed. Result 실패는
    // 출력 실패다.
    Result<int32> SaveAsset(Span<const FixIdsUse> uses, Span<const FixIdsChange> changes,
                            Span<const usize> group, bool& written) noexcept {
        written = false;
        const FixIdsUse& head = uses[changes[group[0]].use];
        Array<Guid> oldIds(tool_.TextMemory());
        for (const usize index : group) {
            auto old = TryParseMetadataTextKey(uses[changes[index].use].id);
            if (!old) {
                return tool_.Failed(ErrorCode::InvalidArgument);
            }

            if (auto pushed = oldIds.TryPushBack(old.Value()); !pushed) {
                return tool_.Failed(pushed.Error());
            }
        }

        // 표준형은 소문자 16진수라 id 글자 순과 GuidLess 순이 같아 지금은 이미 정렬돼 있다.
        // writer 계약(GuidLess 오름차순)을 id 글자 순서에 기대지 않으려고 다시 정렬한다.
        algo::Sort(oldIds.View(), GuidLess);

        TextSyncAssetEntry entry;
        if (auto assigned = entry.path.TryAssign(FixIdsAssetPath(head.asset)); !assigned) {
            return tool_.Failed(assigned.Error());
        }

        if (auto assigned = entry.file.TryAssign(head.file); !assigned) {
            return tool_.Failed(assigned.Error());
        }

        entry.id = changes[group[0]].asset;
        String reason(tool_.TextMemory());
        auto wrote = writer_->ReissueTextIds(entry, oldIds.View(), reason);
        if (wrote) {
            written = true;
            return Result<int32>::Success(TextFixIdsCommandSuccess);
        }

        if (wrote.Error() == ErrorCode::OutOfMemory) {
            return tool_.Failed(ErrorCode::OutOfMemory);
        }

        StringView reasonLead;
        if (!reason.View().IsEmpty()) {
            reasonLead = ": ";
        }

        return Diagnose(head.file, FixIdsSaveFailedFormat, entry.path.View(),
                        StringView(ErrorCodeName(wrote.Error())), reasonLead, reason.View());
    }

    // file 자리의 오류 진단 한 줄을 쓴다. 반환: TextFixIdsCommandSuccess, 할당 실패면
    // TextFixIdsCommandFailed. Result 실패는 출력 실패다.
    template <typename... Args>
    Result<int32> Diagnose(StringView file, StringView format, const Args&... args) noexcept {
        auto message = TryFormat(tool_.TextMemory(), format, args...);
        if (!message) {
            return tool_.Failed(message.Error());
        }

        if (auto printed = tool_.PrintDiagnostic(true, file, 0, 0, message.Value().View());
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        return Result<int32>::Success(TextFixIdsCommandSuccess);
    }

    // 메타데이터 겹침 묶음 uses[begin, end)의 에셋을 가리킨 `--keep`을 marked에 표시한다(다른
    // 묶음에 쓰이지 않은 그 `--keep`은 전용 사용법 오류다).
    void MarkKeeps(Span<const FixIdsUse> uses, usize begin, usize end,
                   Array<bool>& marked) noexcept {
        for (usize index = begin; index < end; ++index) {
            const StringView path = FixIdsAssetPath(uses[index].asset);
            for (usize keep = 0; keep < keeps_.Size(); ++keep) {
                if (keeps_[keep].View() == path) {
                    marked[keep] = true;
                }
            }
        }
    }

    // 묶음 uses[begin, end)에서 kept(IndexNone이면 없음)가 아닌 에셋마다 바뀜을 changes에 더한다.
    // 표준형이 아닌 id의 묶음은 이미 진단했으므로 건너뛴다. 바뀔 두 에셋의 AssetId가 같으면(새 id가
    // 다시 같아진다) 뒤 에셋 자리를 진단하고 errors에 센다. 반환: TextFixIdsCommandSuccess, 할당
    // 실패면 TextFixIdsCommandFailed. Result 실패는 출력 실패나 명령이 지은 asset 글자의 꼴
    // 오류(InvalidArgument)다.
    Result<int32> AddChanges(Span<const FixIdsUse> uses, usize begin, usize end, usize kept,
                             bool metadata, Array<FixIdsChange>& changes, usize& errors) noexcept {
        auto old = TryParseMetadataTextKey(uses[begin].id);
        if (!old) {
            return Result<int32>::Success(TextFixIdsCommandSuccess);
        }

        const usize first = changes.Size();
        for (usize index = begin; index < end; ++index) {
            if (index == kept) {
                continue;
            }

            auto asset = FixIdsAssetId(uses[index].asset);
            if (!asset) {
                return Result<int32>::Failure(asset.Error());
            }

            usize same = IndexNone;
            for (usize earlier = first; earlier < changes.Size() && same == IndexNone; ++earlier) {
                if (changes[earlier].asset == asset.Value().value) {
                    same = earlier;
                }
            }

            if (same != IndexNone) {
                ++errors;
                auto reported = Diagnose(uses[index].file, FixIdsSameAssetIdFormat,
                                         FixIdsAssetPath(uses[index].asset), asset.Value().value,
                                         FixIdsAssetPath(uses[changes[same].use].asset));
                if (!reported || reported.Value() != TextFixIdsCommandSuccess) {
                    return reported;
                }

                continue;
            }

            FixIdsChange change;
            change.use = index;
            change.metadata = metadata;
            if (kept != IndexNone) {
                change.kept = FixIdsAssetPath(uses[kept].asset);
            }

            change.asset = asset.Value().value;
            change.fresh = DeriveDuplicatedTextId(asset.Value(), old.Value());
            if (auto pushed = changes.TryPushBack(change); !pushed) {
                return tool_.Failed(pushed.Error());
            }
        }

        return Result<int32>::Success(TextFixIdsCommandSuccess);
    }

    // 같은 id 묶음 uses[begin, end)에서 남길 자리를 kept에 둔다: `--keep`이 고른 에셋, 없으면 첫
    // 에셋이다. 고른 `--keep`은 keepUsed에 표시한다. 반환: TextFixIdsCommandSuccess, 한 묶음에
    // `--keep` 에셋이 둘이면 사용법 줄을 쓴 TextFixIdsCommandUsage, 할당 실패면
    // TextFixIdsCommandFailed. Result 실패는 출력 실패다.
    Result<int32> ChooseKept(Span<const FixIdsUse> uses, usize begin, usize end,
                             Array<bool>& keepUsed, usize& kept) noexcept {
        usize chosen = IndexNone;
        for (usize index = begin; index < end; ++index) {
            const StringView path = FixIdsAssetPath(uses[index].asset);
            for (usize keep = 0; keep < keeps_.Size(); ++keep) {
                if (keeps_[keep].View() != path) {
                    continue;
                }

                keepUsed[keep] = true;
                if (chosen == IndexNone) {
                    chosen = index;
                    continue;
                }

                auto reason = TryFormat(tool_.TextMemory(),
                                        "--keep names two assets that share text id '{}': {} "
                                        "and {}",
                                        uses[begin].id, FixIdsAssetPath(uses[chosen].asset), path);
                if (!reason) {
                    return tool_.Failed(reason.Error());
                }

                return tool_.Usage(reason.Value().View());
            }
        }

        kept = chosen == IndexNone ? begin : chosen;
        return Result<int32>::Success(TextFixIdsCommandSuccess);
    }

    TextToolCommand tool_;
    Array<String> keeps_;
    TypeRegistry& types_;
    TextSyncAssetSource& assets_;
    TextSyncAssetWriter* writer_ = nullptr;
    // `--apply`를 받았다(writer_가 있다).
    bool apply_ = false;
};

} // namespace

Result<int32> RunTextFixIdsCommand(void* context, Span<const StringView> args,
                                   CommandletOutput& output) noexcept {
    if (output.write == nullptr || context == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    const TextSyncCommandContext& given = *static_cast<TextSyncCommandContext*>(context);
    if (given.types == nullptr || given.assets == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    TextFixIdsCommandRun run(output, *given.types, *given.assets, given.writer);
    return run.Run(args);
}

} // namespace rocks
