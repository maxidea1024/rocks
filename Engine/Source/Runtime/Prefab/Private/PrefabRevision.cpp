#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Prefab/PrefabRevision.h>

// 프리팹 contentRevision 해시다(Docs/Design/Prefab 11.4절 — 도메인·길이 접두는 DeriveGuid와 같은
// 꼴).
namespace rocks {

namespace {

template <usize Size>
void UpdateLittle(ContentHasher& hasher, uint64 value) noexcept {
    uint8 bytes[Size];
    for (usize index = 0; index < Size; ++index) {
        bytes[index] = static_cast<uint8>(value >> (8 * index));
    }

    hasher.Update(Span<const uint8>(bytes, Size));
}

} // namespace

ContentHash ComputePrefabContentRevision(Span<const uint8> body,
                                         Span<const PrefabNodeInfo> nodeInfo) noexcept {
    ContentHasher hasher;
    const usize domainBytes = sizeof(PrefabContentRevisionDomain) - 1;
    UpdateLittle<sizeof(uint32)>(hasher, domainBytes);
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(PrefabContentRevisionDomain),
                                    domainBytes));
    UpdateLittle<sizeof(uint64)>(hasher, body.Size());
    hasher.Update(body);
    UpdateLittle<sizeof(uint32)>(hasher, nodeInfo.Size());
    for (const PrefabNodeInfo& info : nodeInfo) {
        hasher.Update(GuidBytes(info.node).View());
        const uint8 kind = static_cast<uint8>(info.kind);
        hasher.Update(Span<const uint8>(&kind, 1));
        hasher.Update(GuidBytes(info.subobject).View());
    }

    return hasher.Finish();
}

} // namespace rocks
