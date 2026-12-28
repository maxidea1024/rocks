#include <Renderer/RuntimeVirtualTextureWaits.h>

#include <Core/Move.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/VirtualTexturePageMap.h>
#include <Renderer/VirtualTextureSystem.h>

// 덜 그린 페이지를 다시 그릴 때를 정한다(Docs/Design/VirtualTexture 6.6절).
namespace rocks::render {

namespace {

bool IsPendingResource(const RenderHandleTable& handles, SlotHandle slot) noexcept {
    const auto state = handles.State(RenderHandle{slot});
    return state && state.Value() == RenderResourceState::Pending;
}

bool IsPendingMesh(const RenderMesh& mesh, const RenderHandleTable& handles) noexcept {
    for (const RenderVertexStreamDesc& stream : mesh.streams) {
        if (IsPendingResource(handles, stream.buffer.slot)) {
            return true;
        }
    }

    return IsPendingResource(handles, mesh.indices.buffer.slot);
}

} // namespace

Result<void> AddRuntimeVirtualTextureWait(Array<RuntimeVirtualTextureWait>& waits, usize first,
                                          const RuntimeVirtualTextureWait& wait) noexcept {
    for (usize index = first; index < waits.Size(); ++index) {
        if (waits[index] == wait) {
            return Result<void>::Success();
        }
    }

    return waits.TryPushBack(wait);
}

bool RuntimeVirtualTextureWaitSource::IsWaiting(
    const RuntimeVirtualTextureWait& wait) const noexcept {
    switch (wait.kind) {
    case RuntimeVirtualTextureWait::Kind::Retry:
        return false;
    case RuntimeVirtualTextureWait::Kind::Material: {
        // 페이지에 그릴 물체를 고를 때와 같은 판정이다(RuntimeVirtualTextureDraws).
        const MeshSectionMaterial chosen =
            ChooseMeshSectionMaterial(materials, RenderMaterialId{wait.slot}, false);
        return chosen.choice == SectionMaterialChoice::Wait ||
               chosen.reason == RenderMaterialReason::Compiling;
    }
    case RuntimeVirtualTextureWait::Kind::Mesh: {
        const RenderMesh* const mesh = meshes.Find(RenderMeshId{wait.slot});
        return mesh != nullptr && IsPendingMesh(*mesh, handles);
    }
    case RuntimeVirtualTextureWait::Kind::Texture:
        return IsPendingResource(handles, wait.slot);
    }

    return false;
}

RuntimeVirtualTextureWaits::RuntimeVirtualTextureWaits(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator), due_(allocator) {
}

Result<RuntimeVirtualTextureWaits::Entry*>
RuntimeVirtualTextureWaits::FindOrAdd(const RenderSceneId& scene, const VirtualTexturePageRef& page,
                                      uint64 frame) noexcept {
    const uint64 key = KeyOf(page);
    if (Entry* const found = entries_.Find(key); found != nullptr && found->page == page) {
        return Result<Entry*>::Success(found);
    }

    Entry created(*allocator_);
    created.scene = scene;
    created.page = page;
    created.since = frame;
    if (auto inserted = entries_.InsertOrAssign(key, Move(created)); !inserted) {
        return Result<Entry*>::Failure(inserted.Error());
    }

    return Result<Entry*>::Success(entries_.Find(key));
}

void RuntimeVirtualTextureWaits::ScheduleRetry(Entry& entry, uint64 frame) noexcept {
    // 물체가 바뀌거나 늘 갱신해서 다시 그린 것은 우리가 그려 본 횟수가 아니다. 간격만 다시 잰다.
    if (entry.retries == 0 || entry.isAnswer) {
        entry.canRetry = entry.retries < MaxRetries;
        entry.retries += entry.canRetry ? 1 : 0;
    } else {
        entry.canRetry = true;
    }

    if (entry.canRetry) {
        entry.retryFrame = frame + (uint64{1} << (entry.retries - 1));
    }
}

Result<void> RuntimeVirtualTextureWaits::Set(const RenderSceneId& scene,
                                             const VirtualTexturePageRef& page,
                                             Span<const RuntimeVirtualTextureWait> waits,
                                             uint64 frame) noexcept {
    if (waits.IsEmpty() && entries_.Find(KeyOf(page)) == nullptr) {
        return Result<void>::Success();
    }

    auto entry = FindOrAdd(scene, page, frame);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    Entry& kept = *entry.Value();
    kept.waits.Clear();
    kept.isAnswer = kept.isQueued;
    kept.isQueued = false;
    kept.canRetry = false;
    bool retries = false;
    for (const RuntimeVirtualTextureWait& wait : waits) {
        if (wait.kind == RuntimeVirtualTextureWait::Kind::Retry) {
            retries = true;
        } else if (auto pushed = kept.waits.TryPushBack(wait); !pushed) {
            return pushed;
        }
    }

    if (retries) {
        ScheduleRetry(kept, frame);
    }

    kept.isDone = kept.waits.IsEmpty() && !kept.canRetry;

    return Result<void>::Success();
}

Result<void> RuntimeVirtualTextureWaits::Retry(const RenderSceneId& scene,
                                               const VirtualTexturePageRef& page,
                                               uint64 frame) noexcept {
    auto entry = FindOrAdd(scene, page, frame);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    // 이미 다시 그려 보기로 했으면 그대로다.
    Entry& kept = *entry.Value();
    if (!kept.canRetry) {
        ScheduleRetry(kept, frame);
    }

    kept.isDone = kept.waits.IsEmpty() && !kept.canRetry;

    return Result<void>::Success();
}

bool RuntimeVirtualTextureWaits::IsIncomplete(const VirtualTexturePageRef& page) const noexcept {
    const Entry* const entry = entries_.Find(KeyOf(page));
    return entry != nullptr && entry->page == page && !entry->isDone;
}

Span<const VirtualTexturePageRef>
RuntimeVirtualTextureWaits::Update(const RenderSceneId& scene,
                                   const RuntimeVirtualTextureWaitSource& source,
                                   const VirtualTextureSystem& system, uint64 frame) noexcept {
    due_.Clear();
    if (entries_.IsEmpty()) {
        return Span<const VirtualTexturePageRef>();
    }

    (void)entries_.EraseIf([&](const uint64&, const Entry& entry) noexcept {
        if (!(entry.scene == scene)) {
            return false;
        }

        const VirtualTexturePageMap* const pages = system.Pages(entry.page.texture);
        return entry.isDone || pages == nullptr ||
               pages->Find(entry.page.page) == VirtualTexturePageMap::NoTile;
    });
    entries_.ForEach([&](const uint64&, Entry& entry) noexcept {
        if (!(entry.scene == scene) || entry.isQueued) {
            return;
        }

        // 하나라도 남으면 더 보지 않는다. 기다리는 페이지마다 프레임에 한 번만 묻게 된다.
        while (!entry.waits.IsEmpty() && !source.IsWaiting(entry.waits.Last())) {
            (void)entry.waits.TryPopBack();
        }

        const bool isDone = entry.waits.IsEmpty() && (!entry.canRetry || frame >= entry.retryFrame);
        const bool isLate =
            !entry.isImpatient && !entry.waits.IsEmpty() && frame - entry.since > PatienceFrames;
        if (!isDone && !isLate) {
            return;
        }

        // 담지 못하면 다음 프레임에 다시 본다.
        if (due_.TryPushBack(entry.page)) {
            entry.isQueued = true;
            entry.isImpatient = entry.isImpatient || isLate;
        }
    });
    return due_.View();
}

void RuntimeVirtualTextureWaits::RemoveScene(const RenderSceneId& scene) noexcept {
    (void)entries_.EraseIf(
        [&](const uint64&, const Entry& entry) noexcept { return entry.scene == scene; });
}

usize RuntimeVirtualTextureWaits::Count(const RenderSceneId& scene) const noexcept {
    usize count = 0;
    entries_.ForEach([&](const uint64&, const Entry& entry) noexcept {
        count += entry.scene == scene && !entry.isDone ? 1 : 0;
    });
    return count;
}

} // namespace rocks::render
