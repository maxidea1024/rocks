#include <Renderer/Renderer.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneVisibility.h>

namespace rocks::render {

Renderer::Renderer(Allocator& allocator, const RendererDesc& desc) noexcept
    : allocator_(&allocator), scheduler_(desc.scheduler), frameSlots_(desc.frameSlots),
      meshes_(allocator), scenes_(allocator), gpuScenes_(allocator), instanceIndices_(allocator),
      gpuSceneCapacity_(desc.gpuSceneCapacity), maxInstanceIndices_(desc.maxInstanceIndices),
      views_(allocator), history_(allocator) {
    if (desc.scheduler == nullptr || desc.frameSlots < MinFrameSlots ||
        desc.frameSlots > MaxFrameSlots || desc.gpuSceneCapacity == 0 ||
        desc.maxInstanceIndices == 0) {
        platform::Fatal(
            "RendererDesc needs a scheduler, frameSlots in MinFrameSlots..MaxFrameSlots, a GPU "
            "Scene capacity and an instance index limit");
    }
}

Renderer::~Renderer() {
    // 장면이 먼저 메시 사용자 수를 내린다(메시 표 검사와 맞춘다).
    for (UniquePtr<RenderScene>& scene : scenes_) {
        scene->Clear(meshes_);
    }
}

Result<void> Renderer::ApplyFrame(const RendererFramePacket& packet, uint64 frameNumber) noexcept {
    viewCount_ = 0;
    instanceIndices_.Clear();
    sceneConstants_ = SceneConstants{};
    // 프레임 번호는 장면마다 단조 증가한다(장면을 만들거나 메시를 추가하기 전에 본다 — 실패하면
    // 아무것도 바꾸지 않는다).
    const RenderScene* existing = FindScene(packet.scene);
    if (frameNumber == 0 || (existing != nullptr && frameNumber <= existing->LastFrame())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = FindOrCreateScene(packet.scene);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    RenderScene& scene = *scenes_[found.Value()];
    GpuScene& gpuScene = *gpuScenes_[found.Value()];
    // 장면 행·메시 표 용량을 먼저 확보한다(할당 실패면 packet 전체가 바뀌지 않는다 — 22.3절 개정
    // 23).
    if (auto reserved = scene.Reserve(packet.changes); !reserved) {
        return reserved;
    }

    if (auto reserved = meshes_.Reserve(packet.changes.meshAdds); !reserved) {
        return reserved;
    }

    const uint64 frame = frameNumber;
    if (auto added = AddMeshes(packet.changes); !added) {
        return added;
    }

    if (auto applied = scene.ApplyInstanceChanges(packet.changes, meshes_, frame); !applied) {
        return applied;
    }

    RemoveMeshes(packet.changes);
    frame_ = frame;
    lastScene_ = packet.scene;
    // GPU Scene 행·업로드 목록(22.7절)과 Scene 상수다. 메시 제거 뒤라도 살아 있는 행의 메시는
    // 남는다.
    if (auto updated = gpuScene.Update(scene, meshes_, frame); !updated) {
        return updated;
    }

    sceneConstants_.instanceCount = gpuScene.InstanceCount();
    if (auto built = BuildViews(packet, scene, gpuScene, frame); !built) {
        viewCount_ = 0;
        instanceIndices_.Clear();
        return built;
    }

    return Result<void>::Success();
}

Result<void> Renderer::RemoveScene(RenderSceneId id) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->Id() == id) {
            scenes_[index]->Clear(meshes_);
            (void)gpuScenes_.TryRemoveAt(index);
            usize kept = 0;
            for (usize entry = 0; entry < history_.Size(); ++entry) {
                if (!(history_[entry].scene == id)) {
                    history_[kept++] = history_[entry];
                }
            }

            (void)history_.TryResize(kept);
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

Result<usize> Renderer::FindOrCreateScene(RenderSceneId id) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->Id() == id) {
            return Result<usize>::Success(index);
        }
    }

    if (auto reserved = scenes_.TryEnsureCapacity(scenes_.Size() + 1); !reserved) {
        return Result<usize>::Failure(reserved.Error());
    }

    if (auto reserved = gpuScenes_.TryEnsureCapacity(gpuScenes_.Size() + 1); !reserved) {
        return Result<usize>::Failure(reserved.Error());
    }

    auto created = UniquePtr<RenderScene>::TryMake(*allocator_, *allocator_, id);
    if (!created) {
        return Result<usize>::Failure(created.Error());
    }

    auto gpu = UniquePtr<GpuScene>::TryMake(*allocator_, *allocator_,
                                            GpuSceneDesc{gpuSceneCapacity_, frameSlots_});
    if (!gpu) {
        return Result<usize>::Failure(gpu.Error());
    }

    (void)scenes_.TryPushBack(Move(created.Value()));
    (void)gpuScenes_.TryPushBack(Move(gpu.Value()));
    return Result<usize>::Success(scenes_.Size() - 1);
}

GpuScene* Renderer::FindGpuScene(RenderSceneId id) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->Id() == id) {
            return gpuScenes_[index].Get();
        }
    }

    return nullptr;
}

const GpuScene* Renderer::FindGpuScene(RenderSceneId id) const noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->Id() == id) {
            return gpuScenes_[index].Get();
        }
    }

    return nullptr;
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

