#include "FoliageFollowTypes.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Foliage/FoliageType.generated.h>
#include <Object/ObjectAccessContext.h>
#include <World/World.h>

namespace rocks {

const FoliagePaintType* FoliageFollowTypes::Find(const SoftObjectRef<FoliageType>& type) noexcept {
    for (const Entry& entry : entries_) {
        if (entry.type == type.asset) {
            return entry.paint.Get();
        }
    }

    Entry entry;
    entry.type = type.asset;
    auto read = open_.IsBound() ? Read(type)
                                : Result<FoliagePaintType>::Failure(ErrorCode::DependencyFailed);
    if (read) {
        auto kept = UniquePtr<FoliagePaintType>::TryMake(FoliageAllocator(), Move(read.Value()));
        if (kept) {
            entry.paint = Move(kept.Value());
        }
    } else {
        Log::Warning(LogFoliageEditor,
                     "Foliage of type {Type} keeps its tilt on the changed terrain because its "
                     "type could not be read: {Error}",
                     type.asset, ErrorCodeName(read.Error()));
    }

    if (!entries_.TryPushBack(Move(entry))) {
        return nullptr;
    }

    return entries_[entries_.Size() - 1].paint.Get();
}

Result<FoliagePaintType>
FoliageFollowTypes::Read(const SoftObjectRef<FoliageType>& type) const noexcept {
    using Out = Result<FoliagePaintType>;
    auto source = open_.Execute(type.asset);
    if (!source) {
        return Out::Failure(source.Error());
    }

    ObjectAccessScope scope(source.Value().registry->OwnerAccess());
    auto made = Out::Failure(ErrorCode::NotFound);
    auto read = WithOpenFoliageType<FoliageType>(
        source.Value(), [&](const FoliageType& value) noexcept -> Result<void> {
            made = FoliagePaintType::CaptureWithoutShape(type, value);
            if (made && made.Value().AveragesNormal()) {
                // 둘레의 크기는 메시에서 잰다. 메시가 아직 없으면 발밑의 법선만 본다.
                auto shaped = FoliagePaintType::Capture(world_, type, value);
                if (shaped) {
                    made = Move(shaped);
                }
            }

            return Result<void>::Success();
        });
    return read ? Move(made) : Out::Failure(read.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
