#include <WorldIntegration/Rendering/VirtualTextureVolumeSender.h>

#include <Core/Memory/FrameArena.h>
#include <RenderData/SceneChangeList.h>

namespace rocks {

VirtualTextureVolumeSender::VirtualTextureVolumeSender(Allocator& allocator) noexcept
    : entries_(allocator), freeEntries_(allocator), removes_(allocator) {
}

VirtualTextureVolumeSender::Entry*
VirtualTextureVolumeSender::Find(render::RenderVirtualTextureVolumeId id) noexcept {
    if (id.IsNull() || id.slot.index >= entries_.Size()) {
        return nullptr;
    }

    Entry& entry = entries_[id.slot.index];
    return entry.live && entry.generation == id.slot.generation ? &entry : nullptr;
}

void VirtualTextureVolumeSender::Reset(Entry& entry) noexcept {
    const uint32 generation = entry.generation;
    entry = Entry{};
    entry.generation = generation;
}

Result<render::RenderVirtualTextureVolumeId>
VirtualTextureVolumeSender::Add(const render::RenderVirtualTextureVolumeDesc& desc) noexcept {
    using Added = Result<render::RenderVirtualTextureVolumeId>;
    if (desc.order == 0 || desc.texture.IsNull()) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    // 빼기가 실패하지 않게 지금 있는 것과 이것이 모두 빠질 자리를 잡아 둔다.
    if (auto reserved = removes_.TryEnsureCapacity(removes_.Size() + count_ + 1); !reserved) {
        return Added::Failure(reserved.Error());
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
    entry.live = true;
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

    if (entry->sent) {
        // 자리는 Add가 잡았다.
        (void)removes_.TryPushBack(id);
    }

    Reset(*entry);
    (void)freeEntries_.TryPushBack(id.slot.index);
    --count_;
}

Result<void> VirtualTextureVolumeSender::Build(FrameArena& arena,
                                               render::SceneChangeList& out) noexcept {
    usize addCount = 0;
    usize updateCount = 0;
    for (const Entry& entry : entries_) {
        addCount += entry.dirty && !entry.sent ? 1u : 0u;
        updateCount += entry.dirty && entry.sent ? 1u : 0u;
    }

    if (addCount == 0 && updateCount == 0 && removes_.IsEmpty()) {
        return Result<void>::Success();
    }

    auto adds = arena.TryNewArray<render::RenderVirtualTextureVolumeAdd>(addCount);
    auto updates = arena.TryNewArray<render::RenderVirtualTextureVolumeUpdate>(updateCount);
    auto removes = arena.TryNewArray<render::RenderVirtualTextureVolumeId>(removes_.Size());
    if (!adds || !updates || !removes) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize add = 0;
    usize update = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        Entry& entry = entries_[index];
        if (!entry.dirty) {
            continue;
        }

        const render::RenderVirtualTextureVolumeId id{
            SlotHandle{static_cast<uint32>(index), entry.generation}};
        if (entry.sent) {
            updates.Value()[update++] = render::RenderVirtualTextureVolumeUpdate{id, entry.desc};
        } else {
            adds.Value()[add++] = render::RenderVirtualTextureVolumeAdd{id, entry.desc};
        }

        entry.inFlight = true;
    }

    for (usize index = 0; index < removes_.Size(); ++index) {
        removes.Value()[index] = removes_[index];
    }

    removesInFlight_ = removes_.Size();
    out.virtualTextureVolumeAdds = adds.Value();
    out.virtualTextureVolumeUpdates = updates.Value();
    out.virtualTextureVolumeRemoves = removes.Value();
    return Result<void>::Success();
}

void VirtualTextureVolumeSender::Commit(bool accepted) noexcept {
    for (Entry& entry : entries_) {
        if (entry.inFlight && accepted) {
            entry.sent = true;
            entry.dirty = false;
        }

        entry.inFlight = false;
    }

    // 실은 것은 앞부분이다. Build와 Commit 사이에는 빼지 않으므로 모두 실렸다.
    if (accepted && removesInFlight_ != 0) {
        removes_.Clear();
    }

    removesInFlight_ = 0;
}

void VirtualTextureVolumeSender::Clear() noexcept {
    freeEntries_.Clear();
    for (usize index = entries_.Size(); index > 0; --index) {
        Reset(entries_[index - 1]);
        // 자리는 Add가 잡았다.
        (void)freeEntries_.TryPushBack(static_cast<uint32>(index - 1));
    }

    removes_.Clear();
    removesInFlight_ = 0;
    count_ = 0;
}

} // namespace rocks
