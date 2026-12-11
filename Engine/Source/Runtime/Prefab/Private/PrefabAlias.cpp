#include "PrefabArchetypeFinish.h"
#include <Base/Guid.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabLimits.h>

// 프리팹 주소 별칭이다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 U14).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabAlias{"Prefab"};

// Guid 사슬 사전 순 비교다(-1·0·1).
int ComparePrefabAliasPath(Span<const Guid> left, Span<const Guid> right) noexcept {
    const usize shared = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < shared; ++index) {
        if (GuidLess(left[index], right[index])) {
            return -1;
        }

        if (GuidLess(right[index], left[index])) {
            return 1;
        }
    }

    return left.Size() < right.Size() ? -1 : (left.Size() > right.Size() ? 1 : 0);
}

Result<void> PrefabAliasCorrupt(AssetId asset, AssetDiagnostic* failure,
                                const char* what) noexcept {
    Log::Error(LogPrefabAlias, "Prefab {Prefab} node aliases are malformed: {What}", asset.value,
               StringView(what));
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
        failure->code = AssetDiagnosticCode::CorruptPackage;
        failure->error = ErrorCode::CorruptData;
        failure->asset = asset;
    }

    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 정규화 실패를 진단에 쓰고 out을 빈 집합으로 둔다.
Result<void> FailPrefabAliasCanonical(const PrefabArchetype& archetype, PrefabOverrideSet& out,
                                      AssetDiagnosticCode code, ErrorCode error,
                                      AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        failure->code = code;
        failure->error = error;
        failure->asset = archetype.Asset();
    }

    ClearPrefabOverrideSet(out);
    return Result<void>::Failure(error);
}

} // namespace

bool SamePrefabInstancePath(Span<const Guid> left, Span<const Guid> right) noexcept {
    return ComparePrefabAliasPath(left, right) == 0;
}

bool PrefabNodeAliasLess(const PrefabNodeAlias& left, const PrefabNodeAlias& right) noexcept {
    const int path =
        ComparePrefabAliasPath(left.from.instancePath.View(), right.from.instancePath.View());
    return path != 0 ? path < 0 : GuidLess(left.from.node, right.from.node);
}

Result<void> CheckPrefabAssetAliases(AssetId asset, Span<const PrefabNodeAlias> aliases,
                                     bool hasBody, bool variant,
                                     AssetDiagnostic* failure) noexcept {
    if (aliases.IsEmpty()) {
        return Result<void>::Success();
    }

    // 별칭은 본문 노드를 가리킨다 — variant·본문 없는 prefab에는 없다.
    if (variant || !hasBody) {
        return PrefabAliasCorrupt(asset, failure,
                                  "a variant or a prefab without a body has aliases");
    }

    if (aliases.Size() > MaxPrefabNodeAliases) {
        return PrefabAliasCorrupt(asset, failure, "there are more aliases than the limit");
    }

    for (usize index = 0; index < aliases.Size(); ++index) {
        const PrefabNodeAlias& alias = aliases[index];
        if (alias.from.instancePath.IsEmpty() ||
            alias.from.instancePath.Size() > MaxPrefabNestingDepth) {
            return PrefabAliasCorrupt(asset, failure, "an alias source path is empty or too deep");
        }

        for (const Guid& step : alias.from.instancePath) {
            if (step == Guid{}) {
                return PrefabAliasCorrupt(asset, failure,
                                          "an alias source path holds an empty instance id");
            }
        }

        if (alias.from.node == Guid{} || alias.to == Guid{}) {
            return PrefabAliasCorrupt(asset, failure, "an alias has an empty node");
        }

        if (index != 0 && !PrefabNodeAliasLess(aliases[index - 1], alias)) {
            return PrefabAliasCorrupt(asset, failure, "the aliases are not sorted or repeat");
        }
    }

    return Result<void>::Success();
}

