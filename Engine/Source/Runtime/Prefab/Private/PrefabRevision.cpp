#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Prefab/PrefabRevision.h>
#include <WorldBody/WorldBody.h>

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

void UpdateDomain(ContentHasher& hasher, const char* domain, usize bytes) noexcept {
    UpdateLittle<sizeof(uint32)>(hasher, bytes);
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(domain), bytes));
}

// resolvedRevision의 기준 자리·중첩 수다(PF2는 기준·중첩이 없다 — PF6이 채운다).
constexpr uint8 NoBase = 0;
constexpr uint32 NoNested = 0;

} // namespace

ContentHash ComputePrefabContentRevision(Span<const uint8> body,
                                         Span<const PrefabNodeInfo> nodeInfo) noexcept {
    ContentHasher hasher;
    UpdateDomain(hasher, PrefabContentRevisionDomain, sizeof(PrefabContentRevisionDomain) - 1);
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

Result<ContentHash> ComputePrefabResolvedRevision(Allocator& allocator, TypeRegistry& types,
                                                  ClassDefaultsConfiguration configuration,
                                                  const PrefabResolveKeyInput& input) noexcept {
    ContentHasher hasher;
    UpdateDomain(hasher, PrefabResolvedRevisionDomain, sizeof(PrefabResolvedRevisionDomain) - 1);
    const uint8 config = static_cast<uint8>(configuration);
    hasher.Update(Span<const uint8>(&config, 1));
    hasher.Update(Span<const uint8>(input.contentRevision.bytes, ContentHash::Bytes));
    hasher.Update(Span<const uint8>(&NoBase, 1));
    UpdateLittle<sizeof(uint32)>(hasher, NoNested);
    UpdateLittle<sizeof(uint32)>(hasher, input.objectCount);
    UpdateLittle<sizeof(uint32)>(hasher, input.bodyTypes.Size());
    WorldTypeFingerprint fingerprint(allocator);
    for (const WorldBodyType& row : input.bodyTypes) {
        fingerprint.subobjects.Clear();
        if (auto made =
                WorldTypeFingerprints(allocator, types, row.type, configuration, fingerprint);
            !made) {
            return Result<ContentHash>::Failure(made.Error());
        }

        hasher.Update(GuidBytes(row.type).View());
        UpdateLittle<sizeof(uint32)>(hasher, row.schemaVersion);
        hasher.Update(Span<const uint8>(row.classDefaults.bytes, ContentHash::Bytes));
        UpdateLittle<sizeof(uint32)>(hasher, fingerprint.schemaVersion);
        hasher.Update(Span<const uint8>(fingerprint.classDefaults.bytes, ContentHash::Bytes));
        UpdateLittle<sizeof(uint32)>(hasher, fingerprint.subobjects.Size());
        for (const ContentHash& subobject : fingerprint.subobjects) {
            hasher.Update(Span<const uint8>(subobject.bytes, ContentHash::Bytes));
        }
    }

    UpdateLittle<sizeof(uint32)>(hasher, input.bodySubobjects.Size());
    for (const WorldBodySubobject& row : input.bodySubobjects) {
        // 소유 타입이 본문 타입 표 밖이면 등록됐는지 본다(미등록은 키 전 실패 — 3.11절).
        bool listed = false;
        for (const WorldBodyType& type : input.bodyTypes) {
            listed = listed || type.type == row.owner;
        }

        if (!listed) {
            if (auto lease = types.Acquire(row.owner); !lease) {
                return Result<ContentHash>::Failure(lease.Error());
            }
        }

        hasher.Update(GuidBytes(row.owner).View());
        hasher.Update(GuidBytes(row.subobject).View());
        hasher.Update(Span<const uint8>(row.defaults.bytes, ContentHash::Bytes));
    }

    return Result<ContentHash>::Success(hasher.Finish());
}

} // namespace rocks
