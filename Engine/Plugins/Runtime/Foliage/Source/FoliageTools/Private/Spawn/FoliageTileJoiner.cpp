// 타일을 이어 붙이는 단계(Docs/Design/Foliage 13.4절).
#include "FoliageTileJoiner.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnFight.h"
#include "FoliageTileRange.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Foliage/FoliageHash.h>

namespace rocks {

namespace {

// 한 번에 다룰 수 있는 식물의 수다.
constexpr usize FoliageMaxJoinedPlants = 16777216;

// 볼륨의 둘레와 사슬까지 더해 놓을 수 있는 타일의 수다.
constexpr usize FoliageMaxLoadedTiles = 4 * MaxFoliageJoinTiles;

uint64 FoliageTieOrder(const FoliageSpawnSpot& spot) noexcept {
    uint64 order = AddFoliageHash(0, static_cast<uint32>(spot.tile.x));
    order = AddFoliageHash(order, static_cast<uint32>(spot.tile.y));
    return AddFoliageHash(order, spot.number);
}

} // namespace

Result<Array<FoliageSpawnSpot>> FoliageTileJoiner::Join(const Box2<double>& area) noexcept {
    using Out = Result<Array<FoliageSpawnSpot>>;
    auto range = FoliageTileRange::Make(area, FoliageJoinSlack, plan_.tileSize);
    if (!range) {
        return Out::Failure(range.Error());
    }

    if (range.Value().Count() > MaxFoliageJoinTiles) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    for (int32 y = range.Value().first.y; y <= range.Value().last.y; ++y) {
        for (int32 x = range.Value().first.x; x <= range.Value().last.x; ++x) {
            if (auto loaded = Load(IntVec2(x, y)); !loaded) {
                return Out::Failure(loaded.Error());
            }
        }
    }

    Array<FoliageSpawnSpot> living(FoliageAllocator());
    // 묻는 동안 둘레의 식물이 더해진다. 그것은 area 밖이다.
    const uint32 count = static_cast<uint32>(spots_.Size());
    for (uint32 spot = 0; spot < count; ++spot) {
        const Vec2d place = spots_[spot].plant.place;
        if (place.x < area.min.x || place.y < area.min.y || place.x >= area.max.x ||
            place.y >= area.max.y) {
            continue;
        }

        if (auto decided = Decide(spot); !decided) {
            return Out::Failure(decided.Error());
        }

        if (states_[spot] == State::Lives) {
            if (auto added = living.TryPushBack(spots_[spot]); !added) {
                return Out::Failure(added.Error());
            }
        }
    }

    living.Sort([](const FoliageSpawnSpot& left, const FoliageSpawnSpot& right) noexcept {
        if (left.tile.y != right.tile.y) {
            return left.tile.y < right.tile.y;
        }

        return left.tile.x != right.tile.x ? left.tile.x < right.tile.x
                                           : left.number < right.number;
    });
    return Out::Success(Move(living));
}

Result<void> FoliageTileJoiner::Load(const IntVec2& home) noexcept {
    const uint64 key = (static_cast<uint64>(static_cast<uint32>(home.y)) << 32) |
                       static_cast<uint64>(static_cast<uint32>(home.x));
    if (loaded_.Contains(key)) {
        return Result<void>::Success();
    }

    if (loaded_.Count() >= FoliageMaxLoadedTiles) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto cancelled = cancel_.CheckCancelled(); !cancelled) {
        return cancelled;
    }

    for (int32 y = -1; y <= 1; ++y) {
        for (int32 x = -1; x <= 1; ++x) {
            const IntVec2 tile(home.x - x, home.y - y);
            auto simulated = tiles_.Require(plan_.VariantOf(tile), cancel_);
            if (!simulated) {
                return Result<void>::Failure(simulated.Error());
            }

            usize first = 0;
            const Span<const FoliageSpawnPlant> plants =
                simulated.Value()->Region(IntVec2(x, y), first);
            if (plants.Size() > FoliageMaxJoinedPlants - spots_.Size()) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            const Vec2d corner(static_cast<double>(tile.x) * plan_.tileSize,
                               static_cast<double>(tile.y) * plan_.tileSize);
            for (usize index = 0; index < plants.Size(); ++index) {
                FoliageSpawnSpot spot;
                spot.plant = plants[index];
                spot.plant.place.x += corner.x;
                spot.plant.place.y += corner.y;
                spot.tile = tile;
                spot.number = static_cast<uint32>(first + index);

                const uint32 item = static_cast<uint32>(spots_.Size());
                if (auto added = spots_.TryPushBack(spot); !added) {
                    return added;
                }

                if (auto added = states_.TryPushBack(State::Unknown); !added) {
                    return added;
                }

                if (auto added = grid_.Add(item, spot.plant); !added) {
                    return added;
                }
            }
        }
    }

