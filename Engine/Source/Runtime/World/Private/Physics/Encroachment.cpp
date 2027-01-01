#include <Collision/CollisionShape.h>
#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>
#include <World/Physics/Encroachment.h>
#include <World/Physics/MtdResult.h>
#include <World/Physics/OverlapResult.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// 순간 이동할 자리를 찾는다(Docs/Design/PhysicsModule 5.6절).
namespace rocks {

namespace {

// 겹침을 볼 컴포넌트 하나다. 자리는 루트에서 잰 것이다.
struct EncroachingPart {
    ObjectHandle component{};
    // 새 회전으로 돌린 뒤의 것이다.
    Vec3d offset{};
    Quatd rotation = Quatd::Identity();
};

// 앞의 방향과 나란한 몫을 빼고 더한다(UE CombineAdjustments). 두 컴포넌트가 같은 벽에 걸렸을 때 두
// 번 밀지 않는다.
Vec3d CombineAdjustments(const Vec3d& current, const Vec3d& added) noexcept {
    const double lengthSquared = current.LengthSquared();
    if (lengthSquared == 0.0) {
        return added;
    }

    const Vec3d projected = current * (Dot(added, current) / lengthSquared);
    const double projectedLength = projected.Length();
    const double length = current.Length();
    const Vec3d shared =
        projectedLength > length ? projected * (length / projectedLength) : projected;
    return current + (added - shared);
}

// Actor 하나를 여러 자리에 놓아 본다. 옮기지 않는다.
class EncroachmentTester {
public:
    explicit EncroachmentTester(World& world) noexcept
        : world_(world), parts_(world.Objects().ObjectAllocator()),
          moving_(world.Objects().ObjectAllocator()), ignored_(world.Objects().ObjectAllocator()),
          overlaps_(world.Objects().ObjectAllocator()) {
    }

    // actor에서 볼 컴포넌트를 모은다. 반환: 루트가 있는지다.
    Result<bool> Read(ObjectHandle actor, const Quatd& rotation) noexcept;

    // 루트를 location에 놓으면 막는 것과 겹치는지다. adjustment가 있으면 끝까지 보고 방향을 쓴다.
    Result<bool> Blocks(const Vec3d& location, Vec3d* adjustment) noexcept;

private:
    // 루트와 그 아래의 컴포넌트를 parts_에, 그 주인들을 moving_에 담는다.
    Result<void> Collect(ObjectHandle root) noexcept;
    Result<void> AddMoving(ObjectHandle actor) noexcept;
    Result<bool> BlocksPart(PrimitiveComponent& primitive, const Vec3d& location,
                            const Quatd& rotation, Vec3d* adjustment) noexcept;
    // 막는 겹침마다의 MTD를 더한다. 반환: 진짜로 막는 것이 남았는지다.
    bool AddPenetrations(const PrimitiveComponent& primitive, const Vec3d& location,
                         const Quatd& rotation, Vec3d& adjustment) noexcept;
    bool HasBlocking() const noexcept;
    // 정말 막는 겹침인지다. 파괴를 요청한 것은 프레임 끝까지 body가 남지만 막지 않는다(UE는 바로
    // 등록을 푼다).
    bool Obstructs(const OverlapResult& overlap) const noexcept {
        return overlap.blockingHit && !world_.IsDestroyRequested(overlap.actor) &&
               !world_.IsDestroyRequested(overlap.component);
    }

