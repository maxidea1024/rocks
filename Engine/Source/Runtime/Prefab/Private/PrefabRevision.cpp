#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Platform/Memory.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabVanished.h>
#include <WorldBody/WorldBody.h>

// 프리팹 contentRevision 해시다(Docs/Design/Prefab 11.4절·15.3절 형식 v2 — 도메인·길이 접두는
// DeriveGuid와 같은 꼴).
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

// resolvedRevision의 기준 자리 표지다(15.5절).
constexpr uint8 NoBase = 0;
constexpr uint8 HasBase = 1;
// 등록되지 않은 본문 타입의 표지다(등록된 타입의 행은 EditorOnly 여부 0·1로 끝난다).
constexpr uint8 UnregisteredType = 2;
// contentRevision 별칭 칸 표지다(별칭이 있을 때만 쓴다).
constexpr uint8 AliasSection = 1;
// contentRevision 중첩 배치 틀 칸 표지다(틀 있는 중첩 배치가 있을 때만 쓴다 — Docs/Design/Prefab/
// 24-Pf7e3OneLevel.ko.md 16.33.2절 O2).
constexpr uint8 EntityFrameSection = 2;
// 접두 별칭 칸 표지다(24-Pf7e3OneLevel 16.33.12절 — 별칭이 있을 때만 틀 칸 뒤에 둔다).
constexpr uint8 PathAliasSection = 3;
// 노드 별칭 대상 경로 칸 표지다(25-Pf7e3c2Session 16.33.16절 S12 — 대상 경로가 빈 별칭만 있으면
// 쓰지 않아 그 해시는 그대로다).
constexpr uint8 AliasTargetSection = 4;

void UpdateByte(ContentHasher& hasher, uint8 value) noexcept {
    hasher.Update(Span<const uint8>(&value, 1));
}

void UpdateGuid(ContentHasher& hasher, const Guid& value) noexcept {
    hasher.Update(GuidBytes(value).View());
}

void UpdateGuids(ContentHasher& hasher, Span<const Guid> values) noexcept {
    UpdateLittle<sizeof(uint32)>(hasher, values.Size());
    for (const Guid& value : values) {
        UpdateGuid(hasher, value);
    }
}

void UpdateBytes(ContentHasher& hasher, Span<const uint8> bytes) noexcept {
    UpdateLittle<sizeof(uint64)>(hasher, bytes.Size());
    hasher.Update(bytes);
}

