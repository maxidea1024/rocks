#include "NetLoadField.h"

#include "NetLoadServer.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/StringBuilder.h>
#include <NetLoad/NetLoadActors.generated.h>
#include <NetLoad/NetLoadActors.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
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
// Mixed의 것이다.
constexpr double LoadCircleRadius = 300.0; // cm
constexpr double LoadDeckRadius = 100.0;   // cm
constexpr double LoadDeckHeight = 90.0;    // cm
constexpr double LoadDeckSpeed = 150.0;    // cm/s
constexpr double LoadTurretSpeed = 90.0;   // 도/s
constexpr double LoadPi = 3.14159265358979323846;
// 맵이 가질 수 있는 가장 긴 변(cm)이다.
constexpr double LoadMaxMapSide = 1e9;

double LoadFraction(RandomStream& random) noexcept {
    return static_cast<double>(random.NextUInt32()) / 4'294'967'296.0;
}

// [0, side]를 오가는 자리다.
double Bounce(double value, double side) noexcept {
    const double period = 2.0 * side;
    double rest = value - period * math::Floor(value / period);
    return rest > side ? period - rest : rest;
}

// 맵의 끝에서 되돌아오는 길이면 -1이다.
double BounceSign(double value, double side) noexcept {
    const double period = 2.0 * side;
    return value - period * math::Floor(value / period) > side ? -1.0 : 1.0;
}

// angle(rad)에서 원을 돌 때 가는 쪽을 보는 회전이다. 자리와 함께 바뀌므로 배치의 단위 둘이 간다.
Quatd FacingAlongCircle(double angle) noexcept {
    const double yaw = math::Fmod(angle * 180.0 / LoadPi + 90.0, 360.0);
    return Rotator<double>(0.0, yaw, 0.0).ToQuaternion();
}

Result<void> SetVelocity(World& world, ObjectHandle component, const Vec3d& velocity) noexcept {
    return world.With<SceneComponent>(
        component, [&](SceneComponent& scene) noexcept { scene.SetComponentVelocity(velocity); });
}

Result<ObjectHandle> RootOf(World& world, ObjectHandle actor) noexcept {
    return world.With<Actor>(actor,
                             [](const Actor& value) noexcept { return value.RootComponent(); });
}

} // namespace

bool NetLoadField::IsValid(const NetLoadDesc& desc) noexcept {
    return desc.connections != 0 && desc.neighbors != 0 && desc.movers <= desc.actors &&
           desc.crowdMovers <= desc.crowdActors && desc.tickRate >= 10 && desc.tickRate <= 240 &&
           desc.mapSide >= 0.0 && desc.mapSide < LoadMaxMapSide;
}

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

