#include "NetLoadField.h"

#include "NetLoadServer.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Text/StringBuilder.h>
#include <NetLoad/NetLoadActors.generated.h>
#include <NetLoad/NetLoadActors.h>
#include <World/World.h>

namespace rocks::net {
namespace {

// 난수의 줄기다. 갈래마다 다르다.
constexpr uint32 LoadActorStream = 1;
constexpr uint32 LoadCrowdStream = 2;
constexpr uint32 LoadBurstStream = 3;
constexpr uint32 LoadPawnStream = 4;
constexpr uint32 LoadLevelStream = 5;

// 저장하는 레벨에 놓인 것의 ID다. 아래 절반은 번호다.
constexpr uint64 LoadLevelEntities = 0x4e4c'4f41'4445'4e54;

constexpr double LoadWalkSpeed = 600.0;     // cm/s
constexpr double LoadCrowdRadius = 2'500.0; // cm
constexpr uint32 LoadValueTicks = 16;       // 걷는 것은 이 tick마다 값도 하나 바뀐다
constexpr double LoadPi = 3.14159265358979323846;

double LoadFraction(RandomStream& random) noexcept {
    return static_cast<double>(random.NextUInt32()) / 4'294'967'296.0;
}

// [0, side]를 오가는 자리다.
double Bounce(double value, double side) noexcept {
    const double period = 2.0 * side;
    double rest = value - period * math::Floor(value / period);
    return rest > side ? period - rest : rest;
}

} // namespace

NetLoadField::NetLoadField(const NetLoadDesc& desc) noexcept
    : desc_(desc), tickSeconds_(1.0 / static_cast<double>(desc.tickRate)) {
    if (desc.mapSide > 0.0) {
        side_ = desc.mapSide;
        return;
    }

    // 반경 안의 넓이가 맵의 neighbors / movers가 되게 한다. 걷는 것이 없으면 모두를 센다.
    const double radius = ActorReplication{}.cullDistance;
    const uint32 spread = desc.movers != 0 ? desc.movers : desc.actors;
    side_ = radius * math::Sqrt(LoadPi * spread / static_cast<double>(desc.neighbors));
    side_ = side_ > radius ? side_ : radius;
}

NetLoadField::Walker NetLoadField::WalkerOf(uint32 kind, uint32 number,
                                            bool isCrowd) const noexcept {
    RandomStream random(desc_.seed * 0x9e37'79b9'7f4a'7c15 + number, kind);
    const double angle = LoadFraction(random) * 2.0 * LoadPi;
    const double stride = LoadWalkSpeed * tickSeconds_;
    Walker walker;
    walker.step = Vec3d(math::Cos(angle) * stride, math::Sin(angle) * stride, 0.0);
    if (isCrowd) {
        const double around = LoadFraction(random) * 2.0 * LoadPi;
        const double distance = LoadCrowdRadius * math::Sqrt(LoadFraction(random));
        walker.start = Vec3d(side_ * 0.5 + math::Cos(around) * distance,
                             side_ * 0.5 + math::Sin(around) * distance, 0.0);
    } else {
        const double x = LoadFraction(random) * side_;
        walker.start = Vec3d(x, LoadFraction(random) * side_, 0.0);
    }

    return walker;
}

Vec3d NetLoadField::PlaceAt(const Walker& walker, uint32 tick) const noexcept {
    const double steps = static_cast<double>(tick);
    return Vec3d(Bounce(walker.start.x + walker.step.x * steps, side_),
                 Bounce(walker.start.y + walker.step.y * steps, side_), 0.0);
}

Vec3d NetLoadField::PlayerPlace(uint32 player) const noexcept {
    const bool isCrowd = desc_.scene == NetLoadScene::Crowd;
    const Walker walker = WalkerOf(LoadPawnStream, player, isCrowd);
    return isCrowd ? walker.start : PlaceAt(walker, tick_);
}

Result<ObjectHandle> NetLoadField::TrySpawn(World& world, const Vec3d& place,
                                            uint32 number) noexcept {
    return TrySpawn(world, SpawnParams::At(Transform(Quatd::Identity(), place, Vec3d::One())),
                    number);
}

Result<ObjectHandle> NetLoadField::TrySpawn(World& world, const SpawnParams& params,
                                            uint32 number) noexcept {
    auto made = world.SpawnActor<NetLoadActor>(params);
    if (!made) {
        return made;
    }

    // 만든 그 자리에서 정한 값이 처음 상태로 간다.
    auto set = world.With<NetLoadActor>(made.Value(), [&](NetLoadActor& actor) noexcept {
        actor.SetStart(static_cast<float>(number % 1'000), static_cast<int32>(number % 7),
                       titles_[number % TitleCount]);
    });
    if (!set) {
        return Result<ObjectHandle>::Failure(set.Error());
    }

    return made;
}

Result<void> NetLoadField::TryFill(NetLoadServer& server) noexcept {
    for (uint32 index = 0; index < TitleCount; ++index) {
        StringBuilder<32> text(allocator_);
        if (auto written = text.TryAppendFormat("Load{}", index); !written) {
            return written;
        }

        auto name = server.GameEngine().Names().TryIntern(text.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        titles_[index] = name.Value();
    }

    World& world = server.CurrentWorld();
    for (uint32 number = 0; number < desc_.actors; ++number) {
        const Walker walker = WalkerOf(LoadActorStream, number, false);
        auto made = TrySpawn(world, walker.start, number);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (number < desc_.movers) {
            if (auto added = actors_.TryPushBack(made.Value()); !added) {
                return added;
            }

            if (auto added = walkers_.TryPushBack(walker); !added) {
                return added;
            }
        }
    }

    const uint32 crowd = desc_.scene == NetLoadScene::Crowd ? desc_.crowdActors : 0;
    for (uint32 number = 0; number < crowd; ++number) {
        const Walker walker = WalkerOf(LoadCrowdStream, number, true);
        auto made = TrySpawn(world, walker.start, number);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto added = crowd_.TryPushBack(made.Value()); !added) {
            return added;
        }

        if (auto added = crowdWalkers_.TryPushBack(walker); !added) {
            return added;
        }
    }

    return burst_.TryReserve(desc_.burstActors);
}

Result<void> NetLoadField::MoveActor(World& world, ObjectHandle actor, const Vec3d& place,
                                     uint32 tick, uint32 number) noexcept {
    auto moved = world.With<NetLoadActor>(actor, [&](NetLoadActor& value) noexcept {
        if (auto set = value.SetActorLocation(place); !set) {
            return set;
        }

        if ((tick + number) % LoadValueTicks == 0) {
            value.SetHealth(static_cast<float>((tick + number) % 100));
        }

        return Result<void>::Success();
    });
    return moved;
}

Result<void> NetLoadField::Move(NetLoadServer& server, uint32 tick) noexcept {
    World& world = server.CurrentWorld();
    tick_ = tick;
    for (uint32 number = 0; number < walkers_.Size(); ++number) {
        if (auto moved =
                MoveActor(world, actors_[number], PlaceAt(walkers_[number], tick), tick, number);
            !moved) {
            return moved;
        }
    }

    for (uint32 number = 0; number < crowd_.Size(); ++number) {
        // 가운데를 오가며 흩어지지 않는다.
        const Walker& walker = crowdWalkers_[number];
        const bool isAway = (tick / desc_.tickRate) % 2 != 0;
        const uint32 inSecond = tick % desc_.tickRate;
        const double steps =
            number < desc_.crowdMovers ? (isAway ? desc_.tickRate - inSecond : inSecond) : 0.0;
        const Vec3d place = walker.start + walker.step * steps;
        auto changed = world.With<NetLoadActor>(crowd_[number], [&](NetLoadActor& value) noexcept {
            value.SetHealth(static_cast<float>((tick + number) % 100));
            return number < desc_.crowdMovers ? value.SetActorLocation(place)
                                              : Result<void>::Success();
        });
        if (!changed) {
            return changed;
        }
    }

    const Span<const ObjectHandle> pawns = server.Pawns();
    for (uint32 player = 0; player < pawns.Size(); ++player) {
        auto moved = world.With<NetLoadPawn>(pawns[player], [&](NetLoadPawn& value) noexcept {
            return value.SetActorLocation(PlayerPlace(player));
        });
        if (!moved) {
            return moved;
        }
    }

    return Result<void>::Success();
}

Result<void> NetLoadField::TrySpawnBurst(NetLoadServer& server) noexcept {
    World& world = server.CurrentWorld();
    for (uint32 number = 0; number < desc_.burstActors; ++number) {
        auto made = TrySpawn(world, WalkerOf(LoadBurstStream, number, false).start, number);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto added = burst_.TryPushBack(made.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> NetLoadField::DestroyBurst(NetLoadServer& server) noexcept {
    World& world = server.CurrentWorld();
    for (const ObjectHandle actor : burst_) {
        if (auto destroyed = world.DestroyActor(actor); !destroyed) {
            return destroyed;
        }
    }

    burst_.Clear();
    return Result<void>::Success();
}

Result<void> NetLoadField::TryPlaceLevel(World& author, ObjectHandle level) noexcept {
    for (uint32 number = 0; number < desc_.burstLevelActors; ++number) {
        const Vec3d place = WalkerOf(LoadLevelStream, number, false).start;
        SpawnParams params =
            SpawnParams::At(Transform(Quatd::Identity(), place, Vec3d::One()), level);
        params.entityGuid = Guid{LoadLevelEntities, uint64{number} + 1};
        if (auto made = TrySpawn(author, params, number); !made) {
            return Result<void>::Failure(made.Error());
        }
    }

    return Result<void>::Success();
}

void NetLoadField::CallPawn(World& world, ObjectHandle pawn, uint32 number,
                            bool reliable) noexcept {
    // 도착하기 전에 끊긴 접속의 RPC는 버려진다. 재는 데에는 상관없다.
    (void)world.With<NetLoadPawn>(pawn, [&](NetLoadPawn& value) noexcept {
        if (reliable) {
            value.SendTell(static_cast<int32>(number));
        } else {
            value.SendShow(static_cast<int32>(number));
        }
    });
}

} // namespace rocks::net