void UpdateText(ContentHasher& hasher, StringView text) noexcept {
    UpdateBytes(hasher,
                Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

// double 하나의 비트다(-0.0은 0.0으로 — 같은 값이 같은 해시).
void UpdateDouble(ContentHasher& hasher, double value) noexcept {
    const double normalized = value == 0.0 ? 0.0 : value;
    UpdateLittle<sizeof(uint64)>(hasher, platform::BitCast<uint64>(normalized));
}

void UpdateTransform(ContentHasher& hasher, const Transform& transform) noexcept {
    UpdateDouble(hasher, transform.rotation.x);
    UpdateDouble(hasher, transform.rotation.y);
    UpdateDouble(hasher, transform.rotation.z);
    UpdateDouble(hasher, transform.rotation.w);
    UpdateDouble(hasher, transform.translation.x);
    UpdateDouble(hasher, transform.translation.y);
    UpdateDouble(hasher, transform.translation.z);
    UpdateDouble(hasher, transform.scale.x);
    UpdateDouble(hasher, transform.scale.y);
    UpdateDouble(hasher, transform.scale.z);
}

// Name 원문(None은 길이 0)이다. names가 null이면 None만 받는다(빈 집합 길 — InvalidArgument).
Result<void> UpdateName(ContentHasher& hasher, NamePool* names, Name name) noexcept {
    if (name.IsNone()) {
        UpdateLittle<sizeof(uint64)>(hasher, 0);
        return Result<void>::Success();
    }

    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = names->Acquire(name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    UpdateText(hasher, lease.Value().View());
    return Result<void>::Success();
}

Result<void> HashOverrideSet(ContentHasher& hasher, NamePool* names,
                             const PrefabOverrideSet& set) noexcept {
    UpdateLittle<sizeof(uint32)>(hasher, set.addresses.Size());
    for (const PrefabNodeAddress& address : set.addresses) {
        UpdateGuids(hasher, address.instancePath.View());
        UpdateGuid(hasher, address.node);
    }

    UpdateLittle<sizeof(uint32)>(hasher, set.archetypeNodes);
    UpdateLittle<sizeof(uint32)>(hasher, set.values.Size());
    for (const PrefabValueOverride& value : set.values) {
        UpdateLittle<sizeof(uint32)>(hasher, value.address);
        UpdateGuids(hasher, value.path.View());
        UpdateLittle<sizeof(uint32)>(hasher, value.wireType);
        UpdateBytes(hasher, value.payload.View());
    }

    UpdateLittle<sizeof(uint32)>(hasher, set.keys.Size());
    for (const PrefabKeyOverride& key : set.keys) {
        UpdateLittle<sizeof(uint32)>(hasher, key.address);
        UpdateGuids(hasher, key.path.View());
        UpdateLittle<sizeof(uint32)>(hasher, key.keyKind);
        UpdateBytes(hasher, key.key.View());
        UpdateByte(hasher, key.removed ? 1 : 0);
        UpdateLittle<sizeof(uint32)>(hasher, key.valueWireType);
        UpdateBytes(hasher, key.value.View());
    }

    UpdateLittle<sizeof(uint32)>(hasher, set.added.Size());
    for (const PrefabAddedNode& node : set.added) {
        UpdateByte(hasher, static_cast<uint8>(node.kind));
        UpdateLittle<sizeof(uint32)>(hasher, node.parent);
        UpdateGuid(hasher, node.subobject);
        UpdateGuid(hasher, node.type);
        if (auto named = UpdateName(hasher, names, node.name); !named) {
            return named;
        }

        UpdateLittle<sizeof(uint32)>(hasher, node.schemaVersion);
        UpdateBytes(hasher, node.record.View());
        UpdateGuid(hasher, node.prefab.asset.value);
        UpdateText(hasher, node.prefab.objectPath.View());
        UpdateTransform(hasher, node.transform);
    }

    UpdateLittle<sizeof(uint32)>(hasher, set.removed.Size());
    for (const uint32 address : set.removed) {
        UpdateLittle<sizeof(uint32)>(hasher, address);
    }

    UpdateLittle<sizeof(uint32)>(hasher, set.typeVersions.Size());
    for (const PrefabTypeVersion& version : set.typeVersions) {
        UpdateGuid(hasher, version.type);
        UpdateLittle<sizeof(uint32)>(hasher, version.version);
    }

    return Result<void>::Success();
}

// 빈 override 집합의 해시 입력이다(HashOverrideSet과 같은 byte — 배열 수 6개와 archetypeNodes가
// 모두 0).
void HashEmptyOverrideSet(ContentHasher& hasher) noexcept {
    constexpr usize EmptyOverrideSetCounts = 7;
    for (usize index = 0; index < EmptyOverrideSetCounts; ++index) {
        UpdateLittle<sizeof(uint32)>(hasher, 0);
    }
}

Result<ContentHash> ComputeContentRevision(NamePool* names, Span<const uint8> body,
                                           Span<const PrefabNodeInfo> nodeInfo,
                                           const PrefabCompositionView& composition) noexcept {
    ContentHasher hasher;
    UpdateDomain(hasher, PrefabContentRevisionDomain, sizeof(PrefabContentRevisionDomain) - 1);
    UpdateLittle<sizeof(uint64)>(hasher, body.Size());
    hasher.Update(body);
    UpdateLittle<sizeof(uint32)>(hasher, nodeInfo.Size());
    for (const PrefabNodeInfo& info : nodeInfo) {
        UpdateGuid(hasher, info.node);
        UpdateByte(hasher, static_cast<uint8>(info.kind));
        UpdateGuid(hasher, info.subobject);
    }

    UpdateGuid(hasher, composition.base.value);
    if (composition.overrides == nullptr) {
        HashEmptyOverrideSet(hasher);
    } else if (auto hashed = HashOverrideSet(hasher, names, *composition.overrides); !hashed) {
        return Result<ContentHash>::Failure(hashed.Error());
    }

    UpdateLittle<sizeof(uint32)>(hasher, composition.nested.Size());
    for (const PrefabPlacement& nested : composition.nested) {
        UpdateGuid(hasher, nested.instanceGuid);
        UpdateGuid(hasher, nested.prefab.asset.value);
        hasher.Update(Span<const uint8>(nested.baseRevision.bytes, ContentHash::Bytes));
        UpdateTransform(hasher, nested.transform);
        if (auto hashed = HashOverrideSet(hasher, names, nested.overrides); !hashed) {
            return Result<ContentHash>::Failure(hashed.Error());
        }
    }

    UpdateLittle<sizeof(uint32)>(hasher, composition.crossReferences.Size());
    for (const PrefabCrossReference& row : composition.crossReferences) {
        UpdateLittle<sizeof(uint32)>(hasher, row.referrer);
        UpdateLittle<sizeof(uint32)>(hasher, row.path.Size());
        for (const LevelExpandedReferenceStep& step : row.path) {
            UpdateGuid(hasher, step.field);
            UpdateLittle<sizeof(uint32)>(hasher, step.index);
            UpdateByte(hasher, step.indexed ? 1 : 0);
        }

        UpdateGuids(hasher, row.target.instancePath.View());
        UpdateGuid(hasher, row.target.node);
    }

    // 별칭 칸은 있을 때만 더한다(별칭 없는 prefab의 해시는 그대로 — Docs/Design/Prefab/
    // 23-Pf7eUnpack.ko.md 16.32.6절).
    if (!composition.aliases.IsEmpty()) {
        UpdateByte(hasher, AliasSection);
        UpdateLittle<sizeof(uint32)>(hasher, composition.aliases.Size());
        for (const PrefabNodeAlias& alias : composition.aliases) {
            UpdateGuids(hasher, alias.from.instancePath.View());
            UpdateGuid(hasher, alias.from.node);
            UpdateGuid(hasher, alias.to);
        }
    }

    // 틀 칸은 틀 있는 중첩 배치가 있을 때만 (원소 번호, 틀) 목록으로 더한다(중첩 원소 인코딩을
    // 바꾸지 않아 틀 없는 prefab의 해시는 그대로다).
    uint32 framed = 0;
    for (const PrefabPlacement& nested : composition.nested) {
        framed += nested.entityFrame.IsEmpty() ? 0 : 1;
    }

    if (framed != 0) {
        UpdateByte(hasher, EntityFrameSection);
        UpdateLittle<sizeof(uint32)>(hasher, framed);
        for (usize index = 0; index < composition.nested.Size(); ++index) {
            const PrefabPlacement& nested = composition.nested[index];
            if (nested.entityFrame.IsEmpty()) {
                continue;
            }

            UpdateLittle<sizeof(uint32)>(hasher, static_cast<uint32>(index));
            UpdateGuids(hasher, nested.entityFrame.View());
        }
    }

    if (!composition.pathAliases.IsEmpty()) {
        UpdateByte(hasher, PathAliasSection);
        UpdateLittle<sizeof(uint32)>(hasher, composition.pathAliases.Size());
        for (const PrefabPathAlias& alias : composition.pathAliases) {
            UpdateGuids(hasher, alias.from.View());
            UpdateGuid(hasher, alias.to);
        }
    }

    // 노드 별칭 대상 경로 칸은 (별칭 번호, toPath) 목록이다(대상 경로가 있는 별칭만).
    uint32 targeted = 0;
    for (const PrefabNodeAlias& alias : composition.aliases) {
        targeted += alias.toPath.IsEmpty() ? 0 : 1;
    }

    if (targeted != 0) {
        UpdateByte(hasher, AliasTargetSection);
        UpdateLittle<sizeof(uint32)>(hasher, targeted);
        for (usize index = 0; index < composition.aliases.Size(); ++index) {
            const PrefabNodeAlias& alias = composition.aliases[index];
            if (alias.toPath.IsEmpty()) {
                continue;
            }

            UpdateLittle<sizeof(uint32)>(hasher, static_cast<uint32>(index));
            UpdateGuids(hasher, alias.toPath.View());
        }
    }

    return Result<ContentHash>::Success(hasher.Finish());
}

} // namespace

Result<void> HashPrefabOverrideSet(ContentHasher& hasher, NamePool& names,
                                   const PrefabOverrideSet& set) noexcept {
    return HashOverrideSet(hasher, &names, set);
}

Result<ContentHash>
ComputePrefabContentRevision(NamePool& names, Span<const uint8> body,
                             Span<const PrefabNodeInfo> nodeInfo,
                             const PrefabCompositionView& composition) noexcept {
    return ComputeContentRevision(&names, body, nodeInfo, composition);
}

ContentHash ComputePrefabContentRevision(Span<const uint8> body,
                                         Span<const PrefabNodeInfo> nodeInfo) noexcept {
    // 빈 구성에는 Name이 없어 실패하지 않는다.
    auto revision = ComputeContentRevision(nullptr, body, nodeInfo, PrefabCompositionView{});
    return revision ? revision.Value() : ContentHash{};
}

ContentHash MakePrefabCookedRevision(const ContentHash& walked, uint32 flattenVersion) noexcept {
    ContentHasher hasher;
    UpdateDomain(hasher, PrefabCookedRevisionDomain, sizeof(PrefabCookedRevisionDomain) - 1);
    UpdateLittle<sizeof(uint32)>(hasher, flattenVersion);
    hasher.Update(Span<const uint8>(walked.bytes, ContentHash::Bytes));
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
    if (input.baseKey == nullptr) {
        UpdateByte(hasher, NoBase);
    } else {
        UpdateByte(hasher, HasBase);
        hasher.Update(Span<const uint8>(input.baseKey->bytes, ContentHash::Bytes));
    }

    UpdateLittle<sizeof(uint32)>(hasher, input.referencedKeys.Size());
    for (const ContentHash& referenced : input.referencedKeys) {
        hasher.Update(Span<const uint8>(referenced.bytes, ContentHash::Bytes));
    }

    UpdateLittle<sizeof(uint32)>(hasher, input.objectCount);
    UpdateLittle<sizeof(uint32)>(hasher, input.bodyTypes.Size());
    WorldTypeFingerprint fingerprint(allocator);
    // 사라진 선언 부분의 타입은 등록되지 않았을 수 있다. 그런 본문이면 미등록 표지를 섞고 계속한다
    // (살아 있는 노드가 그 타입을 쓰면 해석이 거부한다 — Docs/Design/Prefab/
    // 39-VanishedSubobjects.ko.md 16.46.6절).
    bool vanished = false;
    if (configuration == ClassDefaultsConfiguration::Editor) {
        auto found = HasVanishedPrefabSubobjects(types, input.bodySubobjects);
        if (!found) {
            return Result<ContentHash>::Failure(found.Error());
        }

        vanished = found.Value();
    }

    for (const WorldBodyType& row : input.bodyTypes) {
        fingerprint.subobjects.Clear();
        if (auto made =
                WorldTypeFingerprints(allocator, types, row.type, configuration, fingerprint);
            !made) {
            if (vanished && made.Error() == ErrorCode::NotFound) {
                hasher.Update(GuidBytes(row.type).View());
                UpdateLittle<sizeof(uint32)>(hasher, row.schemaVersion);
                hasher.Update(Span<const uint8>(row.classDefaults.bytes, ContentHash::Bytes));
                UpdateByte(hasher, UnregisteredType);
                continue;
            }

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

        UpdateByte(hasher, fingerprint.editorOnly ? 1 : 0);
    }

    UpdateLittle<sizeof(uint32)>(hasher, input.bodySubobjects.Size());
    for (const WorldBodySubobject& row : input.bodySubobjects) {
        // 소유 타입이 본문 타입 표 밖이면 등록됐는지 본다(미등록은 키 전 실패 — 3.11절).
        bool listed = false;
        for (const WorldBodyType& type : input.bodyTypes) {
            listed = listed || type.type == row.owner;
        }

        if (!listed) {
            if (auto lease = types.Acquire(row.owner);
                !lease && !(vanished && lease.Error() == ErrorCode::NotFound)) {
                return Result<ContentHash>::Failure(lease.Error());
            }
        }

        hasher.Update(GuidBytes(row.owner).View());
        hasher.Update(GuidBytes(row.subobject).View());
        hasher.Update(Span<const uint8>(row.defaults.bytes, ContentHash::Bytes));
    }

    // 추가 노드 타입은 본문 표 밖이라 지금 지문만 섞는다(저장 스키마 버전은 contentRevision의
    // override 해시에 있다 — 16.37.2절 C5 6).
    UpdateLittle<sizeof(uint32)>(hasher, input.addedTypes.Size());
    for (const TypeId& type : input.addedTypes) {
        fingerprint.subobjects.Clear();
        if (auto made = WorldTypeFingerprints(allocator, types, type, configuration, fingerprint);
            !made) {
            return Result<ContentHash>::Failure(made.Error());
        }

        hasher.Update(GuidBytes(type).View());
        UpdateLittle<sizeof(uint32)>(hasher, fingerprint.schemaVersion);
        hasher.Update(Span<const uint8>(fingerprint.classDefaults.bytes, ContentHash::Bytes));
        UpdateLittle<sizeof(uint32)>(hasher, fingerprint.subobjects.Size());
        for (const ContentHash& subobject : fingerprint.subobjects) {
            hasher.Update(Span<const uint8>(subobject.bytes, ContentHash::Bytes));
        }

        UpdateByte(hasher, fingerprint.editorOnly ? 1 : 0);
    }

    return Result<ContentHash>::Success(hasher.Finish());
}

Result<void> AppendPrefabAddedTypes(const PrefabOverrideSet& overrides,
                                    Span<const PrefabPlacement> nested,
                                    Array<TypeId>& out) noexcept {
    auto append = [&](const PrefabOverrideSet& set) noexcept {
        for (const PrefabAddedNode& node : set.added) {
            if (node.kind != PrefabAddedNodeKind::Object || node.type == Guid{}) {
                continue;
            }

            if (auto pushed = out.TryPushBack(node.type); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    };
    if (auto own = append(overrides); !own) {
        return own;
    }

    for (const PrefabPlacement& placement : nested) {
        if (auto placed = append(placement.overrides); !placed) {
            return placed;
        }
    }

    algo::Sort(out.View(), &GuidLess);
    usize kept = 0;
    for (usize index = 0; index < out.Size(); ++index) {
        if (kept != 0 && out[kept - 1] == out[index]) {
            continue;
        }

        out[kept++] = out[index];
    }

    while (out.Size() > kept) {
        (void)out.TryPopBack();
    }

    return Result<void>::Success();
}

} // namespace rocks
