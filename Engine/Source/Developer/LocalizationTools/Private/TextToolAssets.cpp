#include "TextToolCommand.h"

#include <AssetDatabase/LocalizedAssetPath.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Algorithms.h>
#include <Core/Text/String.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/AssetTextGather.h>
#include <LocalizationTools/TextSync.h>
#include <LocalizationTools/TextSyncAssetSource.h>

// text-* 명령의 에셋 문구 모으기다(Docs/Design/Localization 7.3절 "LZ5c3d1 구현 규칙"·"LZ5c3e1
// 구현 규칙" — text-sync와 text-check가 같이 쓴다). 언어별 에셋 판 보고(text-check --assets —
// 6.5절 "LZ5d1 구현 규칙")도 같은 열거를 쓴다.
namespace rocks {

namespace {

constexpr char ToolAssetPathSeparator = '/';
constexpr StringView ToolAssetPathSeparatorText = "/";

// 마운트 접두 뒤 경로(rest)가 비지 않고 빈 구성 요소(`//`·끝 `/`)가 없는지 본다.
bool ToolAssetPathRestValid(StringView rest) noexcept {
    if (rest.IsEmpty() || rest.Data()[rest.ByteCount() - 1] == ToolAssetPathSeparator) {
        return false;
    }

    for (usize index = 0; index < rest.ByteCount(); ++index) {
        const bool separator = rest.Data()[index] == ToolAssetPathSeparator;
        if (separator && (index == 0 || rest.Data()[index - 1] == ToolAssetPathSeparator)) {
            return false;
        }
    }

    return true;
}

// 접두 뒤 경로(rest — ToolAssetPathRestValid를 통과한 것)의 domain 이름이다: 첫 구성 요소이고,
// 구성 요소가 하나뿐이면(마운트 바로 아래 에셋) TextSyncAssetsRootDomain이다.
StringView ToolAssetDomainName(StringView rest) noexcept {
    for (usize index = 0; index < rest.ByteCount(); ++index) {
        if (rest.Data()[index] == ToolAssetPathSeparator) {
            return rest.SliceBytes(0, index);
        }
    }

    return TextSyncAssetsRootDomain;
}

// 정렬한 entries가 공급 계약(마운트 접두·빈 구성 요소 없음·경로 하나에 항목 하나)을 지키는지
// 본다. 어기면 InvalidArgument다.
Result<void> ToolAssetEntriesValid(Span<const TextSyncAssetEntry> entries,
                                   StringView prefix) noexcept {
    for (usize index = 0; index < entries.Size(); ++index) {
        const StringView path = entries[index].path.View();
        if (!path.StartsWith(prefix, StringComparison::CaseSensitive) ||
            !ToolAssetPathRestValid(
                path.SliceBytes(prefix.ByteCount(), path.ByteCount() - prefix.ByteCount()))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (index > 0 && path == entries[index - 1].path.View()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

// 공급이 준 entries를 path byte 순으로 정렬하고 공급 계약을 본다(ToolAssetEntriesValid).
Result<void> ToolSortAssetEntries(Array<TextSyncAssetEntry>& entries, StringView prefix) noexcept {
    algo::Sort(entries.View(),
               [](const TextSyncAssetEntry& left, const TextSyncAssetEntry& right) noexcept {
                   return StringView::CompareBytes(left.path.View(), right.path.View()) < 0;
               });

    return ToolAssetEntriesValid(entries.View(), prefix);
}

// 언어별 판이 하나라도 있는 원본 하나다(ReportLocalizedAssets — 판 언어는 따로 모은 테이블의
// [firstCulture, firstCulture + cultureCount)다).
struct ToolLocalizedSource {
    explicit ToolLocalizedSource(Allocator& allocator) noexcept : path(allocator) {
    }

    String path;
    usize firstCulture = 0;
    usize cultureCount = 0;
};

// 마운트 안 원본 하나의 비교 키와 항목 색인이다.
struct ToolLocalizedSourceKey {
    StringView key;
    usize entry = 0;
};

// 짝을 찾은 판 하나다(원본 항목 색인과 판 언어).
struct ToolLocalizedPair {
    usize source = 0;
    CultureTag culture;
};

bool ToolLocalizedKeyLess(const ToolLocalizedSourceKey& left,
                          const ToolLocalizedSourceKey& right) noexcept {
    return StringView::CompareBytes(left.key, right.key) < 0;
}

bool ToolLocalizedPairLess(const ToolLocalizedPair& left, const ToolLocalizedPair& right) noexcept {
    if (left.source != right.source) {
        return left.source < right.source;
    }

    return StringView::CompareBytes(left.culture.View(), right.culture.View()) < 0;
}

// 판 경로 오류 하나를 진단으로 낸다(자리는 entry.file·행 0, 오류로 센다).
template <typename... Args>
Result<int32> ToolLocalizedError(TextToolCommand& tool, const TextSyncAssetEntry& entry,
                                 usize& errors, StringView format, const Args&... args) noexcept {
    auto message = TryFormat(tool.TextMemory(), format, args...);
    if (!message) {
        return tool.Failed(message.Error());
    }

    ++errors;
    if (auto printed = tool.PrintDiagnostic(true, entry.file.View(), 0, 0, message.Value().View());
        !printed) {
        return Result<int32>::Failure(printed.Error());
    }

    return Result<int32>::Success(TextToolExitSuccess);
}

// 판 언어 폴더 검사 실패의 진단이다(LocalizedCultureFolder::Valid가 아닐 때).
Result<int32> ToolLocalizedCultureError(TextToolCommand& tool, const TextSyncAssetEntry& entry,
                                        StringView folder, LocalizedCultureFolder checked,
                                        usize& errors) noexcept {
    const StringView path = entry.path.View();
    switch (checked) {
    case LocalizedCultureFolder::NotNormalized: {
        // NotNormalized는 Parse가 받은 이름이다.
        auto tag = CultureTag::Parse(folder);
        if (!tag) {
            return Result<int32>::Failure(ErrorCode::InvalidArgument);
        }

        return ToolLocalizedError(tool, entry, errors,
                                  "localized asset {} is in the culture folder '{}'; use '{}'",
                                  path, folder, tag.Value().View());
    }
    case LocalizedCultureFolder::SourceCulture:
        return ToolLocalizedError(tool, entry, errors,
                                  "localized asset {} is in the culture folder '{}', the source "
                                  "culture (the original asset is that version)",
                                  path, folder);
    case LocalizedCultureFolder::Pseudo:
        return ToolLocalizedError(tool, entry, errors,
                                  "localized asset {} is in the culture folder '{}', a pseudo "
                                  "culture (pseudo text has no assets)",
                                  path, folder);
    case LocalizedCultureFolder::UnknownLanguage:
        return ToolLocalizedError(
            tool, entry, errors,
            "localized asset {} is in the culture folder '{}', an unknown language", path, folder);
    case LocalizedCultureFolder::Valid:
        // 부른 쪽은 Valid가 아닐 때만 부른다(호출 계약 위반).
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    case LocalizedCultureFolder::NotCulture:
        break;
    }

    return ToolLocalizedError(
        tool, entry, errors,
        "localized asset {} is in the culture folder '{}', which is not a culture tag", path,
        folder);
}

// 마운트 하나의 정렬한 entries에서 판을 원본과 짝짓는다(판 경로 오류는 진단). 짝지은 원본은
// sources(path byte 순)에, 판 언어는 cultures에 붙이고 짝지은 판 수를 variants에 더한다.
Result<int32> ToolPairLocalizedAssets(TextToolCommand& tool, Span<const TextSyncAssetEntry> entries,
                                      Array<ToolLocalizedSource>& sources,
                                      Array<CultureTag>& cultures, usize& variants,
                                      usize& errors) noexcept {
    Allocator& memory = tool.TextMemory();
    Array<LogicalPath> paths(memory);
    for (const TextSyncAssetEntry& entry : entries) {
        auto parsed = ParseLogicalPath(memory, entry.path.View(), nullptr);
        if (!parsed) {
            if (parsed.Error() == ErrorCode::InvalidArgument) {
                return Result<int32>::Failure(ErrorCode::InvalidArgument);
            }

            return tool.Failed(parsed.Error());
        }

        if (auto pushed = paths.TryPushBack(Move(parsed.Value())); !pushed) {
            return tool.Failed(pushed.Error());
        }
    }

    // 비교 키가 같은 경로 둘은 같은 에셋이다(공급 계약 위반 — 색인은 키마다 에셋 하나다). 그래서
    // 판과 원본의 짝은 하나로 정해지고, 한 원본에 같은 언어 판이 둘 붙지 않는다.
    Array<ToolLocalizedSourceKey> allKeys(memory);
    for (usize index = 0; index < paths.Size(); ++index) {
        if (auto pushed = allKeys.TryPushBack(ToolLocalizedSourceKey{paths[index].Key(), index});
            !pushed) {
            return tool.Failed(pushed.Error());
        }
    }

    algo::Sort(allKeys.View(), ToolLocalizedKeyLess);
    for (usize index = 1; index < allKeys.Size(); ++index) {
        if (allKeys[index].key == allKeys[index - 1].key) {
            return Result<int32>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Array<ToolLocalizedSourceKey> keys(memory);
    for (const ToolLocalizedSourceKey& key : allKeys) {
        if (SplitLocalizedAssetPath(paths[key.entry]).kind != LocalizedAssetPathKind::Source) {
            continue;
        }

        if (auto pushed = keys.TryPushBack(key); !pushed) {
            return tool.Failed(pushed.Error());
        }
    }

    Array<ToolLocalizedPair> pairs(memory);
    for (usize index = 0; index < paths.Size(); ++index) {
        const TextSyncAssetEntry& entry = entries[index];
        const LocalizedAssetPathParts parts = SplitLocalizedAssetPath(paths[index]);
        if (parts.kind == LocalizedAssetPathKind::Source) {
            continue;
        }

        Result<int32> reported = Result<int32>::Success(TextToolExitSuccess);
        if (parts.kind == LocalizedAssetPathKind::NoCultureFolder) {
            reported = ToolLocalizedError(
                tool, entry, errors,
                "localized asset {} is not in a culture folder (Localized/<culture>/...)",
                entry.path.View());
        } else if (parts.kind == LocalizedAssetPathKind::Nested) {
            reported = ToolLocalizedError(tool, entry, errors,
                                          "localized asset {} is inside another Localized folder",
                                          entry.path.View());
        } else if (const LocalizedCultureFolder checked = CheckLocalizedAssetCulture(parts.culture);
                   checked != LocalizedCultureFolder::Valid) {
            reported = ToolLocalizedCultureError(tool, entry, parts.culture, checked, errors);
        } else {
            auto source = LocalizedAssetSourcePath(memory, paths[index]);
            if (!source) {
                return tool.Failed(source.Error());
            }

            const ToolLocalizedSourceKey wanted{source.Value().Key(), 0};
            const usize at = algo::LowerBound(keys.View(), wanted, ToolLocalizedKeyLess);
            if (at >= keys.Size() || keys[at].key != wanted.key) {
                reported = ToolLocalizedError(tool, entry, errors,
                                              "localized asset {} has no original asset {}",
                                              entry.path.View(), source.Value().Text());
            } else {
                auto tag = CultureTag::Parse(parts.culture);
                if (!tag) {
                    return Result<int32>::Failure(ErrorCode::InvalidArgument);
                }

                if (auto pushed = pairs.TryPushBack(ToolLocalizedPair{keys[at].entry, tag.Value()});
                    !pushed) {
                    return tool.Failed(pushed.Error());
                }
            }
        }

        if (!reported || reported.Value() != TextToolExitSuccess) {
            return reported;
        }
    }

    algo::Sort(pairs.View(), ToolLocalizedPairLess);
    variants += pairs.Size();
    for (usize index = 0; index < pairs.Size(); ++index) {
        if (index == 0 || pairs[index].source != pairs[index - 1].source) {
            ToolLocalizedSource added(memory);
            if (auto named = added.path.TryAssign(entries[pairs[index].source].path.View());
                !named) {
                return tool.Failed(named.Error());
            }

            added.firstCulture = cultures.Size();
            if (auto pushed = sources.TryPushBack(Move(added)); !pushed) {
                return tool.Failed(pushed.Error());
            }
        }

        if (auto pushed = cultures.TryPushBack(pairs[index].culture); !pushed) {
            return tool.Failed(pushed.Error());
        }

        ++sources[sources.Size() - 1].cultureCount;
    }

    return Result<int32>::Success(TextToolExitSuccess);
}

} // namespace

TextAssetCodeUse::TextAssetCodeUse() noexcept
    : key(TextAllocator()), asset(TextAllocator()), field(TextAllocator()), file(TextAllocator()) {
}

Result<int32> TextToolCommand::ListRootAssets(TextSyncAssetSource& source, usize root,
                                              bool announceUnread, String& prefix,
                                              Array<TextSyncAssetEntry>& entries,
                                              bool& mounted) noexcept {
    entries.Clear();
    mounted = true;
    String mount(TextMemory());
    if (auto named = MountName(root, mount); !named) {
        return Failed(named.Error());
    }

    String content(TextMemory());
    if (auto folder = ContentFolder(root, content); !folder) {
        return Failed(folder.Error());
    }

    // 엔진·프로젝트 마운트는 늘 있어야 한다(없으면 ListAssets가 WrongContext로 끝낸다).
    if (root != EngineRoot && root != ProjectRoot()) {
        auto has = source.HasMount(mount.View());
        if (!has) {
            return Failed(has.Error());
        }

        mounted = has.Value();
    }

    if (!mounted) {
        auto exists = FolderExists(content.View());
        if (!exists) {
            return Failed(exists.Error());
        }

        // 한 실행에서 뿌리마다 한 줄이다(ReportLocalizedAssets는 GatherAssets 뒤에 다시 훑는다).
        if (exists.Value() && announceUnread) {
            if (auto printed = Print(CommandletStream::Output,
                                     "{}: the asset texts of {} are not read because the project "
                                     "does not enable the plugin; its text files are kept\n",
                                     name_, mount.View());
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        return Result<int32>::Success(TextToolExitSuccess);
    }

    auto spelled = prefix.TryAssign(mount.View());
    if (spelled) {
        spelled = prefix.TryAppend(ToolAssetPathSeparatorText);
    }

    if (!spelled) {
        return Failed(spelled.Error());
    }

    if (auto listed = source.ListAssets(mount.View(), content.View(), entries); !listed) {
        return Failed(listed.Error());
    }

    if (auto valid = ToolSortAssetEntries(entries, prefix.View()); !valid) {
        return Result<int32>::Failure(valid.Error());
    }

    return Result<int32>::Success(TextToolExitSuccess);
}

Result<int32> TextToolCommand::GatherAssets(TextSyncAssetSource& source,
                                            Array<TextAssetCodeUse>* codeUses,
                                            TextAssetCounts& counts) noexcept {
    for (usize root = 0; root < Roots().Size(); ++root) {
        String prefix(TextMemory());
        Array<TextSyncAssetEntry> entries(TextMemory());
        bool mounted = false;
        auto listed = ListRootAssets(source, root, true, prefix, entries, mounted);
        if (!listed || listed.Value() != TextToolExitSuccess) {
            return listed;
        }

        Roots()[root].keepAssets = !mounted;
        for (const TextSyncAssetEntry& entry : entries) {
            auto gathered = GatherAssetEntry(source, entry, prefix.View(), IsEngineSide(root),
                                             Roots()[root], codeUses, counts);
            if (!gathered || gathered.Value() != TextToolExitSuccess) {
                return gathered;
            }
        }
    }

    return Result<int32>::Success(TextToolExitSuccess);
}

Result<int32> TextToolCommand::ReportLocalizedAssets(TextSyncAssetSource& source,
                                                     Span<const CultureTag> cultures,
                                                     usize& errors) noexcept {
    Array<ToolLocalizedSource> sources(TextMemory());
    Array<CultureTag> sourceCultures(TextMemory());
    usize variants = 0;
    for (usize root = 0; root < Roots().Size(); ++root) {
        String prefix(TextMemory());
        Array<TextSyncAssetEntry> entries(TextMemory());
        bool mounted = false;
        auto listed = ListRootAssets(source, root, false, prefix, entries, mounted);
        if (!listed || listed.Value() != TextToolExitSuccess) {
            return listed;
        }

        auto paired = ToolPairLocalizedAssets(*this, entries.View(), sources, sourceCultures,
                                              variants, errors);
        if (!paired || paired.Value() != TextToolExitSuccess) {
            return paired;
        }
    }

    if (auto printed =
            Print(CommandletStream::Output, "text-check: {} localized assets for {} assets\n",
                  variants, sources.Size());
        !printed) {
        return Result<int32>::Failure(printed.Error());
    }

    Array<usize> missing(TextMemory());
    for (const CultureTag& culture : cultures) {
        missing.Clear();
        ErrorCode matchError = ErrorCode::None;
        for (usize index = 0; index < sources.Size(); ++index) {
            const ToolLocalizedSource& row = sources[index];
            auto chosen = SelectCultureFolders(
                culture,
                Span<const CultureTag>(sourceCultures.Data() + row.firstCulture, row.cultureCount));
            if (!chosen) {
                matchError = chosen.Error();
                break;
            }

            if (chosen.Value().count != 0) {
                continue;
            }

            if (auto pushed = missing.TryPushBack(index); !pushed) {
                return Failed(pushed.Error());
            }
        }

        if (matchError != ErrorCode::None) {
            ++errors;
            if (auto printed = Print(CommandletStream::Error,
                                     "text-check: error: the localized assets for {} could not be "
                                     "matched ({})\n",
                                     culture.View(), StringView(ErrorCodeName(matchError)));
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }

            continue;
        }

        if (auto printed =
                Print(CommandletStream::Output, "text-check: {} localized assets: {}/{}\n",
                      culture.View(), sources.Size() - missing.Size(), sources.Size());
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        for (const usize index : missing) {
            if (auto printed =
                    Print(CommandletStream::Output, "  missing {}\n", sources[index].path.View());
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }
    }

    return Result<int32>::Success(TextToolExitSuccess);
}

Result<int32> TextToolCommand::GatherAssetEntry(TextSyncAssetSource& source,
                                                const TextSyncAssetEntry& entry, StringView prefix,
                                                bool engine, TextSyncRoot& root,
                                                Array<TextAssetCodeUse>* codeUses,
                                                TextAssetCounts& counts) noexcept {
    ++counts.assets;
    auto asset = TryFormat(TextMemory(), "{} {}", entry.path.View(), entry.id);
    if (!asset) {
        return Failed(asset.Error());
    }

    AssetTextGatherResult gathered;
    String reason(TextMemory());
    if (auto got = source.GatherAsset(entry, asset.Value().View(), gathered, reason); !got) {
        if (got.Error() == ErrorCode::OutOfMemory) {
            return Failed(got.Error());
        }

        ++counts.failures;
        auto message =
            TryFormat(TextMemory(), "the texts of asset {} could not be gathered ({}){}{}",
                      entry.path.View(), StringView(ErrorCodeName(got.Error())),
                      reason.View().IsEmpty() ? StringView() : StringView(": "), reason.View());
        if (!message) {
            return Failed(message.Error());
        }

        if (auto printed = PrintDiagnostic(true, entry.file.View(), 0, 0, message.Value().View());
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        return Result<int32>::Success(TextToolExitSuccess);
    }

    // 공급은 받은 asset 글자와 entry.file을 그대로 쓴다(어기면 계약 위반 — 다른 에셋의 문구로
    // 조용히 합쳐지지 않게).
    for (const TextSyncText& text : gathered.texts) {
        if (text.asset.View() != asset.Value().View() || text.file.View() != entry.file.View()) {
            return Result<int32>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const StringView path = entry.path.View();
    const StringView name = ToolAssetDomainName(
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
            return Failed(named.Error());
        }

        if (auto pushed = root.assetDomains.TryPushBack(Move(added)); !pushed) {
            return Failed(pushed.Error());
        }

        domain = &root.assetDomains[root.assetDomains.Size() - 1];
    }

    counts.texts += gathered.texts.Size();
    for (TextSyncText& text : gathered.texts) {
        if (auto pushed = domain->texts.TryPushBack(Move(text)); !pushed) {
            return Failed(pushed.Error());
        }
    }

    if (codeUses == nullptr) {
        return Result<int32>::Success(TextToolExitSuccess);
    }

    for (AssetCodeTextUse& use : gathered.codeTexts) {
        TextAssetCodeUse added;
        added.engine = engine;
        added.key = Move(use.key);
        added.field = Move(use.field);
        if (auto named = added.asset.TryAssign(asset.Value().View()); !named) {
            return Failed(named.Error());
        }

        if (auto filed = added.file.TryAssign(entry.file.View()); !filed) {
            return Failed(filed.Error());
        }

        if (auto pushed = codeUses->TryPushBack(Move(added)); !pushed) {
            return Failed(pushed.Error());
        }
    }

    return Result<int32>::Success(TextToolExitSuccess);
}

} // namespace rocks
