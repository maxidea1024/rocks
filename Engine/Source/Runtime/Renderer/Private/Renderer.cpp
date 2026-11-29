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
      meshes_(allocator), scenes_(allocator), views_(allocator), history_(allocator) {
    if (desc.scheduler == nullptr || desc.frameSlots < MinFrameSlots ||
        desc.frameSlots > MaxFrameSlots) {
        platform::Fatal(
            "RendererDesc needs a scheduler and frameSlots in MinFrameSlots..MaxFrameSlots");
    }
}

Renderer::~Renderer() {
    // 장면이 먼저 메시 사용자 수를 내린다(메시 표 검사와 맞춘다).
    for (UniquePtr<RenderScene>& scene : scenes_) {
        scene->Clear(meshes_);
    }
}

Result<void> Renderer::ApplyFrame(const RendererFramePacket& packet) noexcept {
    viewCount_ = 0;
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
    if (auto built = BuildViews(packet, *scene.Value(), frame); !built) {
        viewCount_ = 0;
        return built;
    }

    return Result<void>::Success();
}

Result<void> Renderer::RemoveScene(RenderSceneId id) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->Id() == id) {
            scenes_[index]->Clear(meshes_);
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
                                  uint64 frame) noexcept {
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
