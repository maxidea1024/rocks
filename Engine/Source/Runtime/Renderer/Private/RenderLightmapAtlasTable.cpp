#include <Renderer/RenderLightmapAtlasTable.h>

#include <Platform/Fatal.h>

namespace rocks::render {

RenderLightmapAtlasTable::RenderLightmapAtlasTable(Allocator& allocator) noexcept
    : rows_(allocator) {
}

Result<void> RenderLightmapAtlasTable::EnsureRows(usize count) noexcept {
    if (auto reserved = rows_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    while (rows_.Size() < count) {
        (void)rows_.TryPushBack(Row{});
    }

    return Result<void>::Success();
}

Result<void> RenderLightmapAtlasTable::Reserve(Span<const RenderLightmapAtlasAdd> adds) noexcept {
    usize count = rows_.Size();
    for (const RenderLightmapAtlasAdd& add : adds) {
        if (!add.id.IsNull() && add.id.slot.index < RenderIdIndexLimit &&
            add.id.slot.index >= count) {
            count = static_cast<usize>(add.id.slot.index) + 1;
        }
    }

    return EnsureRows(count);
}

Result<void> RenderLightmapAtlasTable::Add(RenderLightmapAtlasId id,
                                           const RenderLightmapAtlasDesc& desc) noexcept {
    if (id.IsNull() || id.slot.index >= RenderIdIndexLimit || desc.coefficients.IsNull() ||
        desc.width == 0 || desc.height == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (id.slot.index >= rows_.Size()) {
        if (auto grown = EnsureRows(static_cast<usize>(id.slot.index) + 1); !grown) {
            return grown;
        }
    }

    Row& row = rows_[id.slot.index];
    if (row.alive) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (id.slot.generation <= row.generation) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    row.desc = desc;
    row.generation = id.slot.generation;
    row.users = 0;
    row.alive = true;
    ++liveCount_;
    return Result<void>::Success();
}

Result<void> RenderLightmapAtlasTable::Replace(RenderLightmapAtlasId id,
                                               const RenderLightmapAtlasDesc& desc) noexcept {
    if (!IsLive(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Row& row = rows_[id.slot.index];
    if (desc.coefficients.IsNull() || desc.width == 0 || desc.height == 0 ||
        desc.highQuality != row.desc.highQuality) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    row.desc = desc;
    return Result<void>::Success();
}

Result<void> RenderLightmapAtlasTable::Remove(RenderLightmapAtlasId id) noexcept {
    if (!IsLive(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Row& row = rows_[id.slot.index];
    if (row.users != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    row.alive = false;
    row.desc = RenderLightmapAtlasDesc{};
    --liveCount_;
    return Result<void>::Success();
}

const RenderLightmapAtlasDesc*
RenderLightmapAtlasTable::Find(RenderLightmapAtlasId id) const noexcept {
    return IsLive(id) ? &rows_[id.slot.index].desc : nullptr;
}

void RenderLightmapAtlasTable::AddUser(RenderLightmapAtlasId id) noexcept {
    if (!IsLive(id)) {
        platform::Fatal("RenderLightmapAtlasTable::AddUser called with an atlas id that is not "
                        "live");
    }

    ++rows_[id.slot.index].users;
}

void RenderLightmapAtlasTable::RemoveUser(RenderLightmapAtlasId id) noexcept {
    if (!IsLive(id) || rows_[id.slot.index].users == 0) {
        platform::Fatal("RenderLightmapAtlasTable::RemoveUser called with an atlas id that has no "
                        "users");
    }

    --rows_[id.slot.index].users;
}

uint32 RenderLightmapAtlasTable::UserCount(RenderLightmapAtlasId id) const noexcept {
    return IsLive(id) ? rows_[id.slot.index].users : 0;
}

bool RenderLightmapAtlasTable::IsLive(RenderLightmapAtlasId id) const noexcept {
    return !id.IsNull() && id.slot.index < rows_.Size() && rows_[id.slot.index].alive &&
           rows_[id.slot.index].generation == id.slot.generation;
}

} // namespace rocks::render
