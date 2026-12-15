#include <Localization/MetadataTextId.h>

#include <ContentHashing/DeriveGuid.h>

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

} // namespace rocks
