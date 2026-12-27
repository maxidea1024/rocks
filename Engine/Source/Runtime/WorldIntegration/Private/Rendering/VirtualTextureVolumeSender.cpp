#include <WorldIntegration/Rendering/VirtualTextureVolumeSender.h>

#include <Core/Memory/FrameArena.h>
#include <RenderData/SceneChangeList.h>

namespace rocks {

VirtualTextureVolumeSender::VirtualTextureVolumeSender(Allocator& allocator) noexcept
    : entries_(allocator), freeEntries_(allocator) {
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
    if (!entry->sent) {
        Free(id.slot.index);
        return;
    }

    entry->state = EntryState::Leaving;
    entry->dirty = false;
}

Result<void> VirtualTextureVolumeSender::Build(FrameArena& arena,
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

    count_ = 0;
}

} // namespace rocks
