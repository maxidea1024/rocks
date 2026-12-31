#include <WorldIntegration/Rendering/VirtualTextureVolumeSender.h>

#include <Core/Memory/FrameArena.h>
#include <Core/Move.h>
#include <RenderData/SceneChangeList.h>

namespace rocks {

namespace {

// 볼륨 id의 요청을 뺀다. 순서는 뜻이 없다.
template <class Request>
void DropRequestsOf(Array<Request>& requests, render::RenderVirtualTextureVolumeId id) noexcept {
    for (usize index = requests.Size(); index > 0; --index) {
        if (requests[index - 1].volume == id) {
            (void)requests.TryRemoveAtSwap(index - 1);
        }
    }
}

} // namespace

VirtualTextureVolumeSender::VirtualTextureVolumeSender(Allocator& allocator) noexcept
    : entries_(allocator), freeEntries_(allocator), invalidates_(allocator), preloads_(allocator) {
}

VirtualTextureVolumeSender::Entry*
VirtualTextureVolumeSender::Find(render::RenderVirtualTextureVolumeId id) noexcept {
    if (id.IsNull() || id.slot.index >= entries_.Size()) {
        return nullptr;
    }

    Entry& entry = entries_[id.slot.index];
    return entry.state == EntryState::Live && entry.generation == id.slot.generation ? &entry
                                                                                     : nullptr;
}

void VirtualTextureVolumeSender::Reset(Entry& entry) noexcept {
    const uint32 generation = entry.generation;
    entry = Entry{};
    entry.generation = generation;
}

void VirtualTextureVolumeSender::Free(usize index) noexcept {
    const render::RenderVirtualTextureVolumeId id{
        SlotHandle{static_cast<uint32>(index), entries_[index].generation}};
    DropRequestsOf(invalidates_, id);
    DropRequestsOf(preloads_, id);
    Reset(entries_[index]);
    (void)freeEntries_.TryPushBack(static_cast<uint32>(index));
}

usize VirtualTextureVolumeSender::FindLeaving(
    const render::RenderVirtualTextureVolumeDesc& desc) const noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Entry& entry = entries_[index];
        if (entry.state == EntryState::Leaving && entry.desc.order == desc.order &&
            entry.desc.texture == desc.texture) {
            return index;
        }
    }

    return entries_.Size();
}

Result<render::RenderVirtualTextureVolumeId>
VirtualTextureVolumeSender::Add(const render::RenderVirtualTextureVolumeDesc& desc) noexcept {
    using Added = Result<render::RenderVirtualTextureVolumeId>;
    if (desc.order == 0 || desc.texture.IsNull()) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    if (const usize leaving = FindLeaving(desc); leaving < entries_.Size()) {
        ++revision_;
        Entry& entry = entries_[leaving];
        entry.desc = desc;
        entry.state = EntryState::Live;
        entry.dirty = true;
        ++count_;
        return Added::Success(render::RenderVirtualTextureVolumeId{
            SlotHandle{static_cast<uint32>(leaving), entry.generation}});
    }

    if (freeEntries_.IsEmpty()) {
        if (entries_.Size() >= render::RenderIdIndexLimit) {
            return Added::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto reserved = freeEntries_.TryEnsureCapacity(entries_.Size() + 1); !reserved) {
            return Added::Failure(reserved.Error());
        }

        if (auto pushed = entries_.TryPushBack(Entry{}); !pushed) {
            return Added::Failure(pushed.Error());
        }

        (void)freeEntries_.TryPushBack(static_cast<uint32>(entries_.Size() - 1));
    }

    const uint32 index = freeEntries_.Last();
    (void)freeEntries_.TryPopBack();
    Entry& entry = entries_[index];
    entry.desc = desc;
    ++entry.generation;
    ++revision_;
    entry.state = EntryState::Live;
    entry.dirty = true;
    ++count_;
    return Added::Success(
        render::RenderVirtualTextureVolumeId{SlotHandle{index, entry.generation}});
}

void VirtualTextureVolumeSender::Update(
    render::RenderVirtualTextureVolumeId id,
    const render::RenderVirtualTextureVolumeDesc& desc) noexcept {
    Entry* const entry = Find(id);
    if (entry == nullptr) {
        return;
    }

    ++revision_;
    const render::RenderVirtualTextureId texture = entry->desc.texture;
    const uint64 order = entry->desc.order;
    entry->desc = desc;
    entry->desc.texture = texture;
    entry->desc.order = order;
    entry->dirty = true;
}

void VirtualTextureVolumeSender::Remove(render::RenderVirtualTextureVolumeId id) noexcept {
    Entry* const entry = Find(id);
    if (entry == nullptr) {
        return;
    }

    --count_;
    ++revision_;
    entry->state = EntryState::Leaving;
    entry->dirty = false;
}

