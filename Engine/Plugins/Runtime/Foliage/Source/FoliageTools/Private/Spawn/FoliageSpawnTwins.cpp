// 포갠 볼륨의 같은 나무(Docs/Design/Foliage 13.7절).
#include "FoliageSpawnTwins.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Cells/FoliageCellAccess.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/FoliageHash.h>
#include <World/World.h>

namespace rocks {

namespace {

// 정육면체의 한 변(cm)이다. 한 자리의 이웃은 대개 하나, 많아도 여덟이다.
constexpr double FoliageTwinCube = FoliageSpawnTwins::Distance * 8.0;

int64 FoliageTwinSlot(double value) noexcept {
    return static_cast<int64>(math::Floor(value / FoliageTwinCube));
}

// 다른 정육면체와 겹쳐도 된다. 거리와 종류를 다시 견준다.
uint64 FoliageTwinHash(const AssetId& type, int64 x, int64 y, int64 z) noexcept {
    uint64 hash = AddFoliageHash(0, type);
    hash = AddFoliageHash(hash, static_cast<uint64>(x));
    hash = AddFoliageHash(hash, static_cast<uint64>(y));
    return AddFoliageHash(hash, static_cast<uint64>(z));
}

} // namespace

Result<void> FoliageSpawnTwins::AddStanding(World& world,
                                            const HashSet<FoliageRowKey>& ownRows) noexcept {
    Array<ObjectHandle> cells(FoliageAllocator());
    if (auto collected = CollectFoliageCells(world, cells); !collected) {
        return collected;
    }

    for (const ObjectHandle cell : cells) {
        auto read = world.With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
                if (component.Volumes().IsEmpty()) {
                    return Result<void>::Success();
                }

                const Transform place = component.WorldTransformOrComponents();
                for (usize block = 0; block < component.Blocks().Size(); ++block) {
                    for (const FoliageInstance& plant : component.Blocks()[block].instances) {
                        // 줄이 빈 것은 지운 볼륨의 것이다. 손으로 놓은 것과 같다.
                        if (plant.volume >= component.Volumes().Size() ||
                            component.Volumes()[plant.volume].IsNull() ||
                            ownRows.Contains(FoliageRowKey{cell, plant.volume})) {
                            continue;
                        }

                        if (auto added = Add(OtherVolume, component.Types()[block].asset,
                                             place.TransformPoint(Vec3d(plant.position)));
                            !added) {
                            return added;
                        }
                    }
                }

                return Result<void>::Success();
            });
        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<bool> FoliageSpawnTwins::Claim(uint32 volume, const AssetId& type,
                                      const Vec3d& position) noexcept {
    const Vec3d reach(Distance, Distance, Distance);
    const Vec3d low = position - reach;
    const Vec3d high = position + reach;
    for (int64 z = FoliageTwinSlot(low.z); z <= FoliageTwinSlot(high.z); ++z) {
        for (int64 y = FoliageTwinSlot(low.y); y <= FoliageTwinSlot(high.y); ++y) {
            for (int64 x = FoliageTwinSlot(low.x); x <= FoliageTwinSlot(high.x); ++x) {
                const uint32* head = heads_.Find(FoliageTwinHash(type, x, y, z));
                for (uint32 index = head != nullptr ? *head : NoEntry; index != NoEntry;
                     index = entries_[index].next) {
                    const Entry& entry = entries_[index];
                    if (entry.volume != volume && entry.type == type &&
                        (entry.position - position).LengthSquared() <= Distance * Distance) {
                        return Result<bool>::Success(false);
                    }
                }
            }
        }
    }

    auto added = Add(volume, type, position);
    return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
}

Result<void> FoliageSpawnTwins::Add(uint32 volume, const AssetId& type,
                                    const Vec3d& position) noexcept {
    if (entries_.Size() >= NoEntry) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const uint64 hash = FoliageTwinHash(type, FoliageTwinSlot(position.x),
                                        FoliageTwinSlot(position.y), FoliageTwinSlot(position.z));
    const uint32 number = static_cast<uint32>(entries_.Size());
    Entry entry{position, type, volume, NoEntry};
    if (uint32* head = heads_.Find(hash)) {
        entry.next = *head;
        if (auto pushed = entries_.TryPushBack(entry); !pushed) {
            return pushed;
        }

        *head = number;
        return Result<void>::Success();
    }

    if (auto pushed = entries_.TryPushBack(entry); !pushed) {
        return pushed;
    }

    auto added = heads_.Insert(hash, number);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
