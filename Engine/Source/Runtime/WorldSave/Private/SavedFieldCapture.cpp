#include "SavedFieldCapture.h"
#include "WorldSaveLog.h"

#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::world_save {

namespace {

// 저장할 필드가 있으면 읽어서 record에 담는다. 반환: 저장할 필드가 있었는지다.
Result<bool> ReadUsedFields(Allocator& allocator, World& world, ObjectHandle object,
                            const SavedObjectName& name, Array<uint8>& record) noexcept {
    using Out = Result<bool>;
    auto type = world.Objects().AcquireType(world.Access(), object);
    if (!type) {
        return Out::Failure(type.Error());
    }

    Array<Guid> leaveOut(allocator);
    bool isUsed = false;
    for (const FieldSchema& field : type.Value().Schema().fields) {
        if (!IsSavedField(field)) {
            continue;
        }

        if (world.SavesField(object, field.id)) {
            isUsed = true;
        } else if (auto pushed = leaveOut.TryPushBack(field.id); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    if (!isUsed) {
        return Out::Success(false);
    }

    const auto filled = world.NotifySavingState(object);
    auto encoded = filled ? EncodeSavedFields(allocator, world.Objects(), world.Access(), object,
                                              name, leaveOut.View())
                          : Result<Array<uint8>>::Failure(filled.Error());
    world.NotifyStateSaved(object);
    if (!encoded) {
        return Out::Failure(encoded.Error());
    }

    record = Move(encoded.Value());
    return Out::Success(true);
}

} // namespace

bool UsesSavedFields(World& world, ObjectHandle object, const TypeLease& type) noexcept {
    for (const FieldSchema& field : type.Schema().fields) {
        if (IsSavedField(field) && world.SavesField(object, field.id)) {
            return true;
        }
    }

    return false;
}

Result<SavedFieldCapture> CaptureSavedFields(Allocator& allocator, World& world,
                                             ObjectHandle object, const SavedObjectName& name,
                                             Array<uint8>& record) noexcept {
    using Out = Result<SavedFieldCapture>;
    const auto read = ReadUsedFields(allocator, world, object, name, record);
    if (read) {
        return Out::Success(read.Value() ? SavedFieldCapture::Captured : SavedFieldCapture::Unused);
    }

    if (read.Error() == ErrorCode::OutOfMemory) {
        return Out::Failure(read.Error());
    }

    Log::Error(LogWorldSave, "The values of {Object} in actor {Entity} could not be saved: {Error}",
               name.path, name.entity, ErrorCodeName(read.Error()));
    return Out::Success(SavedFieldCapture::Unreadable);
}

} // namespace rocks::world_save