void VirtualTextureVolumeSender::Invalidate(
    render::RenderVirtualTextureVolumeId id, const Box<double>& world,
    render::VirtualTextureInvalidatePriority priority) noexcept {
    const Entry* const entry = Find(id);
    if (entry == nullptr || !world.IsValid() ||
        entry->invalidatesAll[static_cast<usize>(priority)]) {
        return;
    }

    usize count = 0;
    for (const render::RenderVirtualTextureInvalidate& other : invalidates_) {
        count += other.volume == id && other.priority == priority ? 1u : 0u;
    }

    if (count < MaxInvalidates && invalidates_.TryPushBack(render::RenderVirtualTextureInvalidate{
                                      id, world, false, priority})) {
        return;
    }

    InvalidateAll(id, priority);
}

void VirtualTextureVolumeSender::InvalidateAll(
    render::RenderVirtualTextureVolumeId id,
    render::VirtualTextureInvalidatePriority priority) noexcept {
    Entry* const entry = Find(id);
    if (entry == nullptr) {
        return;
    }

    entry->invalidatesAll[static_cast<usize>(priority)] = true;
    for (usize index = invalidates_.Size(); index > 0; --index) {
        const render::RenderVirtualTextureInvalidate& other = invalidates_[index - 1];
        if (other.volume == id && other.priority == priority) {
            (void)invalidates_.TryRemoveAtSwap(index - 1);
        }
    }
}

void VirtualTextureVolumeSender::InvalidateTextures(
    Span<const render::RenderVirtualTextureId> textures, const Box<double>& world,
    render::VirtualTextureInvalidatePriority priority) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Entry& entry = entries_[index];
        bool isListed = false;
        for (const render::RenderVirtualTextureId& texture : textures) {
            isListed = isListed || entry.desc.texture == texture;
        }

        // 살아 있지 않은 자리는 Invalidate가 넘긴다.
        if (isListed) {
            Invalidate(render::RenderVirtualTextureVolumeId{SlotHandle{static_cast<uint32>(index),
                                                                       entry.generation}},
                       world, priority);
        }
    }
}

Result<SharedPtr<render::VirtualTexturePreload>>
VirtualTextureVolumeSender::RequestPreload(render::RenderVirtualTextureVolumeId id,
                                           const Box<double>& world, uint32 level) noexcept {
    using Requested = Result<SharedPtr<render::VirtualTexturePreload>>;
    if (Find(id) == nullptr) {
        return Requested::Failure(ErrorCode::NotFound);
    }

    if (!world.IsValid()) {
        return Requested::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = preloads_.GetAllocator();
    auto preload = SharedPtr<render::VirtualTexturePreload>::TryMake(allocator);
    if (!preload) {
        return preload;
    }

    auto source =
        SharedPtr<render::VirtualTexturePreloadSource>::TryMake(allocator, preload.Value());
    if (!source) {
        return Requested::Failure(source.Error());
    }

    auto pushed = preloads_.TryPushBack(
        render::RenderVirtualTexturePreload{id, world, level, Move(source.Value())});
    if (!pushed) {
        return Requested::Failure(pushed.Error());
    }

    return preload;
}

Result<void> VirtualTextureVolumeSender::Build(FrameArena& arena,
                                               render::SceneChangeList& out) noexcept {
    // 렌더러가 모르는 볼륨은 뺄 것도 없다.
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].state == EntryState::Leaving && !entries_[index].sent) {
            Free(index);
        }
    }

    if (auto built = BuildVolumes(arena, out); !built) {
        return built;
    }

    return BuildRequests(arena, out);
}

