#include <LevelAssetsEditor/SavedInstanceSourceRegistry.h>

#include "NearestBaseType.h"

#include <ModuleLoader/HostServices.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::SavedInstanceSourceRegistry)

namespace rocks {

SavedInstanceSourceRegistry::SavedInstanceSourceRegistry(Allocator& allocator) noexcept
    : rows_(allocator) {
}

Result<void> SavedInstanceSourceRegistry::Add(TypeId type,
                                              const SavedInstanceSource& source) noexcept {
    if (type == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Row& row : rows_) {
        if (row.type == type) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return rows_.TryPushBack(Row{type, &source});
}

bool SavedInstanceSourceRegistry::Remove(TypeId type) noexcept {
    for (usize index = 0; index < rows_.Size(); ++index) {
        if (rows_[index].type == type) {
            // 순서는 결과에 쓰이지 않는다(타입마다 하나).
            rows_[index] = rows_.Last();
            (void)rows_.TryPopBack();
            return true;
        }
    }

    return false;
}

Result<const SavedInstanceSource*> SavedInstanceSourceRegistry::Find(TypeRegistry& types,
                                                                     TypeId type) const noexcept {
    const SavedInstanceSource* found = nullptr;
    const auto matches = [&](TypeId candidate) noexcept {
        for (const Row& row : rows_) {
            if (row.type == candidate) {
                found = row.source;
                return true;
            }
        }

        return false;
    };
    auto nearest = level_detail::NearestBaseType(types, type, matches);
    return nearest ? Result<const SavedInstanceSource*>::Success(found)
                   : Result<const SavedInstanceSource*>::Failure(nearest.Error());
}

} // namespace rocks
