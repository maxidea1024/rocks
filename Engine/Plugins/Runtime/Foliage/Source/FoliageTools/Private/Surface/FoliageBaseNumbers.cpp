// 바닥의 번호를 기억하며 찾기(Docs/Design/Foliage 13.7절).
#include "FoliageBaseNumbers.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageBaseNumber.h"

#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Surface/FoliageSurfaceBase.h>
#include <World/World.h>

namespace rocks {

namespace {

bool IsSameFoliagePlace(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

} // namespace

const FoliageBaseNumbers::Known*
FoliageBaseNumbers::FindKnown(ObjectHandle cell, const FoliageSurfaceBase& base) const noexcept {
    const Known* known = known_.Find(Key{cell, base.component});
    return known != nullptr && IsSameFoliagePlace(known->worldTransform, base.worldTransform)
               ? known
               : nullptr;
}

Result<void> FoliageBaseNumbers::Remember(ObjectHandle cell, const FoliageSurfaceBase& base,
                                          uint32 number) noexcept {
    const Key key{cell, base.component};
    if (Known* known = known_.Find(key)) {
        *known = Known{base.worldTransform, number};
        return Result<void>::Success();
    }

    auto added = known_.Insert(key, Known{base.worldTransform, number});
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<Optional<uint32>> FoliageBaseNumbers::Find(ObjectHandle cell, ObjectHandle level,
                                                  const FoliageSurfaceBase& base) noexcept {
    using Out = Result<Optional<uint32>>;
    if (base.component.IsNull()) {
        return Out::Success(Optional<uint32>(FoliageInstance::NoBase));
    }

    if (const Known* known = FindKnown(cell, base)) {
        return Out::Success(Optional<uint32>(known->number));
    }

    auto ref = MakeFoliageBaseRef(*world_, base, level);
    if (!ref) {
        return Out::Failure(ref.Error());
    }

    Optional<uint32> number;
    auto looked =
        world_->With<FoliageCellComponent>(cell, [&](const FoliageCellComponent& value) noexcept {
            const Span<const FoliageBaseRef> bases = value.Bases();
            for (usize index = 0; index < bases.Size() && !number; ++index) {
                if (bases[index].IsSameBase(ref.Value())) {
                    number = static_cast<uint32>(index);
                }
            }
        });
    if (!looked) {
        return Out::Failure(looked.Error());
    }

    if (number) {
        if (auto remembered = Remember(cell, base, *number); !remembered) {
            return Out::Failure(remembered.Error());
        }
    }

    return Out::Success(number);
}

Result<uint32> FoliageBaseNumbers::FindOrAdd(ObjectHandle cell, ObjectHandle level,
                                             const FoliageSurfaceBase& base) noexcept {
    if (const Known* known = FindKnown(cell, base)) {
        return Result<uint32>::Success(known->number);
    }

    auto number = FindOrAddFoliageBase(*world_, cell, level, base);
    if (!number || base.component.IsNull()) {
        return number;
    }

    auto remembered = Remember(cell, base, number.Value());
    return remembered ? Result<uint32>::Success(number.Value())
                      : Result<uint32>::Failure(remembered.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
