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

Result<Text> MakeLocalizedText(const LocalizedTextDesc& desc) noexcept {
    if (desc.textNamespace.IsEmpty() || desc.key.IsEmpty()) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    return Text::Localized(CodeTextId(desc.textNamespace, desc.key),
                           CodeTextSourceRevision(desc.source), desc.source);
}

Result<String> ResolveLocalizedText(const LocalizedTextDesc& desc,
                                    const TextContextSnapshot& context) noexcept {
    auto text = MakeLocalizedText(desc);
    if (!text) {
        return Result<String>::Failure(text.Error());
    }

    auto resolved = ResolveText(text.Value(), context);
    if (!resolved) {
        return Result<String>::Failure(resolved.Error());
    }

    // 번역 언어에서 원문으로 보이는 일은 알린다(조용히 대체하지 않는다). 원문 언어(빈 사슬)는 진단이
    // 없다.
    const TextResolveDiagnostics& diagnostics = resolved.Value().diagnostics;
    const StringView culture =
        context.Chain().IsEmpty() ? StringView() : context.Chain()[0].Culture();
    if (diagnostics.staleTranslations > 0) {
        Log::Warning(LogLocalization,
                     "Text '{Namespace}:{Key}' has a stale translation in the chain starting at "
                     "{Culture}; showing the source text",
                     desc.textNamespace, desc.key, culture);
    } else if (diagnostics.missingTranslations > 0) {
        Log::Warning(LogLocalization,
                     "Text '{Namespace}:{Key}' has no translation in the chain starting at {Culture}; "
                     "showing the source text",
                     desc.textNamespace, desc.key, culture);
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
