#include <MaterialSchema/MaterialCollectionSignature.h>

#include <Base/Endian.h>
#include <ContentHashing/ContentHasher.h>

// 파라미터 컬렉션 layout의 서명이다(Docs/Design/MaterialSystem 9.9절).
namespace rocks::material {

ContentHash MaterialCollectionSignature(Span<const MaterialCollectionEntry> entries,
                                        usize vectors) noexcept {
    ContentHasher hasher;
    const auto add = [&hasher](uint64 value) noexcept {
        uint8 bytes[sizeof(uint64)];
        StoreLittleEndian(bytes, value);
        hasher.Update(Span<const uint8>(bytes));
    };
    add(vectors);
    for (const MaterialCollectionEntry& entry : entries) {
        add(entry.parameterId.high);
        add(entry.parameterId.low);
        add((static_cast<uint64>(entry.vector) << 8) | entry.component);
    }

    return hasher.Finish();
}

} // namespace rocks::material
