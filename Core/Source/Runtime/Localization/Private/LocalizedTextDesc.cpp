#include <Localization/LocalizationLog.h>
#include <Localization/LocalizedTextDesc.h>

#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>

namespace rocks {

namespace {

Span<const uint8> BytesOf(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

} // namespace

TextId CodeTextId(StringView textNamespace, StringView key) noexcept {
    const Span<const uint8> parts[] = {BytesOf(textNamespace), BytesOf(key)};
    return DeriveGuid(CodeTextKeyDomain, Span<const Span<const uint8>>(parts));
}

uint64 CodeTextSourceRevision(StringView source) noexcept {
    const Span<const uint8> parts[] = {BytesOf(source)};
    const uint64 revision =
        DeriveGuid(CodeTextSourceDomain, Span<const Span<const uint8>>(parts)).high;
    return revision == 0 ? 1 : revision;
}

Result<Text> MakeLocalizedText(Allocator& allocator, const LocalizedTextDesc& desc) noexcept {
    if (desc.textNamespace.IsEmpty() || desc.key.IsEmpty()) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    return Text::Localized(allocator, CodeTextId(desc.textNamespace, desc.key),
                           CodeTextSourceRevision(desc.source), desc.source);
}

Result<String> ResolveLocalizedText(Allocator& allocator, const LocalizedTextDesc& desc,
                                    const CatalogSnapshot& catalog) noexcept {
    auto text = MakeLocalizedText(allocator, desc);
    if (!text) {
        return Result<String>::Failure(text.Error());
    }

    auto resolved = ResolveText(allocator, text.Value(), catalog);
    if (!resolved) {
        return Result<String>::Failure(resolved.Error());
    }

    // 번역을 실은 catalog에서 원문으로 보이는 일은 알린다(조용히 대체하지 않는다).
    const TextResolveDiagnostics& diagnostics = resolved.Value().diagnostics;
    if (catalog.IsValid() && diagnostics.staleTranslations > 0) {
        Log::Warning(LogLocalization,
                     "Text '{Namespace}:{Key}' has a stale translation in {Culture}; showing the "
                     "source text",
                     desc.textNamespace, desc.key, catalog.Culture());
    } else if (catalog.IsValid() && diagnostics.missingTranslations > 0) {
        Log::Warning(LogLocalization,
                     "Text '{Namespace}:{Key}' has no translation in {Culture}; showing the source "
                     "text",
                     desc.textNamespace, desc.key, catalog.Culture());
    }

    return Result<String>::Success(Move(resolved.Value().value));
}

Result<void> CheckLocalizedTextTable(Span<const LocalizedTextDesc> table) noexcept {
    for (usize index = 0; index < table.Size(); ++index) {
        const LocalizedTextDesc& entry = table[index];
        if (entry.textNamespace.IsEmpty() || entry.key.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize other = 0; other < index; ++other) {
            if (table[other].textNamespace == entry.textNamespace &&
                table[other].key == entry.key) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
