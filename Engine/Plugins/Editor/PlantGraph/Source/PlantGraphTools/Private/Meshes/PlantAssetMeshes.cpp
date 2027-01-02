#include <Core/Move.h>
#include <Mesh/StaticMesh/WithStaticMeshLodVertices.h>
#include <PlantGraphTools/Meshes/PlantAssetMeshes.h>
#include <Task/TaskLane.h>

// 에셋 관리자에서 식물 그래프의 메시를 읽는다(Docs/Design/Foliage 16.8절).
namespace rocks::plant {

namespace {

Result<void> CopyPlantTriangles(const StaticMeshLodVertices& lod, Array<Vec3>& positions,
                                Array<uint32>& indices) noexcept {
    if (lod.IndexCount() / 3 > PlantNodeTriangleLimit) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto sized = positions.TryResize(lod.VertexCount()); !sized) {
        return sized;
    }

    if (auto sized = indices.TryResize(lod.IndexCount()); !sized) {
        return sized;
    }

    for (uint32 vertex = 0; vertex < lod.VertexCount(); ++vertex) {
        positions[vertex] = lod.Position(vertex);
    }

    for (usize at = 0; at < lod.IndexCount(); ++at) {
        indices[at] = lod.Index(at);
    }

    return Result<void>::Success();
}

} // namespace

Result<PlantAssetMeshes::Entry*>
PlantAssetMeshes::Ensure(const SoftObjectRef<StaticMesh>& mesh) noexcept {
    using Out = Result<Entry*>;
    for (UniquePtr<Entry>& entry : entries_) {
        if (entry->reference.asset == mesh.asset &&
            entry->reference.objectPath.View() == mesh.objectPath.View()) {
            return Out::Success(entry.Get());
        }
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto copied = made.Value()->reference.TryAssign(mesh); !copied) {
        return Out::Failure(copied.Error());
    }

    Entry* const entry = made.Value().Get();
    auto added = entries_.TryPushBack(Move(made.Value()));
    return added ? Out::Success(entry) : Out::Failure(added.Error());
}

bool PlantAssetMeshes::NeedsLoad(const Entry& entry) const noexcept {
    if (!entry.load) {
        return true;
    }

    const Load& load = *entry.load;
    // 메모리가 모자랐던 것은 에셋의 잘못이 아니라, 한 번 알린 뒤에 다시 해 본다.
    return entry.hasToldMemory || (load.failure != ErrorCode::NotReady &&
                                   load.version.NeedsRequest(manager_, entry.reference.asset,
                                                             load.failure != ErrorCode::None));
}

Result<void> PlantAssetMeshes::Start(Entry& entry) noexcept {
    auto load = SharedPtr<Load>::TryMake(allocator_);
    if (!load) {
        return Result<void>::Failure(load.Error());
    }

    const AssetId asset = entry.reference.asset;
    auto ready = AssetReadyCallback::TryCreate(
        allocator_,
        [kept = load.Value()](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            kept->failure = lease ? ErrorCode::None : lease.Error();
            if (lease) {
                kept->lease = Move(lease.Value());
            }
        });
    if (!ready) {
        return Result<void>::Failure(ready.Error());
    }

    load.Value()->version.Note(manager_, asset);
    AssetRequest request;
    request.id = asset;
    auto ticket = manager_.RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    if (auto listening = manager_.OnReady(ticket.Value(), TaskLane::Game, Move(ready.Value()));
        !listening) {
        return listening;
    }

    entry.ticket = Move(ticket.Value());
    entry.load = Move(load.Value());
    entry.mesh = {};
    entry.failure = ErrorCode::None;
    entry.hasToldMemory = false;
    return Result<void>::Success();
}

Result<SharedPtr<const PlantSourceMesh>> PlantAssetMeshes::Read(const Entry& entry) noexcept {
    using Out = Result<SharedPtr<const PlantSourceMesh>>;
    const AssetLease& lease = entry.load->lease;
    ObjectHandle object = lease.Object();
    if (!entry.reference.objectPath.IsEmpty()) {
        auto found =
            manager_.FindLoadedObject(entry.reference.asset, entry.reference.objectPath.View());
        if (!found) {
            return Out::Failure(found.Error());
        }

        object = found.Value();
    }

    Array<Vec3> positions(allocator_);
    Array<uint32> indices(allocator_);
    auto read = WithStaticMeshLodVertices(manager_.Registry(), object, 0,
                                          [&](const StaticMeshLodVertices& lod) noexcept {
                                              return CopyPlantTriangles(lod, positions, indices);
                                          });
    if (!read) {
        return Out::Failure(read.Error());
    }

    auto mesh = SharedPtr<PlantSourceMesh>::TryMake(allocator_, allocator_);
    if (!mesh) {
        return Out::Failure(mesh.Error());
    }

    auto filled = mesh.Value()->Fill(Move(positions), Move(indices));
    return filled ? Out::Success(SharedPtr<const PlantSourceMesh>(Move(mesh.Value())))
                  : Out::Failure(filled.Error());
}

Result<SharedPtr<const PlantSourceMesh>>
PlantAssetMeshes::Find(const SoftObjectRef<StaticMesh>& mesh) noexcept {
    using Out = Result<SharedPtr<const PlantSourceMesh>>;
    auto ensured = Ensure(mesh);
    if (!ensured) {
        return Out::Failure(ensured.Error());
    }

    Entry& entry = *ensured.Value();
    if (NeedsLoad(entry)) {
        if (auto started = Start(entry); !started) {
            return Out::Failure(started.Error());
        }
    }

    if (entry.load->failure != ErrorCode::None) {
        entry.hasToldMemory = entry.load->failure == ErrorCode::OutOfMemory;
        return Out::Failure(entry.load->failure);
    }

    if (!entry.mesh && entry.failure == ErrorCode::None) {
        auto read = Read(entry);
        if (read) {
            entry.mesh = Move(read.Value());
        } else if (read.Error() == ErrorCode::OutOfMemory) {
            return read;
        } else {
            entry.failure = read.Error();
        }
    }

    return entry.mesh ? Out::Success(entry.mesh) : Out::Failure(entry.failure);
}

bool PlantAssetMeshes::IsLoading() const noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->load && entry->load->failure == ErrorCode::NotReady) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::plant