    World& world_;
    Array<EncroachingPart> parts_;
    // 함께 옮겨지는 Actor다.
    Array<ObjectHandle> moving_;
    Array<ObjectHandle> ignored_;
    Array<OverlapResult> overlaps_;
};

Result<void> EncroachmentTester::AddMoving(ObjectHandle actor) noexcept {
    for (const ObjectHandle known : moving_) {
        if (known == actor) {
            return Result<void>::Success();
        }
    }

    return moving_.TryPushBack(actor);
}

Result<void> EncroachmentTester::Collect(ObjectHandle root) noexcept {
    if (auto added = parts_.TryPushBack({.component = root}); !added) {
        return added;
    }

    for (usize index = 0; index < parts_.Size(); ++index) {
        ObjectHandle owner;
        auto listed = world_.With<SceneComponent>(
            parts_[index].component, [&](const SceneComponent& scene) noexcept -> Result<void> {
                owner = scene.GetOwner();
                parts_[index].offset = scene.WorldLocation();
                parts_[index].rotation = scene.WorldQuaternion();
                for (const ObjectHandle child : scene.Children()) {
                    if (auto added = parts_.TryPushBack({.component = child}); !added) {
                        return added;
                    }
                }

                return Result<void>::Success();
            });
        if (!listed) {
            return listed;
        }

        if (auto added = AddMoving(owner); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<bool> EncroachmentTester::Read(ObjectHandle actor, const Quatd& rotation) noexcept {
    const auto unit = rotation.TryNormalize();
    if (!unit) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (const auto state = world_.GetActorState(actor); !state) {
        return Result<bool>::Failure(state.Error());
    }

    const auto root = world_.With<Actor>(
        actor, [](const Actor& object) noexcept { return object.RootComponent(); });
    if (!root) {
        return Result<bool>::Failure(root.Error());
    }

    if (root.Value().IsNull()) {
        return Result<bool>::Success(false);
    }

    if (auto collected = Collect(root.Value()); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    const Vec3d rootLocation = parts_[0].offset;
    const Quatd rootRotation = parts_[0].rotation;

    // 이동 컴포넌트는 그 하나만 World를 쓸고 다닌다. 나머지는 이동하다가도 벽에 들어간다(UE).
    ObjectHandle swept;
    if (const ObjectHandle movement = world_.FindComponent<MovementComponent>(actor);
        !movement.IsNull()) {
        (void)world_.With<MovementComponent>(movement,
                                             [&](const MovementComponent& component) noexcept {
                                                 swept = component.UpdatedComponent();
                                                 // 등록하면 루트를 잡는다. 깨우지 않은 견본도
                                                 // 깨운 것과 같이 본다.
                                                 if (swept.IsNull() && !component.IsRegistered() &&
                                                     component.AutoRegistersUpdatedComponent()) {
                                                     swept = root.Value();
                                                 }
                                             });
    }

    EncroachingPart only{.component = swept};
    const auto sweptPrimitive =
        world_.With<PrimitiveComponent>(swept, [&](const PrimitiveComponent& primitive) noexcept {
            only.offset = primitive.WorldLocation();
            only.rotation = primitive.WorldQuaternion();
        });
    if (sweptPrimitive) {
        parts_.Clear();
        // Collect가 이미 한 칸 넘게 잡았다.
        if (auto added = parts_.TryPushBack(only); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    const Quatd turn = unit.Value() * rootRotation.Conjugate();
    for (EncroachingPart& part : parts_) {
        part.offset = turn.RotateVector(part.offset - rootLocation);
        part.rotation = turn * part.rotation;
    }

    return Result<bool>::Success(true);
}

bool EncroachmentTester::HasBlocking() const noexcept {
    for (const OverlapResult& overlap : overlaps_) {
        if (Obstructs(overlap)) {
            return true;
        }
    }

    return false;
}

bool EncroachmentTester::AddPenetrations(const PrimitiveComponent& primitive, const Vec3d& location,
                                         const Quatd& rotation, Vec3d& adjustment) noexcept {
    const PhysicsScene& scene = *world_.GetPhysicsScene();
    const CollisionShape full = primitive.GetCollisionShape(0.0);
    const CollisionShape shrunken = primitive.GetCollisionShape(-EncroachEpsilon);
    bool blocked = false;
    for (const OverlapResult& overlap : overlaps_) {
        if (!Obstructs(overlap)) {
            continue;
        }

        const auto welded = world_.With<PrimitiveComponent>(
            overlap.component,
            [](const PrimitiveComponent& other) noexcept { return other.IsWelded(); });
        const ObjectHandle part = welded && welded.Value() ? overlap.component : ObjectHandle{};
        MtdResult mtd;
        const auto penetrates =
            scene.ComputePenetration(overlap.body, part, full, location, rotation, mtd);
        if (!penetrates || !penetrates.Value()) {
            // 일부만으로 밀면 벽 반대쪽으로 나갈 수 있다.
            adjustment = Vec3d::Zero();
            return true;
        }

        // 닿기만 한 것이다. 줄인 형상이 정말 겹치는지 다시 본다(UE).
        if (math::IsNearlyZero(mtd.distance, math::SmallNumber<double>)) {
            const auto still =
                scene.ComputePenetration(overlap.body, part, shrunken, location, rotation, mtd);
            if (!still || !still.Value()) {
                continue;
            }
        }

        blocked = true;
        adjustment = adjustment + mtd.direction * mtd.distance;
    }

    return blocked;
}

Result<bool> EncroachmentTester::BlocksPart(PrimitiveComponent& primitive, const Vec3d& location,
                                            const Quatd& rotation, Vec3d* adjustment) noexcept {
    const auto collision = primitive.TryResolveCollision();
    if (!collision) {
        return Result<bool>::Failure(collision.Error());
    }

    if (!CollisionEnabledHasQuery(collision.Value().collisionEnabled)) {
        return Result<bool>::Success(false);
    }

    ignored_.Clear();
    if (auto added = ignored_.TryAppend(primitive.MoveIgnoreActors()); !added) {
        return Result<bool>::Failure(added.Error());
    }

    if (auto added = ignored_.TryAppend(moving_.View()); !added) {
        return Result<bool>::Failure(added.Error());
    }

    QueryParams params;
    params.traceComplex = primitive.GetTraceComplexOnMove();
    params.ignoreActors = ignored_.View();
    params.ignoreComponents = primitive.MoveIgnoreComponents();
    params.ignoreTouches = true;
    params.overlapPerBody = true;
    const CollisionShape shape = primitive.GetCollisionShape(-EncroachEpsilon);
    if (shape.kind == CollisionShapeKind::Box &&
        !world_.With<BoxComponent>(primitive.Handle(), [](const BoxComponent&) noexcept {})) {
        // 상자가 아닌 컴포넌트의 상자는 bounds다. 자기 body로 보는 쪽이 맞다(UE). 빠져나갈 방향은
        // 없다.
        if (auto found = ComponentOverlapAll(world_, primitive.Handle(), location, rotation, params,
                                             overlaps_);
            !found) {
            return found;
        }

        return Result<bool>::Success(HasBlocking());
    }

    const QueryFilter filter =
        QueryFilter::ByChannel(collision.Value().objectType, collision.Value().responses);
    auto found = OverlapAll(world_, location, rotation, shape, filter, params, overlaps_);
    if (!found || !found.Value()) {
        return found;
    }

    return Result<bool>::Success(adjustment == nullptr
                                     ? HasBlocking()
                                     : AddPenetrations(primitive, location, rotation, *adjustment));
}

Result<bool> EncroachmentTester::Blocks(const Vec3d& location, Vec3d* adjustment) noexcept {
    if (!location.IsFinite()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    bool blocked = false;
    Vec3d total = Vec3d::Zero();
    for (const EncroachingPart& part : parts_) {
        Vec3d found = Vec3d::Zero();
        const auto blocks = world_.With<PrimitiveComponent>(
            part.component, [&](PrimitiveComponent& primitive) noexcept {
                return BlocksPart(primitive, location + part.offset, part.rotation,
                                  adjustment != nullptr ? &found : nullptr);
            });
        if (!blocks) {
            // Primitive가 아닌 컴포넌트는 부딪히지 않는다.
            if (blocks.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<bool>::Failure(blocks.Error());
        }

        if (!blocks.Value()) {
            continue;
        }

        blocked = true;
        if (adjustment == nullptr) {
            break;
        }

        total = CombineAdjustments(total, found);
    }

    if (adjustment != nullptr) {
        *adjustment = total;
    }

    return Result<bool>::Success(blocked);
}

// 밀어 볼 수평 방향의 수다.
constexpr usize SidewaysCount = 8;

// (x, y)로 만든 수평 방향들이다(UE FindTeleportSpot). 첫 것이 센 방향이고 나머지는 부호와 축을 바꾼
// 것이다. 하나가 0이면 바꿔도 같은 것이 많으므로 대각선을 넣는다.
void MakeSideways(double x, double y, Vec3d (&out)[SidewaysCount]) noexcept {
    out[0] = Vec3d(x, y, 0.0);
    if (x != 0.0 && y != 0.0) {
        out[1] = Vec3d(-x, y, 0.0);
        out[2] = Vec3d(x, -y, 0.0);
        out[3] = Vec3d(-x, -y, 0.0);
        out[4] = Vec3d(y, x, 0.0);
        out[5] = Vec3d(-y, x, 0.0);
        out[6] = Vec3d(y, -x, 0.0);
        out[7] = Vec3d(-y, -x, 0.0);
        return;
    }

    const double length = x != 0.0 ? x : y;
    out[1] = Vec3d(-x, -y, 0.0);
    out[2] = Vec3d(y, x, 0.0);
    out[3] = Vec3d(-y, -x, 0.0);
    out[4] = Vec3d(length, length, 0.0);
    out[5] = Vec3d(length, -length, 0.0);
    out[6] = Vec3d(-length, length, 0.0);
    out[7] = Vec3d(-length, -length, 0.0);
}

} // namespace

Result<bool> EncroachesBlockingGeometry(World& world, ObjectHandle actor, const Vec3d& location,
                                        const Quatd& rotation, Vec3d* adjustment) noexcept {
    if (adjustment != nullptr) {
        *adjustment = Vec3d::Zero();
    }

    EncroachmentTester tester(world);
    if (auto read = tester.Read(actor, rotation); !read) {
        return read;
    }

    return tester.Blocks(location, adjustment);
}

Result<Optional<Vec3d>> FindTeleportSpot(World& world, ObjectHandle actor, const Vec3d& location,
                                         const Quatd& rotation) noexcept {
    using Found = Result<Optional<Vec3d>>;
    EncroachmentTester tester(world);
    if (const auto read = tester.Read(actor, rotation); !read) {
        return Found::Failure(read.Error());
    }

    Vec3d adjustment;
    const auto blocked = tester.Blocks(location, &adjustment);
    if (!blocked) {
        return Found::Failure(blocked.Error());
    }

    if (!blocked.Value()) {
        return Found::Success(location);
    }

    // 첫 후보는 센 방향의 Z만, 그다음은 XY만, 마지막은 둘 다다.
    const auto kept = [](double value) noexcept {
        return math::IsNearlyZero(value, math::KindaSmallNumber<double>) ? 0.0 : value;
    };
    const Vec3d up(0.0, 0.0, kept(adjustment.z));
    const double x = kept(adjustment.x);
    const double y = kept(adjustment.y);
    Vec3d sideways[SidewaysCount];
    MakeSideways(x, y, sideways);
    // 게임 중에는 센 방향만 본다. 바꾼 방향은 벽 반대쪽으로 넘어갈 수 있다(UE).
    const auto state = world.GetActorState(actor);
    const bool playing = state && state.Value() == ActorState::Playing;
    const usize sidewaysTries = x == 0.0 && y == 0.0 ? 0 : (playing ? 1 : SidewaysCount);

    Vec3d tries[1 + 2 * SidewaysCount];
    usize count = 0;
    if (up.z != 0.0) {
        tries[count++] = up;
    }

    for (usize index = 0; index < sidewaysTries; ++index) {
        tries[count++] = sideways[index];
    }

    for (usize index = 0; up.z != 0.0 && index < sidewaysTries; ++index) {
        tries[count++] = sideways[index] + up;
    }

    for (usize index = 0; index < count; ++index) {
        const Vec3d candidate = location + tries[index];
        const auto still = tester.Blocks(candidate, nullptr);
        if (!still) {
            return Found::Failure(still.Error());
        }

        if (!still.Value()) {
            return Found::Success(candidate);
        }
    }

    return Found::Success(Optional<Vec3d>{});
}

} // namespace rocks
