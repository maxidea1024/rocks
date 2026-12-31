#include "PrefabArchetypeFinish.h"
#include <AssetRuntime/AssetDiagnosticCode.h>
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

Result<void> PrefabPathAliasCorrupt(AssetId asset, AssetDiagnostic* failure,
                                    const char* what) noexcept {
    Log::Error(LogPrefabAlias, "Prefab {Prefab} path aliases are malformed: {What}", asset.value,
               StringView(what));
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
        failure->code = AssetDiagnosticCode::CorruptPackage;
        failure->error = ErrorCode::CorruptData;
        failure->asset = asset;
    }

    return Result<void>::Failure(ErrorCode::CorruptData);
}

// path 경로로 풀리는 옛 경로를 되풀이로 넓혀 visit에 넘긴다(VisitPrefabAliasSources 본체 — 앞부분
// 길이마다 대상 색인으로 찾고, 바꿀 때마다 경로가 길어져 MaxPrefabNestingDepth에서 멈춘다).
Result<void> VisitPrefabAliasSourcesFrom(const PrefabArchetype& archetype, Span<const Guid> path,
                                         PrefabAliasSourceVisitor visit, void* user) noexcept {
    Guid buffer[MaxPrefabNestingDepth];
    for (usize length = 1; length <= path.Size(); ++length) {
        const Span<const Guid> to(path.Data(), length);
        for (uint32 at = archetype.FirstPathAliasTo(to); at != PrefabArchetype::AliasChainEnd;
             at = archetype.NextPathAliasTo(at)) {
            const PrefabArchetypePathAlias& alias = archetype.PathAliases()[at];
            const usize rest = path.Size() - length;
            if (alias.from.Size() + rest > MaxPrefabNestingDepth) {
                continue;
            }

            for (usize step = 0; step < alias.from.Size(); ++step) {
                buffer[step] = alias.from[step];
            }

            for (usize step = 0; step < rest; ++step) {
                buffer[alias.from.Size() + step] = path[length + step];
            }

            const Span<const Guid> old(buffer, alias.from.Size() + rest);
            if (auto visited = visit(old, user); !visited) {
                return visited;
            }

            if (auto deeper = VisitPrefabAliasSourcesFrom(archetype, old, visit, user); !deeper) {
                return deeper;
            }
        }
    }

    return Result<void>::Success();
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

bool PrefabPathAliasLess(const PrefabPathAlias& left, const PrefabPathAlias& right) noexcept {
    return ComparePrefabAliasPath(left.from.View(), right.from.View()) < 0;
}

Result<void> VisitPrefabAliasSources(const PrefabArchetype& archetype, Span<const Guid> path,
                                     PrefabAliasSourceVisitor visit, void* user) noexcept {
    if (archetype.PathAliases().IsEmpty() || path.Size() > MaxPrefabNestingDepth) {
        return Result<void>::Success();
    }

    return VisitPrefabAliasSourcesFrom(archetype, path, visit, user);
}

Result<void> CheckPrefabAssetPathAliases(AssetId asset, Span<const PrefabPathAlias> aliases,
                                         bool variant, AssetDiagnostic* failure) noexcept {
    if (aliases.IsEmpty()) {
        return Result<void>::Success();
    }

    if (variant) {
        return PrefabPathAliasCorrupt(asset, failure, "a variant has path aliases");
    }

    if (aliases.Size() > MaxPrefabPathAliases) {
        return PrefabPathAliasCorrupt(asset, failure, "there are more path aliases than the limit");
    }

    for (usize index = 0; index < aliases.Size(); ++index) {
        const PrefabPathAlias& alias = aliases[index];
        if (alias.from.Size() < 2 || alias.from.Size() > MaxPrefabNestingDepth) {
            return PrefabPathAliasCorrupt(asset, failure,
                                          "a path alias source is shorter than 2 or too deep");
        }

        for (const Guid& step : alias.from) {
            if (step == Guid{}) {
                return PrefabPathAliasCorrupt(asset, failure,
                                              "a path alias source holds an empty instance id");
            }
        }

        if (alias.to == Guid{}) {
            return PrefabPathAliasCorrupt(asset, failure, "a path alias has an empty target");
        }

        if (index != 0 && !PrefabPathAliasLess(aliases[index - 1], alias)) {
            return PrefabPathAliasCorrupt(asset, failure,
                                          "the path aliases are not sorted or repeat");
        }
    }

    return Result<void>::Success();
}

Result<void> AppendPrefabAssetPathAliasParts(Span<const PrefabPathAlias> aliases,
                                             Array<PrefabArchetypePartPathAlias>& out) noexcept {
    if (!out.TryReserve(out.Size() + aliases.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Allocator& allocator = out.GetAllocator();
    for (const PrefabPathAlias& alias : aliases) {
        PrefabArchetypePartPathAlias part(allocator);
        if (!part.from.TryAppend(alias.from.View()) || !part.to.TryPushBack(alias.to)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)out.TryPushBack(Move(part));
    }

    return Result<void>::Success();
}

Result<void> AppendPrefabLayerPathAliasParts(const PrefabArchetype& layer, Span<const Guid> prefix,
                                             Array<PrefabArchetypePartPathAlias>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    for (const PrefabArchetypePathAlias& alias : layer.PathAliases()) {
        // 올린 from이 경로 한도를 넘으면 버린다(그 깊이 주소는 만들 수 없었다).
        if (prefix.Size() + alias.from.Size() > MaxPrefabNestingDepth) {
            continue;
        }

        PrefabArchetypePartPathAlias part(allocator);
        if (!part.from.TryAppend(prefix) || !part.from.TryAppend(alias.from.View()) ||
            !part.to.TryAppend(prefix) || !part.to.TryAppend(alias.to.View()) ||
            !out.TryPushBack(Move(part))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

bool PrefabCookedAliasLess(const PrefabCookedAlias& left, const PrefabCookedAlias& right) noexcept {
    const int path =
        ComparePrefabAliasPath(left.from.instancePath.View(), right.from.instancePath.View());
    return path != 0 ? path < 0 : GuidLess(left.from.node, right.from.node);
}

bool PrefabCookedPathAliasLess(const PrefabCookedPathAlias& left,
                               const PrefabCookedPathAlias& right) noexcept {
    return ComparePrefabAliasPath(left.from.View(), right.from.View()) < 0;
}

Result<void> CheckPrefabCookedAliases(AssetId asset, Span<const PrefabCookedAlias> aliases,
                                      Span<const PrefabCookedPathAlias> pathAliases,
                                      AssetDiagnostic* failure) noexcept {
    auto validPath = [](Span<const Guid> path, usize minimum) noexcept {
        if (path.Size() < minimum || path.Size() > MaxPrefabNestingDepth) {
            return false;
        }

        for (const Guid& step : path) {
            if (step == Guid{}) {
                return false;
            }
        }

        return true;
    };
    if (aliases.Size() > MaxPrefabNodeAliases) {
        return PrefabAliasCorrupt(asset, failure, "there are more cooked aliases than the limit");
    }

    for (usize index = 0; index < aliases.Size(); ++index) {
        const PrefabCookedAlias& alias = aliases[index];
        if (!validPath(alias.from.instancePath.View(), 1) || alias.from.node == Guid{} ||
            !validPath(alias.to.instancePath.View(), 0) || alias.to.node == Guid{}) {
            return PrefabAliasCorrupt(asset, failure,
                                      "a cooked alias has an empty or too deep address");
        }

        if (index != 0 && !PrefabCookedAliasLess(aliases[index - 1], alias)) {
            return PrefabAliasCorrupt(asset, failure,
                                      "the cooked aliases are not sorted or repeat");
        }
    }

    if (pathAliases.Size() > MaxPrefabCookedPathAliases) {
        return PrefabPathAliasCorrupt(asset, failure,
                                      "there are more cooked path aliases than the limit");
    }

    for (usize index = 0; index < pathAliases.Size(); ++index) {
        const PrefabCookedPathAlias& alias = pathAliases[index];
        if (!validPath(alias.from.View(), 2) || !validPath(alias.to.View(), 1) ||
            alias.to.Size() >= alias.from.Size()) {
            return PrefabPathAliasCorrupt(
                asset, failure,
                "a cooked path alias source or target is empty, too deep or not shorter");
        }

        if (index != 0 && !PrefabCookedPathAliasLess(pathAliases[index - 1], alias)) {
            return PrefabPathAliasCorrupt(asset, failure,
                                          "the cooked path aliases are not sorted or repeat");
        }
    }

    return Result<void>::Success();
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

    // variant에는 별칭이 없다(세션 중첩이 없다).
    if (variant) {
        return PrefabAliasCorrupt(asset, failure, "a variant has aliases");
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

        // 본문 대상 별칭은 본문이 있어야 한다(대상 경로 별칭은 중첩 배치 아래를 가리킨다).
        if (alias.toPath.IsEmpty() && !hasBody) {
            return PrefabAliasCorrupt(asset, failure,
                                      "a prefab without a body has an alias to a body node");
        }

        if (alias.toPath.Size() >= MaxPrefabNestingDepth) {
            return PrefabAliasCorrupt(asset, failure, "an alias target path is too deep");
        }

        for (const Guid& step : alias.toPath) {
            if (step == Guid{}) {
                return PrefabAliasCorrupt(asset, failure,
                                          "an alias target path holds an empty instance id");
            }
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
        if (!part.from.instancePath.TryAppend(alias.from.instancePath.View()) ||
            !part.to.instancePath.TryAppend(alias.toPath.View())) {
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

    if (!archetype.HasAddressAliases()) {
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
                       "node through address aliases",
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
