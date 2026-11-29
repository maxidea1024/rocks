#include <Renderer/Renderer.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

Renderer::Renderer(Allocator& allocator) noexcept
    : allocator_(&allocator), meshes_(allocator), scenes_(allocator) {
}

Renderer::~Renderer() {
    // 장면이 먼저 메시 사용자 수를 내린다(메시 표 검사와 맞춘다).
    for (UniquePtr<RenderScene>& scene : scenes_) {
        scene->Clear(meshes_);
    }
}

Result<void> Renderer::ApplyFrame(const RendererFramePacket& packet) noexcept {
    auto scene = FindOrCreateScene(packet.scene);
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    // 장면 행·메시 표 용량을 먼저 확보한다(할당 실패면 packet 전체가 바뀌지 않는다 — 22.3절 개정
    // 23).
    if (auto reserved = scene.Value()->Reserve(packet.changes); !reserved) {
        return reserved;
    }

    if (auto reserved = meshes_.Reserve(packet.changes.meshAdds); !reserved) {
        return reserved;
    }

    const uint64 frame = frame_ + 1;
    if (auto added = AddMeshes(packet.changes); !added) {
        return added;
    }

    if (auto applied = scene.Value()->ApplyInstanceChanges(packet.changes, meshes_, frame);
        !applied) {
        return applied;
    }

    RemoveMeshes(packet.changes);
    frame_ = frame;
    return Result<void>::Success();
}

Result<void> Renderer::RemoveScene(RenderSceneId id) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->Id() == id) {
            scenes_[index]->Clear(meshes_);
            return scenes_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

const RenderScene* Renderer::FindScene(RenderSceneId id) const noexcept {
    for (const UniquePtr<RenderScene>& scene : scenes_) {
        if (scene->Id() == id) {
            return scene.Get();
        }
    }

    return nullptr;
}

Result<RenderScene*> Renderer::FindOrCreateScene(RenderSceneId id) noexcept {
    for (UniquePtr<RenderScene>& scene : scenes_) {
        if (scene->Id() == id) {
            return Result<RenderScene*>::Success(scene.Get());
        }
    }

    if (auto reserved = scenes_.TryEnsureCapacity(scenes_.Size() + 1); !reserved) {
        return Result<RenderScene*>::Failure(reserved.Error());
    }

    auto created = UniquePtr<RenderScene>::TryMake(*allocator_, *allocator_, id);
    if (!created) {
        return Result<RenderScene*>::Failure(created.Error());
    }

    RenderScene* scene = created.Value().Get();
    (void)scenes_.TryPushBack(Move(created.Value()));
    return Result<RenderScene*>::Success(scene);
}

Result<void> Renderer::AddMeshes(const SceneChangeList& changes) noexcept {
    for (const RenderMeshAdd& add : changes.meshAdds) {
        auto added = meshes_.Add(add.id, add.desc);
        if (added) {
            continue;
        }

        if (added.Error() == ErrorCode::OutOfMemory) {
            return added;
        }

        ++meshContractViolations_;
        Log::Error(LogRenderer, "Render mesh add ignored for mesh {Index}:{Generation}: {Error}",
                   add.id.slot.index, add.id.slot.generation, ErrorCodeName(added.Error()));
    }

    return Result<void>::Success();
}

void Renderer::RemoveMeshes(const SceneChangeList& changes) noexcept {
    for (const RenderMeshId id : changes.meshRemoves) {
        if (auto removed = meshes_.Remove(id); !removed) {
            // Busy = 살아 있는 인스턴스가 쓰는 메시(메시는 남는다), StaleHandle = 없는 id.
            ++meshContractViolations_;
            Log::Error(LogRenderer,
                       "Render mesh remove ignored for mesh {Index}:{Generation}: {Error}",
                       id.slot.index, id.slot.generation, ErrorCodeName(removed.Error()));
        }
    }
}

} // namespace rocks::render
