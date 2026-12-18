#include "TextToolCommand.h"

#include <Core/Algorithms.h>
#include <Core/Text/String.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/AssetTextGather.h>
#include <LocalizationTools/TextSync.h>
#include <LocalizationTools/TextSyncAssetSource.h>

// text-* 명령의 에셋 문구 모으기다(Docs/Design/Localization 7.3절 "LZ5c3d1 구현 규칙"·"LZ5c3e1
// 구현 규칙" — text-sync와 text-check가 같이 쓴다).
namespace rocks {

namespace {

// 에셋 마운트 하나다: 마운트, 논리 경로 접두, 문구를 쓸 루트가 프로젝트 루트인지(아니면 엔진 루트).
struct ToolAssetMountRow {
    TextSyncAssetMount mount;
    StringView prefix;
    bool project;
};

constexpr ToolAssetMountRow ToolAssetMounts[] = {
    {TextSyncAssetMount::Engine, "/Engine/", false},
    {TextSyncAssetMount::Game, "/Game/", true},
};

constexpr char ToolAssetPathSeparator = '/';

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

} // namespace

TextAssetCodeUse::TextAssetCodeUse() noexcept
    : key(TextAllocator()), asset(TextAllocator()), field(TextAllocator()), file(TextAllocator()) {
}

Result<int32> TextToolCommand::GatherAssets(TextSyncAssetSource& source,
                                            Array<TextAssetCodeUse>* codeUses,
                                            TextAssetCounts& counts) noexcept {
    for (const ToolAssetMountRow& row : ToolAssetMounts) {
        const usize rootIndex = row.project ? ProjectRoot() : EngineRoot;
        if (rootIndex == IndexNone) {
            continue;
        }

        String content(TextMemory());
        if (auto folder = ContentFolder(row.project, content); !folder) {
            return Failed(folder.Error());
        }

        Array<TextSyncAssetEntry> entries(TextMemory());
        if (auto listed = source.ListAssets(row.mount, content.View(), entries); !listed) {
            return Failed(listed.Error());
        }

        algo::Sort(entries.View(),
                   [](const TextSyncAssetEntry& left, const TextSyncAssetEntry& right) noexcept {
                       return StringView::CompareBytes(left.path.View(), right.path.View()) < 0;
                   });

        if (auto valid = ToolAssetEntriesValid(entries.View(), row.prefix); !valid) {
            return Result<int32>::Failure(valid.Error());
        }

        for (const TextSyncAssetEntry& entry : entries) {
            auto gathered = GatherAssetEntry(source, entry, row.prefix, !row.project,
                                             Roots()[rootIndex], codeUses, counts);
            if (!gathered || gathered.Value() != TextToolExitSuccess) {
                return gathered;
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
