#include <Core/Move.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>

// 메시를 바꾸기 전의 준비 요청이다(Docs/Design/Renderer 53.14.8절).
namespace rocks::render {

bool RenderScene::HasWaitingMeshPrepares() const noexcept {
    for (const RenderMeshPrepareRequest& request : meshPrepares_) {
        if (request.source->IsWaiting()) {
            return true;
        }
    }

    return false;
}

void RenderScene::ReleaseSettledMeshPrepares(RenderMeshTable& meshes,
                                             RenderMaterialTable& materials) noexcept {
    for (usize index = meshPrepares_.Size(); index > 0; --index) {
        if (!meshPrepares_[index - 1].source->IsWaiting()) {
            RemoveMeshPrepare(index - 1, meshes, materials);
        }
    }
}

void RenderScene::RemoveMeshPrepare(usize index, RenderMeshTable& meshes,
                                    RenderMaterialTable& materials) noexcept {
    const RenderMeshPrepareRequest& request = meshPrepares_[index];
    meshes.RemoveUser(request.mesh);
    for (const RenderMaterialId material : request.materials) {
        if (!material.IsNull()) {
            materials.RemoveUser(material);
        }
    }

    (void)meshPrepares_.TryRemoveAt(index);
}

void RenderScene::FailMeshPrepare(uint32 row, RenderMeshTable& meshes,
                                  RenderMaterialTable& materials) noexcept {
    for (usize index = 0; index < meshPrepares_.Size(); ++index) {
        if (meshPrepares_[index].instance.slot.index == row) {
            meshPrepares_[index].source->Fail(ErrorCode::NotFound);
            RemoveMeshPrepare(index, meshes, materials);
            return;
        }
    }
}

void RenderScene::ApplyMeshPrepares(const SceneChangeList& changes, RenderMeshTable& meshes,
                                    RenderMaterialTable& materials) noexcept {
    for (const RenderInstanceMeshPrepare& prepare : changes.meshPrepares) {
        if (!CheckLive(prepare.id, "mesh prepare")) {
            prepare.source->Fail(ErrorCode::InvalidArgument);
            continue;
        }

        const RenderInstanceKind kind = kind_[prepare.id.slot.index];
        const char* const reason =
            kind == RenderInstanceKind::Particles
                ? "particle instances have no mesh"
                : MeshSectionsViolation(kind, meshes.Find(prepare.mesh), prepare.sectionMaterials,
                                        {}, materials);
        if (reason != nullptr) {
            Violation("mesh prepare", prepare.id, reason);
            prepare.source->Fail(ErrorCode::InvalidArgument);
            continue;
        }

        RenderMeshPrepareRequest request(*allocator_);
        request.instance = prepare.id;
        request.mesh = prepare.mesh;
        request.source = prepare.source;
        if (!request.materials.TryAppend(prepare.sectionMaterials) ||
            !meshPrepares_.TryEnsureCapacity(meshPrepares_.Size() + 1)) {
            prepare.source->Fail(ErrorCode::OutOfMemory);
            continue;
        }

        // 새 것의 사용자를 먼저 센다. 앞의 것과 같을 수 있다.
        meshes.AddUser(prepare.mesh);
        for (const RenderMaterialId material : prepare.sectionMaterials) {
            if (!material.IsNull()) {
                materials.AddUser(material);
            }
        }

        for (usize index = meshPrepares_.Size(); index > 0; --index) {
            if (meshPrepares_[index - 1].instance == prepare.id) {
                meshPrepares_[index - 1].source->Cancel();
                RemoveMeshPrepare(index - 1, meshes, materials);
            }
        }

        (void)meshPrepares_.TryPushBack(Move(request));
    }
}

} // namespace rocks::render
