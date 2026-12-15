#include <Localization/MetadataTextId.h>

#include <ContentHashing/DeriveGuid.h>
#include <Core/Guid.h>

namespace rocks {

TextId MetadataTextId(Guid owner, Guid item, MetadataTextKind kind) noexcept {
    const GuidByteArray ownerBytes = GuidBytes(owner);
    const GuidByteArray itemBytes = GuidBytes(item);
    const uint8 kindByte = static_cast<uint8>(kind);
    const Span<const uint8> parts[] = {ownerBytes.View(), itemBytes.View(),
                                       Span<const uint8>(&kindByte, 1)};
    return DeriveGuid(MetadataTextIdDomain, Span<const Span<const uint8>>(parts));
}

TextId CategoryTextId(StringView path) noexcept {
    const Span<const uint8> parts[] = {
        Span<const uint8>(reinterpret_cast<const uint8*>(path.Data()), path.ByteCount())};
    return DeriveGuid(CategoryTextIdDomain, Span<const Span<const uint8>>(parts));
}

namespace {

// 표준형(8-4-4-4-12)의 하이픈 자리다.
constexpr usize MetadataKeyHyphens[] = {8, 13, 18, 23};

bool IsMetadataKeyHyphen(usize index) noexcept {
    for (const usize hyphen : MetadataKeyHyphens) {
        if (index == hyphen) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<TextId> TryParseMetadataTextKey(StringView key) noexcept {
    if (key.ByteCount() != MetadataTextKeyChars) {
        return Result<TextId>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < key.ByteCount(); ++index) {
        const char c = key.Data()[index];
        const bool hexDigit = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (IsMetadataKeyHyphen(index) ? c != '-' : !hexDigit) {
            return Result<TextId>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto parsed = TryParseGuid(key);
    if (!parsed || parsed.Value() == Guid{}) {
        return Result<TextId>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<TextId>::Success(parsed.Value());
}

} // namespace rocks
