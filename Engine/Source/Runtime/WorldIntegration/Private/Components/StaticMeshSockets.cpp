#include <Base/Compiler.h>
#include <Core/Text/NamePool.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshSocketInfo.h>

// 정적 메시의 소켓이다(Docs/Design/EngineRuntime 30.3.1절).
namespace rocks {

const StaticMeshSocketInfo* StaticMeshSocketSet::Find(StringView name) const noexcept {
    for (const StaticMeshSocketInfo& socket : sockets) {
        const StringView candidate = socket.name.View();
        if (candidate.ByteCount() == name.ByteCount() &&
            candidate.StartsWith(name, StringComparison::IgnoreAsciiCase)) {
            return &socket;
        }
    }

    return nullptr;
}

Result<void> ReadStaticMeshSockets(const StaticMesh& mesh, NamePool& names,
                                   StaticMeshLoadInfo& out) noexcept {
    out.sockets.Reset();
    if (mesh.sockets.Size() == 0) {
        return Result<void>::Success();
    }

    Allocator& allocator = out.collisionElements.GetAllocator();
    auto made = SharedPtr<StaticMeshSocketSet>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    for (const MeshSocket& socket : mesh.sockets) {
        // 이름이 없는 소켓은 찾을 수 없다.
        if (socket.name.IsNone()) {
            continue;
        }

        auto text = names.Acquire(socket.name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        StaticMeshSocketInfo info(allocator);
        info.local = Transform(socket.relativeRotation.ToQuaternion(), socket.relativeLocation,
                               socket.relativeScale);
        if (!info.local.IsValid()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (auto named = info.name.TryAssign(text.Value().View()); !named) {
            return named;
        }

        if (auto added = made.Value()->sockets.TryPushBack(Move(info)); !added) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (made.Value()->sockets.Size() != 0) {
        out.sockets = SharedPtr<const StaticMeshSocketSet>(Move(made.Value()));
    }

    return Result<void>::Success();
}

Result<void> ShareOrCopySockets(const SharedPtr<const StaticMeshSocketSet>& source,
                                Allocator& allocator,
                                SharedPtr<const StaticMeshSocketSet>& target) noexcept {
    target.Reset();
    if (!source) {
        return Result<void>::Success();
    }

    if (&source->sockets.GetAllocator() == &allocator) {
        target = source;
        return Result<void>::Success();
    }

    auto made = SharedPtr<StaticMeshSocketSet>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    for (const StaticMeshSocketInfo& socket : source->sockets) {
        StaticMeshSocketInfo copy(allocator);
        copy.local = socket.local;
        if (!copy.name.TryAssign(socket.name.View()) ||
            !made.Value()->sockets.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    target = SharedPtr<const StaticMeshSocketSet>(Move(made.Value()));
    return Result<void>::Success();
}

const StaticMeshSocketInfo* StaticMeshComponent::FindSocket(StringView socket) const noexcept {
    return loadedMesh_.sockets && !socket.IsEmpty() ? loadedMesh_.sockets->Find(socket) : nullptr;
}

bool StaticMeshComponent::HasAnySockets() const noexcept {
    return static_cast<bool>(loadedMesh_.sockets);
}

Result<void> StaticMeshComponent::CollectSockets(Array<ComponentSocket>& out) const noexcept {
    if (!loadedMesh_.sockets) {
        return Result<void>::Success();
    }

    for (const StaticMeshSocketInfo& socket : loadedMesh_.sockets->sockets) {
        ComponentSocket item(out.GetAllocator());
        if (!item.name.TryAssign(socket.name.View()) || !out.TryPushBack(Move(item))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

bool StaticMeshComponent::HasSocket(StringView socket) const noexcept {
    return FindSocket(socket) != nullptr;
}

Result<Transform> StaticMeshComponent::GetSocketTransform(StringView socket,
                                                          TransformSpace space) const noexcept {
    const StaticMeshSocketInfo* const found = FindSocket(socket);
    if (found == nullptr) {
        return MeshComponent::GetSocketTransform(socket, space);
    }

    const Transform local = PlaceSocket(found->local);
    if (space == TransformSpace::Component) {
        return Result<Transform>::Success(local);
    }

    // 성분별로 합성한다(UE FTransform 곱). 비균일 배율의 부모에서도 실패하지 않는다.
    const Transform world(WorldQuaternion(), WorldLocation(), WorldScale3D());
    return Result<Transform>::Success(
        Transform3d::MultiplyDiscardShear(local.ToTransform3d(), world.ToTransform3d())
            .ToTransform());
}

Transform StaticMeshComponent::PlaceSocket(const Transform& socket) const noexcept {
    return socket;
}

void StaticMeshComponent::NotifySocketsMoved() noexcept {
    const bool has = HasAnySockets();
    if (!has && !hadSockets_) {
        return;
    }

    hadSockets_ = has;
    NotifyChildSocketsChanged();
}

} // namespace rocks
