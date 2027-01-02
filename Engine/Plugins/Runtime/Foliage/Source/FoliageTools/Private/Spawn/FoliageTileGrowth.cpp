// 타일 하나의 숲을 자라게 하는 단계(Docs/Design/Foliage 13.3절).
#include "FoliageTileGrowth.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnFight.h"
#include "FoliageSpawnRandom.h"

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/FoliageHash.h>

namespace rocks {

namespace {

// 죽은 식물이 산 것보다 이만큼 더 많으면 비운다. 빽빽하게 뿌리면 대부분이 죽어, 두면 메모리가
// 씨앗의 수만큼 커진다.
constexpr usize FoliageDeadPlants = 4096;

// 식물이나 이웃 이만큼마다 취소를 본다.
constexpr uint32 FoliageCancelEvery = 1024;

// 표준 정규 난수를 자르는 곳이다. 열에 아홉은 이 안이다(UE와 같다).
constexpr double FoliageNormalLimit = 1.64;

} // namespace

Result<void> FoliageTileGrowth::Run() noexcept {
    if (auto cancelled = cancel_.CheckCancelled(); !cancelled) {
        return cancelled;
    }

    if (auto made = seedsOfType_.TryResize(plan_.types.Size()); !made) {
        return made;
    }

    for (const bool shade : {false, true}) {
        inShade_ = shade;
        if (auto grown = RunPass(); !grown) {
            return grown;
        }
    }

    return Rebuild();
}

Result<FoliageSimulatedTile> FoliageTileGrowth::Take() noexcept {
    const auto axis = [this](double value) noexcept -> usize {
        return value < 0.0 ? 0 : (value < plan_.tileSize ? 1 : 2);
    };
    const auto regionOf = [&axis](const FoliageSpawnPlant& plant) noexcept -> usize {
        return axis(plant.place.y) * 3 + axis(plant.place.x);
    };

    FoliageSimulatedTile tile;
    for (const FoliageSpawnPlant& plant : plants_) {
        ++tile.regionStart[regionOf(plant) + 1];
    }

    uint32 next[FoliageSimulatedTile::RegionCount] = {};
    for (usize region = 0; region < FoliageSimulatedTile::RegionCount; ++region) {
        next[region] = tile.regionStart[region];
        tile.regionStart[region + 1] += tile.regionStart[region];
    }

    if (auto made = tile.plants.TryResize(plants_.Size()); !made) {
        return Result<FoliageSimulatedTile>::Failure(made.Error());
    }

    for (const FoliageSpawnPlant& plant : plants_) {
        tile.plants[next[regionOf(plant)]++] = plant;
    }

    return Result<FoliageSimulatedTile>::Success(Move(tile));
}

uint32 FoliageTileGrowth::CrowdedType() const noexcept {
    uint32 crowded = 0;
    uint64 most = 0;
    for (uint32 type = 0; type < plan_.types.Size(); ++type) {
        uint64 count = hasTooManySeeds_ ? seedsOfType_[type] : 0;
        for (usize number = 0; !hasTooManySeeds_ && number < plants_.Size(); ++number) {
            count += alive_[number] != 0 && plants_[number].type == type ? 1 : 0;
        }

        if (count > most) {
            most = count;
            crowded = type;
        }
    }

    return crowded;
}

Result<void> FoliageTileGrowth::RunPass() noexcept {
    if (auto sown = Sow(); !sown) {
        return sown;
    }

    int32 steps = 0;
    for (uint32 type = 0; type < plan_.types.Size(); ++type) {
        if (GrowsNow(type)) {
            steps = math::Max(steps, plan_.types[type].numSteps);
        }
    }

    for (int32 step = 1; step <= steps; ++step) {
        if (auto aged = AgeAll(step); !aged) {
            return aged;
        }

        if (auto spread = SpreadAll(step); !spread) {
            return spread;
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageTileGrowth::Sow() noexcept {
    if (auto rebuilt = Rebuild(); !rebuilt) {
        return rebuilt;
    }

    // 종류 하나가 뿌리는 씨앗이다.
    struct Sower {
        uint32 type = 0;
        uint64 count = 0;
        double shade = 0.0;
        RandomStream random{0};
    };

    Array<Sower> sowers(FoliageAllocator());
    uint64 most = 0;
    for (uint32 type = 0; type < plan_.types.Size(); ++type) {
        const FoliageSpawnTypeValues& values = plan_.types[type];
        const uint64 count = values.SeedCount(plan_.tileSize);
        if (!GrowsNow(type) || count == 0) {
            continue;
        }

        if (auto counted = CountSeeds(type, count); !counted) {
            return counted;
        }

        // distributionSeed가 같은 종류는 같은 자리를 뽑아, 거기서 가장 큰 그늘만큼 떨어져 난다.
        uint64 seed = AddFoliageHash(0, static_cast<uint32>(plan_.randomSeed));
        seed = AddFoliageHash(seed, variant_);
        seed = AddFoliageHash(seed, inShade_ ? 1 : 0);
        seed = AddFoliageHash(seed, static_cast<uint32>(values.distributionSeed));
        Sower sower{type, count, 0.0, RandomStream(seed)};
        for (uint32 other = 0; other < plan_.types.Size(); ++other) {
            const FoliageSpawnTypeValues& shading = plan_.types[other];
            if (GrowsNow(other) && shading.distributionSeed == values.distributionSeed) {
                const double shade = static_cast<double>(shading.shadeRadius) *
                                     static_cast<double>(shading.ScaleAt(shading.maxAge));
                sower.shade = math::Max(sower.shade, shade);
            }
        }

        if (auto added = sowers.TryPushBack(sower); !added) {
            return added;
        }

        most = math::Max(most, count);
    }

    const usize trees = inShade_ ? plants_.Size() : 0;
    pinned_ = trees;
    for (uint64 number = 0; number < most; ++number) {
        for (Sower& sower : sowers) {
            if (number >= sower.count) {
                continue;
            }

            if (auto sown = SowOne(sower.type, number, sower.shade, trees, sower.random); !sown) {
                return sown;
            }
        }
    }

    pinned_ = 0;
    return Result<void>::Success();
}

Result<void> FoliageTileGrowth::SowOne(uint32 type, uint64 number, double shade, usize trees,
                                       RandomStream& random) noexcept {
    const FoliageSpawnTypeValues& values = plan_.types[type];
    uint64 key = AddFoliageHash(0, static_cast<uint32>(plan_.randomSeed));
    key = AddFoliageHash(key, variant_);
    key = AddFoliageHash(key, inShade_ ? 1 : 0);
    key = AddFoliageHash(key, values.asset);
    key = AddFoliageHash(key, number);

    FoliageSpawnPlant plant;
    plant.key = key;
    plant.type = type;
    RandomStream own(key);
    plant.age =
        static_cast<float>(FoliageRandomIn(0.0, static_cast<double>(values.maxInitialAge), own));
    plant.scale = values.ScaleAt(plant.age);

    double distance = 0.0;
    if (trees > 0) {
        // 이미 자란 나무의 줄기 바로 밖이다.
        const FoliageSpawnPlant& tree = plants_[random.NextUInt32Below(static_cast<uint32>(trees))];
        const double trunk = static_cast<double>(plan_.types[tree.type].collisionRadius) *
                             static_cast<double>(tree.scale);
        const double stem =
            static_cast<double>(values.collisionRadius) * static_cast<double>(plant.scale);
        plant.place = tree.place;
        distance = trunk + stem;
    } else {
        plant.place.x = FoliageRandomIn(0.0, plan_.tileSize, random);
        plant.place.y = FoliageRandomIn(0.0, plan_.tileSize, random);
        distance = shade;
    }

    // 자리의 난수는 여러 종류가 같을 수 있다. 방향은 제 것이라 서로를 둘러싸고 난다.
    const Vec2d direction = FoliageRandomDirection(own);
    distance += FoliageRandomIn(0.0, static_cast<double>(values.maxInitialSeedOffset), own);
    const double x = direction.x * distance;
    const double y = direction.y * distance;
    plant.place.x += x;
    plant.place.y += y;
    return Plant(plant);
}

Result<void> FoliageTileGrowth::AgeAll(int32 step) noexcept {
    for (usize number = 0; number < plants_.Size(); ++number) {
        FoliageSpawnPlant& plant = plants_[number];
        if (alive_[number] != 0 && GrowsAt(plant.type, step)) {
            plant.age = plan_.types[plant.type].AgeAfter(plant.age, 1);
            plant.scale = plan_.types[plant.type].ScaleAt(plant.age);
        }
    }

    if (auto rebuilt = Rebuild(); !rebuilt) {
        return rebuilt;
    }

    for (uint32 number = 0; number < plants_.Size(); ++number) {
        if (alive_[number] == 0 || !GrowsAt(plants_[number].type, step)) {
            continue;
        }

        if (auto checked = CheckIn(); !checked) {
            return checked;
        }

        auto won = WinPlace(number, plants_[number]);
        if (!won) {
            return Result<void>::Failure(won.Error());
        }

        if (!won.Value()) {
            Kill(number);
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageTileGrowth::SpreadAll(int32 step) noexcept {
    // 이번 단계에 떨어진 씨앗은 이번에 퍼지지 않는다.
    parents_ = plants_.Size();
    for (parent_ = 0; parent_ < parents_; ++parent_) {
        const uint32 type = plants_[parent_].type;
        const FoliageSpawnTypeValues& values = plan_.types[type];
        if (!GrowsAt(type, step)) {
            continue;
        }

        const int32 left =
            static_cast<int32>(math::Floor(values.maxAge - static_cast<float>(step)));
        // 앞서 떨어진 제 씨앗이나 다른 씨앗에 져서 없어질 수 있어 씨앗마다 본다.
        for (int32 seed = 0; seed < values.seedsPerStep && alive_[parent_] != 0; ++seed) {
            if (auto checked = CheckIn(); !checked) {
                return checked;
            }

            if (auto counted = CountSeeds(type, 1); !counted) {
                return counted;
            }

            const FoliageSpawnPlant parent = plants_[parent_];
            FoliageSpawnPlant child;
            child.key = AddFoliageHash(AddFoliageHash(parent.key, static_cast<uint32>(step)),
                                       static_cast<uint32>(seed));
            child.type = type;
            RandomStream random(child.key);
            child.age = static_cast<float>(
                FoliageRandomIn(0.0, static_cast<double>(values.maxInitialAge), random));
            child.scale = values.ScaleAt(child.age);

            const float grown = values.ScaleAt(values.AgeAfter(parent.age, left));
            const float childGrown = values.ScaleAt(values.AgeAfter(child.age, left));
            const double clear = static_cast<double>(values.ReachRadius()) *
                                 (static_cast<double>(grown) + static_cast<double>(childGrown));
            const double normal =
                math::Clamp(FoliageRandomNormal(random), -FoliageNormalLimit, FoliageNormalLimit) /
                FoliageNormalLimit;
            const double spread = static_cast<double>(values.spreadVariance) * normal;
            const double distance =
                clear + static_cast<double>(values.averageSpreadDistance) + spread;
            const Vec2d direction = FoliageRandomDirection(random);
            if (math::Abs(distance) < clear) {
                continue;
            }

            const double x = direction.x * distance;
            const double y = direction.y * distance;
            child.place = Vec2d(parent.place.x + x, parent.place.y + y);
            if (auto planted = Plant(child); !planted) {
                return planted;
            }
        }
    }

    parent_ = NumericLimits<usize>::Max();
    return Result<void>::Success();
}

Result<void> FoliageTileGrowth::Plant(const FoliageSpawnPlant& plant) noexcept {
    const double first = -plan_.tileSize;
    const double end = plan_.tileSize * 2.0;
    if (auto checked = CheckIn(); !checked) {
        return checked;
    }

    if (plant.place.x < first || plant.place.y < first || plant.place.x >= end ||
        plant.place.y >= end) {
        return Result<void>::Success();
    }

    const uint32 number = static_cast<uint32>(plants_.Size());
    auto won = WinPlace(number, plant);
    if (!won) {
        return Result<void>::Failure(won.Error());
    }

    if (!won.Value()) {
        return Result<void>::Success();
    }

    if (aliveCount_ >= limits_.plants) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto added = plants_.TryPushBack(plant); !added) {
        return added;
    }

    if (auto added = alive_.TryPushBack(1); !added) {
        return added;
    }

    ++aliveCount_;
    if (auto added = grid_.Add(number, plant); !added) {
        return added;
    }

    const usize dead = plants_.Size() - aliveCount_;
    return dead > aliveCount_ + pinned_ + FoliageDeadPlants ? Rebuild() : Result<void>::Success();
}

Result<bool> FoliageTileGrowth::WinPlace(uint32 number, const FoliageSpawnPlant& plant) noexcept {
    bool wins = true;
    uint32 visited = 0;
    Result<void> added = Result<void>::Success();
    losers_.Clear();
    grid_.ForEachRival(plant, [&](uint32 other) noexcept {
        ++visited;
        if (other == number) {
            return true;
        }

        const FoliageSpawnPlant& neighbour = plants_[other];
        const int32 strength = CompareFoliageStrength(plan_, plant, neighbour);
        // 값이 모두 같으면 나중에 난 것이 남는다.
        if (strength < 0 || (strength == 0 && number < other)) {
            wins = !LosesFoliageFight(plan_, plant, neighbour);
            return wins;
        }

        if (LosesFoliageFight(plan_, neighbour, plant)) {
            added = losers_.TryPushBack(other);
        }

        return added.IsOk();
    });

    if (!added) {
        return Result<bool>::Failure(added.Error());
    }

    if (auto checked = CheckIn(visited); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    if (wins) {
        for (const uint32 loser : losers_) {
            Kill(loser);
        }
    }

    return Result<bool>::Success(wins);
}

void FoliageTileGrowth::Kill(uint32 number) noexcept {
    alive_[number] = 0;
    --aliveCount_;
    grid_.Remove(number);
}

Result<void> FoliageTileGrowth::Rebuild() noexcept {
    usize kept = 0;
    usize keptParent = parent_;
    usize keptParents = 0;
    for (usize number = 0; number < plants_.Size(); ++number) {
        if (alive_[number] == 0 && number >= pinned_ && number != parent_) {
            continue;
        }

        keptParents += number < parents_ ? 1 : 0;
        keptParent = number == parent_ ? kept : keptParent;
        plants_[kept] = plants_[number];
        alive_[kept] = alive_[number];
        ++kept;
    }

    parent_ = keptParent;
    parents_ = keptParents;

    if (auto cut = plants_.TryResize(kept); !cut) {
        return cut;
    }

    if (auto cut = alive_.TryResize(kept); !cut) {
        return cut;
    }

    grid_.Reset();
    for (uint32 number = 0; number < kept; ++number) {
        if (alive_[number] == 0) {
            continue;
        }

        if (auto added = grid_.Add(number, plants_[number]); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageTileGrowth::CountSeeds(uint32 type, uint64 count) noexcept {
    seeds_ += count;
    seedsOfType_[type] += count;
    hasTooManySeeds_ = seeds_ > limits_.seeds;
    return hasTooManySeeds_ ? Result<void>::Failure(ErrorCode::CapacityExceeded)
                            : Result<void>::Success();
}

Result<void> FoliageTileGrowth::CheckIn(uint32 amount) noexcept {
    work_ += amount;
    if (work_ < FoliageCancelEvery) {
        return Result<void>::Success();
    }

    work_ = 0;
    return cancel_.CheckCancelled();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