Result<void> AppendPrefabAssetAliasParts(Span<const PrefabNodeAlias> aliases,
                                         Array<PrefabArchetypePartAlias>& out) noexcept {
    if (!out.TryReserve(out.Size() + aliases.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Allocator& allocator = out.GetAllocator();
    for (const PrefabNodeAlias& alias : aliases) {
        PrefabArchetypePartAlias part(allocator);
        if (!part.from.instancePath.TryAppend(alias.from.instancePath.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        part.from.node = alias.from.node;
        part.to.node = alias.to;
        (void)out.TryPushBack(Move(part));
    }

    return Result<void>::Success();
}

Result<void> AppendPrefabLayerAliasParts(const PrefabArchetype& layer, Span<const Guid> prefix,
                                         Array<PrefabArchetypePartAlias>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    for (const PrefabArchetypeAlias& alias : layer.Aliases()) {
        // 올린 from이 경로 한도를 넘으면 버린다(풀기 전 그 깊이 주소는 입력 한도로 만들 수 없었다).
        if (prefix.Size() + alias.from.instancePath.Size() > MaxPrefabNestingDepth) {
            continue;
        }

        PrefabArchetypePartAlias part(allocator);
        const PrefabArchetypePath& row = layer.Paths()[layer.NodePaths()[alias.node]];
        if (!part.from.instancePath.TryAppend(prefix) ||
            !part.from.instancePath.TryAppend(alias.from.instancePath.View()) ||
            !part.to.instancePath.TryAppend(prefix) ||
            !part.to.instancePath.TryAppend(row.path.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        part.from.node = alias.from.node;
        part.to.node = layer.NodeInfo()[alias.node].node;
        if (!out.TryPushBack(Move(part))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> CanonicalizePrefabOverrideSet(const PrefabArchetype& archetype,
                                           const PrefabOverrideSet& in, PrefabOverrideSet& out,
                                           AssetDiagnostic* failure,
                                           Array<uint8>* collided) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    if (collided != nullptr) {
        collided->Clear();
    }

    if (auto copied = CopyPrefabOverrideSet(in, out); !copied) {
        return FailPrefabAliasCanonical(archetype, out, AssetDiagnosticCode::None, copied.Error(),
                                        failure);
    }

    if (archetype.Aliases().IsEmpty()) {
        return Result<void>::Success();
    }

    // 원형 노드 번호마다 그 노드로 풀린 주소 번호 + 1이다(0 = 아직 없음).
    Array<uint32> owners(out.addresses.GetAllocator());
    if (!owners.TryResize(archetype.NodeCount())) {
        return FailPrefabAliasCanonical(archetype, out, AssetDiagnosticCode::None,
                                        ErrorCode::OutOfMemory, failure);
    }

    const usize archetypeNodes =
        in.archetypeNodes < out.addresses.Size() ? in.archetypeNodes : out.addresses.Size();
    if (collided != nullptr && !collided->TryResize(archetypeNodes)) {
        return FailPrefabAliasCanonical(archetype, out, AssetDiagnosticCode::None,
                                        ErrorCode::OutOfMemory, failure);
    }
    for (usize index = 0; index < archetypeNodes; ++index) {
        PrefabNodeAddress& address = out.addresses[index];
        auto found = archetype.FindNode(address);
        if (!found) {
            continue;
        }

        const uint32 node = found.Value();
        if (owners[node] != 0) {
            Log::Error(LogPrefabAlias,
                       "Prefab {Prefab} override addresses {First} and {Second} resolve to one "
                       "node through node aliases",
                       archetype.Asset().value, owners[node], index + 1);
            if (collided != nullptr) {
                (*collided)[index] = 1;
                continue;
            }

            return FailPrefabAliasCanonical(archetype, out,
                                            AssetDiagnosticCode::PrefabAliasCollision,
                                            ErrorCode::InvalidArgument, failure);
        }

        owners[node] = static_cast<uint32>(index + 1);
        if (auto made = archetype.NodeAddress(node, address); !made) {
            return FailPrefabAliasCanonical(archetype, out, AssetDiagnosticCode::None, made.Error(),
                                            failure);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