    auto marked = loaded_.Add(key);
    return marked ? Result<void>::Success() : Result<void>::Failure(marked.Error());
}

Result<void> FoliageTileJoiner::Decide(uint32 spot) noexcept {
    if (states_[spot] != State::Unknown) {
        return Result<void>::Success();
    }

    if (auto asked = Ask(spot); !asked) {
        return asked;
    }

    while (!questions_.IsEmpty()) {
        Question& question = questions_.Last();
        if (question.next < question.end) {
            const uint32 rival = rivals_[question.next];
            if (states_[rival] == State::Unknown) {
                // 답이 나오면 같은 줄로 돌아와 다시 본다.
                if (auto asked = Ask(rival); !asked) {
                    return asked;
                }

                continue;
            }

            if (states_[rival] == State::Dies) {
                ++question.next;
                continue;
            }

            states_[question.spot] = State::Dies;
        } else {
            states_[question.spot] = State::Lives;
        }

        if (auto cut = rivals_.TryResize(question.firstRival); !cut) {
            return cut;
        }

        if (auto cut = questions_.TryResize(questions_.Size() - 1); !cut) {
            return cut;
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageTileJoiner::Ask(uint32 spot) noexcept {
    if (work_++ % 1024 == 0) {
        if (auto cancelled = cancel_.CheckCancelled(); !cancelled) {
            return cancelled;
        }
    }

    const FoliageSpawnSpot asked = spots_[spot];
    const double reach = FoliageReach(plan_, asked.plant);
    auto around =
        FoliageTileRange::Make(Box2<double>(asked.plant.place, asked.plant.place),
                               reach + plan_.LargestReach() + FoliageJoinSlack, plan_.tileSize);
    if (!around) {
        return Result<void>::Failure(around.Error());
    }

    for (int32 y = around.Value().first.y; y <= around.Value().last.y; ++y) {
        for (int32 x = around.Value().first.x; x <= around.Value().last.x; ++x) {
            if (auto loaded = Load(IntVec2(x, y)); !loaded) {
                return loaded;
            }
        }
    }

    Question question;
    question.spot = spot;
    question.firstRival = rivals_.Size();
    question.next = rivals_.Size();
    Result<void> added = Result<void>::Success();
    grid_.ForEachRival(asked.plant, [&](uint32 other) noexcept {
        const FoliageSpawnSpot& rival = spots_[other];
        // 같은 타일의 식물끼리는 자라면서 이미 풀었다.
        if (rival.tile != asked.tile && states_[other] != State::Dies && IsStronger(rival, asked) &&
            LosesFoliageFight(plan_, asked.plant, rival.plant)) {
            added = rivals_.TryPushBack(other);
        }

        return added.IsOk();
    });
    if (!added) {
        return added;
    }

    question.end = rivals_.Size();
    return questions_.TryPushBack(question);
}

bool FoliageTileJoiner::IsStronger(const FoliageSpawnSpot& spot,
                                   const FoliageSpawnSpot& other) const noexcept {
    const int32 strength = CompareFoliageStrength(plan_, spot.plant, other.plant);
    if (strength != 0) {
        return strength > 0;
    }

    const uint64 order = FoliageTieOrder(spot);
    const uint64 otherOrder = FoliageTieOrder(other);
    if (order != otherOrder) {
        return order > otherOrder;
    }

    if (spot.tile.x != other.tile.x) {
        return spot.tile.x > other.tile.x;
    }

    return spot.tile.y != other.tile.y ? spot.tile.y > other.tile.y : spot.number > other.number;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
