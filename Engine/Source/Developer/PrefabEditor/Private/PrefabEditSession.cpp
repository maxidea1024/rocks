#include <Core/Guid.h>
#include <Prefab/PrefabArchetype.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <World/World.h>

// 프리팹 편집 열기·NodeGuid 세션이다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.7절 PF3d).
namespace rocks {

PrefabEditSession::PrefabEditSession(Allocator& allocator) noexcept
    : actors_(allocator), nodes_(allocator) {
}

Result<Guid> PrefabEditSession::NodeGuid(ObjectHandle node) noexcept {
    if (node.IsNull()) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    if (const Guid* found = nodes_.Find(node)) {
        return Result<Guid>::Success(*found);
    }

    auto issued = TryNewGuid();
    if (!issued) {
        return Result<Guid>::Failure(issued.Error());
    }

    if (auto inserted = nodes_.Insert(node, issued.Value()); !inserted) {
        return Result<Guid>::Failure(inserted.Error());
    }

    return issued;
}

PrefabNodeGuids PrefabEditSession::Guids() noexcept {
    return PrefabNodeGuids{&PrefabEditSession::Lookup, this};
}

void PrefabEditSession::Forget(ObjectHandle node) noexcept {
    (void)nodes_.Erase(node);
}

void PrefabEditSession::Clear() noexcept {
    asset_ = AssetId{};
    actors_.Clear();
    nodes_.Clear();
}

Result<Guid> PrefabEditSession::Lookup(ObjectHandle node, void* user) noexcept {
    return static_cast<PrefabEditSession*>(user)->NodeGuid(node);
}

Result<void> OpenPrefabForEditing(PrefabWorld& prefabs,
                                  const SharedPtr<const PrefabArchetype>& archetype,
                                  ObjectHandle level, PrefabEditSession& out,
                                  AssetDiagnostic* failure) noexcept {
    out.Clear();
    const AssetId asset = archetype ? archetype->Asset() : AssetId{};
    auto outOfMemory = [&]() noexcept {
        out.Clear();
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->error = ErrorCode::OutOfMemory;
            failure->asset = asset;
        }

        return Result<void>::Failure(ErrorCode::OutOfMemory);
    };

    // 할당은 모두 편입 전에 끝낸다(편입 뒤 실패하면 연 Actor가 안전 지점까지 남는다). 대응표
    // 대상은 선언 subobject가 아니고 root가 아닌 노드다 — World 본문에서 root ⇔ Actor라(저장이
    // Outer 없는 Actor만 root로 받고 World에는 Actor 아래 Actor가 없다) 저장이 NodeGuid를 묻는
    // 노드와 같다.
    const usize nodeCount = archetype ? archetype->NodeInfo().Size() : 0;
    Array<ObjectHandle> nodes(prefabs.GetAllocator());
    Array<uint8> isRoot(prefabs.GetAllocator());
    if (!nodes.TryResize(nodeCount) || !isRoot.TryResize(nodeCount)) {
        return outOfMemory();
    }

    usize mapped = 0;
    if (archetype) {
        for (const uint32 at : archetype->Roots()) {
            if (at < nodeCount) {
                isRoot[at] = 1;
            }
        }

        const Span<const PrefabNodeInfo> info = archetype->NodeInfo();
        for (usize index = 0; index < nodeCount; ++index) {
            if (info[index].kind == PrefabNodeKind::Object && isRoot[index] == 0) {
                ++mapped;
            }
        }

        if (!out.nodes_.Reserve(mapped) || !out.actors_.TryReserve(archetype->Roots().Size())) {
            return outOfMemory();
        }
    }

    auto placed = PlacePrefabArchetype(prefabs, archetype, level, nodes.View(), failure);
    if (!placed) {
        out.Clear();
        return Result<void>::Failure(placed.Error());
    }

    // 용량을 확보했으므로 아래는 실패하지 않는다.
    const Span<const PrefabNodeInfo> info = archetype->NodeInfo();
    for (usize index = 0; index < nodeCount; ++index) {
        if (info[index].kind == PrefabNodeKind::Object && isRoot[index] == 0) {
            (void)out.nodes_.Insert(nodes[index], info[index].node);
        }
    }

    (void)out.actors_.TryAppend(placed.Value().actors.View());
    out.asset_ = asset;
    return Result<void>::Success();
}

} // namespace rocks