Result<void> VirtualTextureVolumeSender::BuildRequests(FrameArena& arena,
                                                       render::SceneChangeList& out) noexcept {
    // 이 목록으로 빠지는 볼륨의 요청은 싣지 않는다. 렌더러가 목록을 받으면 Commit이 버린다.
    usize invalidateCount = 0;
    usize preloadCount = 0;
    for (const Entry& entry : entries_) {
        for (const bool all : entry.invalidatesAll) {
            invalidateCount += entry.state == EntryState::Live && all ? 1u : 0u;
        }
    }

    for (const render::RenderVirtualTextureInvalidate& request : invalidates_) {
        invalidateCount += Find(request.volume) != nullptr ? 1u : 0u;
    }

    for (const render::RenderVirtualTexturePreload& request : preloads_) {
        preloadCount += Find(request.volume) != nullptr ? 1u : 0u;
    }

    if (invalidateCount == 0 && preloadCount == 0) {
        return Result<void>::Success();
    }

    auto invalidates = arena.TryNewArray<render::RenderVirtualTextureInvalidate>(invalidateCount);
    auto preloads = arena.TryNewArray<render::RenderVirtualTexturePreload>(preloadCount);
    if (!invalidates || !preloads) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize invalidate = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        const Entry& entry = entries_[index];
        for (usize priority = 0; priority < render::VirtualTextureInvalidatePriorityCount;
             ++priority) {
            if (entry.state != EntryState::Live || !entry.invalidatesAll[priority]) {
                continue;
            }

            render::RenderVirtualTextureInvalidate& all = invalidates.Value()[invalidate++];
            all.volume = render::RenderVirtualTextureVolumeId{
                SlotHandle{static_cast<uint32>(index), entry.generation}};
            all.everything = true;
            all.priority = static_cast<render::VirtualTextureInvalidatePriority>(priority);
        }
    }

    for (const render::RenderVirtualTextureInvalidate& request : invalidates_) {
        if (Find(request.volume) != nullptr) {
            invalidates.Value()[invalidate++] = request;
        }
    }

    usize preload = 0;
    for (const render::RenderVirtualTexturePreload& request : preloads_) {
        if (Find(request.volume) != nullptr) {
            preloads.Value()[preload++] = request;
        }
    }

    out.virtualTextureInvalidates = invalidates.Value();
    out.virtualTexturePreloads = preloads.Value();
    requestsInFlight_ = true;
    return Result<void>::Success();
}

Result<void> VirtualTextureVolumeSender::BuildVolumes(FrameArena& arena,
                                                      render::SceneChangeList& out) noexcept {
    usize addCount = 0;
    usize updateCount = 0;
    usize removeCount = 0;
    for (const Entry& entry : entries_) {
        addCount += entry.dirty && !entry.sent ? 1u : 0u;
        updateCount += entry.dirty && entry.sent ? 1u : 0u;
        removeCount += entry.state == EntryState::Leaving ? 1u : 0u;
    }

    if (addCount == 0 && updateCount == 0 && removeCount == 0) {
        return Result<void>::Success();
    }

    auto adds = arena.TryNewArray<render::RenderVirtualTextureVolumeAdd>(addCount);
    auto updates = arena.TryNewArray<render::RenderVirtualTextureVolumeUpdate>(updateCount);
    auto removes = arena.TryNewArray<render::RenderVirtualTextureVolumeId>(removeCount);
    if (!adds || !updates || !removes) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize add = 0;
    usize update = 0;
    usize remove = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        Entry& entry = entries_[index];
        const bool isLeaving = entry.state == EntryState::Leaving;
        if (!entry.dirty && !isLeaving) {
            continue;
        }

        const render::RenderVirtualTextureVolumeId id{
            SlotHandle{static_cast<uint32>(index), entry.generation}};
        if (isLeaving) {
            removes.Value()[remove++] = id;
        } else if (entry.sent) {
            updates.Value()[update++] = render::RenderVirtualTextureVolumeUpdate{id, entry.desc};
        } else {
            adds.Value()[add++] = render::RenderVirtualTextureVolumeAdd{id, entry.desc};
        }

        entry.inFlight = true;
    }

    out.virtualTextureVolumeAdds = adds.Value();
    out.virtualTextureVolumeUpdates = updates.Value();
    out.virtualTextureVolumeRemoves = removes.Value();
    return Result<void>::Success();
}

void VirtualTextureVolumeSender::Commit(bool accepted) noexcept {
    // World를 만들지 않은 프레임도 Commit을 부른다. 싣지 않은 요청은 그대로 둔다.
    const bool requestsDone = requestsInFlight_ && accepted;
    requestsInFlight_ = false;
    if (requestsDone) {
        // Build와 Commit 사이에는 더해지지 않으므로 모두 보냈거나, 빠지는 볼륨의 것이다. 미리
        // 부르기는 이제 packet을 받은 쪽이 끝낸다.
        invalidates_.Clear();
        preloads_.Clear();
        for (Entry& entry : entries_) {
            for (bool& all : entry.invalidatesAll) {
                all = false;
            }
        }
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        Entry& entry = entries_[index];
        const bool isDone = entry.inFlight && accepted;
        entry.inFlight = false;
        if (!isDone) {
            continue;
        }

        if (entry.state == EntryState::Leaving) {
            Free(index);
            continue;
        }

        entry.sent = true;
        entry.dirty = false;
    }
}

void VirtualTextureVolumeSender::Clear() noexcept {
    freeEntries_.Clear();
    for (usize index = entries_.Size(); index > 0; --index) {
        Free(index - 1);
    }

    requestsInFlight_ = false;
    count_ = 0;
    ++revision_;
}

} // namespace rocks
