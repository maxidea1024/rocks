#include "ScreenCanvasMaterialCopies.h"

#include <WorldIntegration/Materials/RuntimeMaterialStore.h>

namespace rocks {

ScreenCanvasMaterialCopies::~ScreenCanvasMaterialCopies() noexcept {
    for (const Copy& copy : copies_) {
        (void)store_->Release(copy.copy);
    }
}

Result<RuntimeMaterialId> ScreenCanvasMaterialCopies::Capture(RuntimeMaterialStore& store,
                                                              RuntimeMaterialId source) noexcept {
    using Captured = Result<RuntimeMaterialId>;
    const RuntimeMaterialStore::Record* const record = store.Find(source);
    if (record == nullptr) {
        return Captured::Failure(ErrorCode::NotFound);
    }

    const uint64 version = record->version;
    for (const Copy& copy : copies_) {
        if (copy.source == source && copy.version == version) {
            return Captured::Success(copy.copy);
        }
    }

    if (auto room = copies_.TryReserve(copies_.Size() + 1); !room) {
        return Captured::Failure(room.Error());
    }

    // Create가 기록을 옮길 수 있어 부모를 먼저 읽는다.
    const AssetId parent = record->parent;
    auto made = store.Create(parent);
    if (!made) {
        return made;
    }

    if (auto copied = store.CaptureValues(source, made.Value()); !copied) {
        (void)store.Release(made.Value());
        return Captured::Failure(copied.Error());
    }

    store_ = &store;
    (void)copies_.TryPushBack(Copy{source, version, made.Value()});
    return made;
}

} // namespace rocks