Vec3d NetLoadField::VelocityAt(const Walker& walker, uint32 tick) const noexcept {
    const double steps = static_cast<double>(tick);
    return Vec3d(walker.step.x * BounceSign(walker.start.x + walker.step.x * steps, side_),
                 walker.step.y * BounceSign(walker.start.y + walker.step.y * steps, side_), 0.0) /
           tickSeconds_;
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

Result<ObjectHandle> NetLoadField::TrySpawnCarrier(World& world, const Vec3d& place) noexcept {
    auto made = world.SpawnActor<NetLoadCarrier>(
        SpawnParams::At(Transform(Quatd::Identity(), place, Vec3d::One())));
    if (!made) {
        return made;
    }

    auto turret = world.With<NetLoadCarrier>(
        made.Value(), [](const NetLoadCarrier& value) noexcept { return value.turret.Handle(); });
    if (!turret) {
        return turret;
    }

    auto set = world.With<Component>(
        turret.Value(), [](Component& value) noexcept { return value.SetReplicated(true); });
    if (!set) {
        return Result<ObjectHandle>::Failure(set.Error());
    }

    return made;
}

Result<void> NetLoadField::Board(World& world, ObjectHandle rider, ObjectHandle carrier) noexcept {
    auto deck = RootOf(world, carrier);
    auto root = RootOf(world, rider);
    if (!deck || !root) {
        return Result<void>::Failure(deck ? root.Error() : deck.Error());
    }

    return world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
        if (auto attached =
                scene.AttachTo(deck.Value(), AttachmentRules::SnapToTargetNotIncludingScale());
            !attached) {
            return attached;
        }

        return scene.SetRelativeLocation(Vec3d(0.0, 0.0, LoadDeckHeight));
    });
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
        const bool isMixed = desc_.scene == NetLoadScene::Mixed && number < desc_.movers;
        auto made = isMixed && RoleOf(number) == Role::Carrier
                        ? TrySpawnCarrier(world, walker.start)
                        : TrySpawn(world, walker.start, number);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (isMixed && (RoleOf(number) == Role::Sitter || RoleOf(number) == Role::Stroller)) {
            const ObjectHandle carrier = actors_[number - number % RoleCount];
            if (auto boarded = Board(world, made.Value(), carrier); !boarded) {
                return boarded;
            }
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

Result<void> NetLoadField::MoveMixed(World& world, uint32 tick, uint32 number) noexcept {
    const ObjectHandle actor = actors_[number];
    const Walker& walker = walkers_[number];
    const Role role = RoleOf(number);
    if (role == Role::Sitter) {
        return Result<void>::Success(); // 탈것이 옮긴다
    }

    auto root = RootOf(world, actor);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    const double seconds = static_cast<double>(tick) * tickSeconds_;
    if (role == Role::Stroller) {
        const double angle = seconds * LoadDeckSpeed / LoadDeckRadius;
        const Vec3d toward(math::Cos(angle), math::Sin(angle), 0.0);
        auto moved = world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
            auto placed = scene.SetRelativeLocation(toward * LoadDeckRadius +
                                                    Vec3d(0.0, 0.0, LoadDeckHeight));
            if (!placed) {
                return placed;
            }

            return scene.SetRelativeRotation(FacingAlongCircle(angle));
        });
        if (!moved) {
            return moved;
        }

        return SetVelocity(world, root.Value(), Vec3d(-toward.y, toward.x, 0.0) * LoadDeckSpeed);
    }

    if (role == Role::Circler) {
        const double angle = seconds * LoadWalkSpeed / LoadCircleRadius;
        const Vec3d toward(math::Cos(angle), math::Sin(angle), 0.0);
        auto moved =
            MoveActor(world, actor, walker.start + toward * LoadCircleRadius, tick, number);
        if (!moved) {
            return moved;
        }

        auto turned = world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
            return scene.SetRelativeRotation(FacingAlongCircle(angle));
        });
        if (!turned) {
            return turned;
        }

        return SetVelocity(world, root.Value(), Vec3d(-toward.y, toward.x, 0.0) * LoadWalkSpeed);
    }

    auto turret = world.With<NetLoadCarrier>(actor, [&](NetLoadCarrier& value) noexcept {
        auto moved = value.SetActorLocation(PlaceAt(walker, tick));
        return moved ? Result<ObjectHandle>::Success(value.turret.Handle())
                     : Result<ObjectHandle>::Failure(moved.Error());
    });
    if (!turret) {
        return Result<void>::Failure(turret.Error());
    }

    const double yaw = math::Fmod(seconds * LoadTurretSpeed, 360.0);
    auto turned = world.With<SceneComponent>(turret.Value(), [&](SceneComponent& scene) noexcept {
        return scene.SetRelativeRotation(Rotator<double>(0.0, yaw, 0.0).ToQuaternion());
    });
    if (!turned) {
        return turned;
    }

    return SetVelocity(world, root.Value(), VelocityAt(walker, tick));
}

Result<void> NetLoadField::Move(NetLoadServer& server, uint32 tick) noexcept {
    World& world = server.CurrentWorld();
    tick_ = tick;
    for (uint32 number = 0; number < walkers_.Size(); ++number) {
        auto moved =
            desc_.scene == NetLoadScene::Mixed
                ? MoveMixed(world, tick, number)
                : MoveActor(world, actors_[number], PlaceAt(walkers_[number], tick), tick, number);
        if (!moved) {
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
        if (pawns[player].IsNull()) {
            continue; // 나간 접속자의 자리다
        }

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
