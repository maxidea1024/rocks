#include <LevelAssets/StreamingActorDescriptor.h>

namespace rocks {

Result<void> CopyStreamingDescriptors(Span<const StreamingActorDescriptor> source,
                                      Array<StreamingActorDescriptor>& out) noexcept {
    if (auto reserved = out.TryReserve(out.Size() + source.Size()); !reserved) {
        return reserved;
    }

    for (const StreamingActorDescriptor& row : source) {
        StreamingActorDescriptor copy(out.GetAllocator());
        copy.kind = row.kind;
        copy.entity = row.entity;
        copy.type = row.type;
        copy.boundsMin = row.boundsMin;
        copy.boundsMax = row.boundsMax;
        copy.spatiallyLoaded = row.spatiallyLoaded;
        if (!copy.runtimeGrid.TryAssign(row.runtimeGrid.View()) ||
            !copy.worldLayers.TryAppend(row.worldLayers.View()) ||
            !copy.references.TryAppend(row.references.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)out.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

bool StreamingDescriptorLess(const StreamingActorDescriptor& left,
                             const StreamingActorDescriptor& right) noexcept {
    if (left.kind != right.kind) {
        return left.kind < right.kind;
    }

    if (left.entity.high != right.entity.high) {
        return left.entity.high < right.entity.high;
    }

    return left.entity.low < right.entity.low;
}

} // namespace rocks