bool Renderer::CheckView(const RendererFramePacket& packet, usize index) noexcept {
    const ViewDesc& desc = packet.views[index];
    const char* reason = ValidateViewDesc(desc);
    for (usize earlier = 0; reason == nullptr && earlier < index; ++earlier) {
        if (packet.views[earlier].id == desc.id) {
            reason = "view id appears twice in one packet";
        }
    }

    if (reason == nullptr) {
        return true;
    }

    ++viewContractViolations_;
    Log::Error(LogRenderer, "Render view {Index}:{Generation} ignored: {Reason}",
               desc.id.slot.index, desc.id.slot.generation, reason);
    return false;
}

Result<RenderViewResult*> Renderer::NextViewResult() noexcept {
    if (viewCount_ == views_.Size()) {
        if (auto pushed = views_.TryPushBack(RenderViewResult(*allocator_)); !pushed) {
            return Result<RenderViewResult*>::Failure(pushed.Error());
        }
    }

    return Result<RenderViewResult*>::Success(&views_[viewCount_++]);
}

Renderer::ViewHistoryEntry* Renderer::FindHistory(RenderSceneId scene, ViewId view) noexcept {
    for (ViewHistoryEntry& entry : history_) {
        if (entry.scene == scene && entry.view == view) {
            return &entry;
        }
    }

    return nullptr;
}

Result<void> Renderer::BuildViews(const RendererFramePacket& packet, const RenderScene& scene,
                                  const GpuScene& gpuScene, uint64 frame) noexcept {
    uint32 skipped = 0;
    const uint64 sceneFrame = scene.ApplyCount();
    for (usize index = 0; index < packet.views.Size(); ++index) {
        if (!CheckView(packet, index)) {
            continue;
        }

        const ViewDesc& desc = packet.views[index];
        auto made = MakeRenderView(desc);
        if (!made) {
            // 검사를 통과한 극단 입력이다(22.4절 개정 24 — 그 view만 뺀다).
            ++viewContractViolations_;
            Log::Error(LogRenderer, "Render view {Index}:{Generation} ignored: {Reason}",
                       desc.id.slot.index, desc.id.slot.generation,
                       "projection, inverse or frustum is not finite (extreme field of view, near "
                       "plane or width)");
            continue;
        }

        auto next = NextViewResult();
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        RenderViewResult& result = *next.Value();
        result.view = made.Value();
        // 이전 = 현재: 처음, cut, 그 장면의 직전 적용에 이 view가 없었음(22.4절 리뷰 M4). history는
        // 모든 view가 성공한 뒤 반영한다(중간 실패면 바꾸지 않는다).
        const ViewHistoryEntry* entry = FindHistory(scene.Id(), desc.id);
        result.historyReset = desc.cut || entry == nullptr || entry->sceneFrame + 1 != sceneFrame;
        const RenderView previous = result.historyReset ? result.view : entry->previous;
        FillViewConstants(result.view, previous, frame, result.constants);
        if (auto visible = ComputeVisibleRows(scene, result.view, *scheduler_, *allocator_,
                                              result.visibleRows);
            !visible) {
            return visible;
        }

        // depth prepass 묶음과 velocity 묶음(움직인 행만, historyReset view는 없음 — 22.9절)이다.
        result.batches.Clear();
        result.velocityBatches.Clear();
        auto appended = AppendInstanceBatches(scene, gpuScene, result.visibleRows.View(),
                                              MeshPass::DepthPrepass, maxInstanceIndices_,
                                              *allocator_, instanceIndices_, result.batches);
        if (!appended) {
            return Result<void>::Failure(appended.Error());
        }

        skipped += appended.Value();
        if (!result.historyReset) {
            auto velocity = AppendInstanceBatches(
                scene, gpuScene, result.visibleRows.View(), MeshPass::Velocity, maxInstanceIndices_,
                *allocator_, instanceIndices_, result.velocityBatches, true);
            if (!velocity) {
                return Result<void>::Failure(velocity.Error());
            }

            skipped += velocity.Value();
        }
    }

    if (skipped > 0) {
        skippedBatches_ += skipped;
        Log::Error(
            LogRenderer,
            "InstanceIndices exceed {Limit} entries: {Skipped} draw batches were not drawn this "
            "frame",
            maxInstanceIndices_, skipped);
    }

    if (auto reserved = history_.TryEnsureCapacity(history_.Size() + viewCount_); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < viewCount_; ++index) {
        const RenderView& view = views_[index].view;
        if (ViewHistoryEntry* entry = FindHistory(scene.Id(), view.id)) {
            entry->previous = view;
            entry->sceneFrame = sceneFrame;
        } else {
            // 용량을 먼저 확보했으므로 실패하지 않는다.
            (void)history_.TryPushBack(ViewHistoryEntry{scene.Id(), view.id, view, sceneFrame});
        }
    }

    PruneHistory(scene);
    return Result<void>::Success();
}

void Renderer::PruneHistory(const RenderScene& scene) noexcept {
    // 마지막으로 온 뒤 장면 적용이 ViewHistoryIdleFrames번을 넘으면(IdleFrames + 1번째 적용에서)
    // 버린다 (순서 유지).
    const uint64 sceneFrame = scene.ApplyCount();
    usize kept = 0;
    for (usize index = 0; index < history_.Size(); ++index) {
        const ViewHistoryEntry& entry = history_[index];
        const bool expired =
            entry.scene == scene.Id() && sceneFrame - entry.sceneFrame > ViewHistoryIdleFrames();
        if (!expired) {
            history_[kept++] = history_[index];
        }
    }

    (void)history_.TryResize(kept);
}

} // namespace rocks::render
