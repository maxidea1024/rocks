#include <Localization/CodeTextId.h>

#include <ContentHashing/DeriveGuid.h>

namespace rocks {

namespace {

Span<const uint8> CodeTextBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

} // namespace

TextId CodeKeyTextId(StringView key) noexcept {
    const Span<const uint8> parts[] = {CodeTextBytes(key)};
    return DeriveGuid(CodeKeyTextIdDomain, Span<const Span<const uint8>>(parts));
}

uint64 CodeTextSourceRevision(StringView source) noexcept {
    const Span<const uint8> parts[] = {CodeTextBytes(source)};
    const uint64 revision =
        DeriveGuid(CodeTextSourceDomain, Span<const Span<const uint8>>(parts)).high;
    return revision == 0 ? 1 : revision;
}

} // namespace rocks
