#include <MeshTools/Collision/CollisionEditing.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/ShapeBounds.h>

namespace rocks {

namespace collision_editing_file {

namespace {

// 자세가 같다고 보는 차이다(UE FTransform::Equals의 UE_KINDA_SMALL_NUMBER).
constexpr double ShapePoseTolerance = 1.0e-4;
// convex 배율의 절댓값 하한이다. 0은 충돌 자료 규칙이 거부한다.
constexpr double MinConvexScale = 1.0e-4;
// 배율을 여러 번 더해 0에 닿았을 때 남는 반올림 오차의 한계다.
constexpr double ConvexScaleRounding = 1.0e-12;
constexpr double MinRotationLength = 1.0e-8;
// 각도와 quaternion을 오간 반올림만 있는 차이다.
constexpr double KeptRotationTolerance = 1.0e-12;

// collision에서 kind의 배열을 visitor에 준다. 그런 종류가 없으면 거짓이다.
template <typename Collision, typename Visitor>
bool WithShapeArray(Collision& collision, SimpleCollisionShapeKind kind,
                    const Visitor& visitor) noexcept {
    switch (kind) {
    case SimpleCollisionShapeKind::Sphere:
        visitor(collision.spheres);
        return true;
    case SimpleCollisionShapeKind::Box:
        visitor(collision.boxes);
        return true;
    case SimpleCollisionShapeKind::Capsule:
        visitor(collision.capsules);
        return true;
    case SimpleCollisionShapeKind::TaperedCapsule:
        visitor(collision.taperedCapsules);
        return true;
    case SimpleCollisionShapeKind::Cylinder:
        visitor(collision.cylinders);
        return true;
    case SimpleCollisionShapeKind::Convex:
        visitor(collision.convexes);
        return true;
    case SimpleCollisionShapeKind::None:
        break;
    }

    return false;
}

// shape가 가리키는 형상을 visitor에 준다. 없으면 거짓이다.
template <typename Collision, typename Visitor>
bool WithShape(Collision& collision, const CollisionShapeRef& shape,
               const Visitor& visitor) noexcept {
    bool found = false;
    WithShapeArray(collision, shape.kind, [&](auto& shapes) noexcept {
        if (shape.index < shapes.Size()) {
            found = true;
            visitor(shapes[shape.index]);
        }
    });
    return found;
}

template <typename Shape>
Transform PoseOf(const Shape& shape) noexcept {
    return Transform(shape.rotation.ToQuaternion(), shape.center, Vec3d::One());
}

Transform PoseOf(const CollisionSphere& shape) noexcept {
    return Transform(Quatd(), shape.center, Vec3d::One());
}

Transform PoseOf(const CollisionConvex& shape) noexcept {
    return shape.transform;
}

// 같은 회전인지다(부호가 반대인 quaternion도 같은 회전이다).
bool SameRotation(const Quatd& a, const Quatd& b, double tolerance) noexcept {
    const auto matches = [&](double sign) noexcept {
        return math::Abs(a.x - sign * b.x) <= tolerance &&
               math::Abs(a.y - sign * b.y) <= tolerance &&
               math::Abs(a.z - sign * b.z) <= tolerance && math::Abs(a.w - sign * b.w) <= tolerance;
    };
    return matches(1.0) || matches(-1.0);
}

template <typename Shape>
void SetPose(Shape& shape, const Transform& pose) noexcept {
    shape.center = pose.translation;
    // 옮기기만 할 때 각도 값이 다른 표현으로 바뀌지 않게, 회전이 바뀌었을 때만 쓴다.
    if (SameRotation(shape.rotation.ToQuaternion(), pose.rotation, KeptRotationTolerance)) {
        return;
    }

    if (auto rotation = Rotator<double>::TryFromQuaternion(pose.rotation)) {
        shape.rotation = rotation.Value();
    }
}

void SetPose(CollisionSphere& shape, const Transform& pose) noexcept {
    shape.center = pose.translation;
}

// 부호를 지켜 0에서 떼어 놓는다. 0에 닿으면(반올림 오차 안) 바꾸기 전 부호를 쓴다. 바꾸지 않은
// 성분은 그대로다.
double KeepConvexScale(double before, double after) noexcept {
    if (after == before || math::Abs(after) >= MinConvexScale) {
        return after;
    }

    const double sign = math::Abs(after) > ConvexScaleRounding ? after : before;
    return sign < 0.0 ? -MinConvexScale : MinConvexScale;
}

Vec3d KeepConvexScale(const Vec3d& before, const Vec3d& after) noexcept {
    return Vec3d(KeepConvexScale(before.x, after.x), KeepConvexScale(before.y, after.y),
                 KeepConvexScale(before.z, after.z));
}

void SetPose(CollisionConvex& shape, const Transform& pose) noexcept {
    const Vec3d scale = KeepConvexScale(shape.transform.scale, pose.scale);
    shape.transform = pose;
    shape.transform.scale = scale;
}

// 절댓값이 큰 쪽이다(같으면 a).
double LargerMagnitude(double a, double b) noexcept {
    return math::Abs(b) > math::Abs(a) ? b : a;
}

// value를 delta만큼 키운다(하한 minimum).
float Grow(float value, double delta, float minimum) noexcept {
    return math::Max(static_cast<float>(static_cast<double>(value) + delta), minimum);
}

void Resize(CollisionSphere& shape, const Vec3d& delta) noexcept {
    const double grow = LargerMagnitude(LargerMagnitude(delta.x, delta.y), delta.z);
    shape.radius = Grow(shape.radius, grow, CollisionShapeMinSize);
}

void Resize(CollisionBox& shape, const Vec3d& delta) noexcept {
    // 변은 전체 길이라 양쪽으로 자란다.
    shape.size = ComponentMax(shape.size + delta * 2.0,
                              Vec3d::Splat(static_cast<double>(CollisionShapeMinSize)));
}

void Resize(CollisionCapsule& shape, const Vec3d& delta) noexcept {
    const float radius =
        Grow(shape.radius, LargerMagnitude(delta.x, delta.y), CollisionShapeMinSize);
    const double kept = static_cast<double>(shape.radius) - static_cast<double>(radius);
    shape.length = Grow(shape.length, delta.z + kept, 0.0f);
    shape.radius = radius;
}

void Resize(CollisionTaperedCapsule& shape, const Vec3d& delta) noexcept {
    const float radius0 = Grow(shape.radius0, delta.x, CollisionShapeMinSize);
    const float radius1 = Grow(shape.radius1, delta.y, CollisionShapeMinSize);
    const double kept = (static_cast<double>(shape.radius0) - static_cast<double>(radius0) +
                         static_cast<double>(shape.radius1) - static_cast<double>(radius1)) *
                        0.5;
    shape.length = Grow(shape.length, delta.z + kept, 0.0f);
    shape.radius0 = radius0;
    shape.radius1 = radius1;
}

void Resize(CollisionCylinder& shape, const Vec3d& delta) noexcept {
    shape.radius = Grow(shape.radius, LargerMagnitude(delta.x, delta.y), CollisionShapeMinSize);
    shape.length = Grow(shape.length, delta.z, CollisionShapeMinSize);
}

bool HasFiniteSize(const CollisionSphere& shape) noexcept {
    return math::IsFinite(shape.radius);
}

bool HasFiniteSize(const CollisionBox& shape) noexcept {
    return shape.size.IsFinite();
}

bool HasFiniteSize(const CollisionTaperedCapsule& shape) noexcept {
    return math::IsFinite(shape.radius0) && math::IsFinite(shape.radius1) &&
           math::IsFinite(shape.length);
}

template <typename Shape>
bool HasFiniteSize(const Shape& shape) noexcept {
    return math::IsFinite(shape.radius) && math::IsFinite(shape.length);
}

// shape의 크기를 delta(cm)만큼 바꾼다. convex는 따로 한다.
template <typename Shape>
bool TryResize(Shape& shape, const Vec3d& delta) noexcept {
    Shape resized = shape;
    Resize(resized, delta);
    if (!HasFiniteSize(resized)) {
        return false;
    }

    shape = resized;
    return true;
}

bool SamePose(const Transform& a, const Transform& b) noexcept {
    return a.translation.Equals(b.translation, ShapePoseTolerance) &&
           a.scale.Equals(b.scale, ShapePoseTolerance) &&
           SameRotation(a.rotation, b.rotation, ShapePoseTolerance);
}

Box<double> BallBounds(const Vec3d& center, float radius) noexcept {
    const Vec3d reach = Vec3d::Splat(static_cast<double>(radius));
    return Box<double>(center - reach, center + reach);
}

Box<double> UnionBounds(const Box<double>& a, const Box<double>& b) noexcept {
    return Box<double>(ComponentMin(a.min, b.min), ComponentMax(a.max, b.max));
}

// 지역 +Z 축을 따라 길이의 절반이다.
template <typename Shape>
Vec3d HalfAxis(const Shape& shape) noexcept {
    return shape.rotation.RotateVector(Vec3d(0.0, 0.0, static_cast<double>(shape.length) * 0.5));
}

Optional<Box<double>> BoundsOf(const CollisionSphere& shape, Span<const Vec3d>) noexcept {
    return BallBounds(shape.center, shape.radius);
}

Optional<Box<double>> BoundsOf(const CollisionBox& shape, Span<const Vec3d>) noexcept {
    const Quatd rotation = shape.rotation.ToQuaternion();
    const Vec3d half = shape.size * 0.5;
    const Vec3d reach = rotation.RotateVector(Vec3d(half.x, 0.0, 0.0)).GetAbs() +
                        rotation.RotateVector(Vec3d(0.0, half.y, 0.0)).GetAbs() +
                        rotation.RotateVector(Vec3d(0.0, 0.0, half.z)).GetAbs();
    return Box<double>(shape.center - reach, shape.center + reach);
}

Optional<Box<double>> BoundsOf(const CollisionCapsule& shape, Span<const Vec3d>) noexcept {
    const Vec3d axis = HalfAxis(shape);
    return UnionBounds(BallBounds(shape.center + axis, shape.radius),
                       BallBounds(shape.center - axis, shape.radius));
}

Optional<Box<double>> BoundsOf(const CollisionTaperedCapsule& shape, Span<const Vec3d>) noexcept {
    // radius0이 +Z 끝이다(UE FKTaperedCapsuleElem).
    const Vec3d axis = HalfAxis(shape);
    return UnionBounds(BallBounds(shape.center + axis, shape.radius0),
                       BallBounds(shape.center - axis, shape.radius1));
}

Optional<Box<double>> BoundsOf(const CollisionCylinder& shape, Span<const Vec3d>) noexcept {
    const Vec3d axis = HalfAxis(shape);
    auto bounds = TryBounds(Cylinder<double>{shape.center - axis, shape.center + axis,
                                             static_cast<double>(shape.radius)});
    return bounds ? Optional<Box<double>>(bounds.Value()) : Optional<Box<double>>();
}

Optional<Box<double>> BoundsOf(const CollisionConvex& shape, Span<const Vec3d> vertices) noexcept {
    if (vertices.IsEmpty()) {
        return Optional<Box<double>>();
    }

    Box<double> bounds = Box<double>::Empty();
    for (const Vec3d& vertex : vertices) {
        const Vec3d point = shape.transform.TransformPoint(vertex);
        bounds.min = ComponentMin(bounds.min, point);
        bounds.max = ComponentMax(bounds.max, point);
    }

    return bounds;
}

constexpr SimpleCollisionShapeKind EditableShapeKinds[] = {
    SimpleCollisionShapeKind::Sphere,   SimpleCollisionShapeKind::Box,
    SimpleCollisionShapeKind::Capsule,  SimpleCollisionShapeKind::TaperedCapsule,
    SimpleCollisionShapeKind::Cylinder, SimpleCollisionShapeKind::Convex};

bool ContainsShape(Span<const CollisionShapeRef> shapes, const CollisionShapeRef& shape) noexcept {
    for (const CollisionShapeRef& entry : shapes) {
        if (entry == shape) {
            return true;
        }
    }

    return false;
}

// 꼭짓점 번호의 비트 0·1·2가 X·Y·Z의 + 쪽이다. 앞면이 바깥이다.
constexpr uint32 BoxHullTriangles[] = {1, 7, 3, 1, 5, 7, 0, 2, 6, 0, 6, 4, 2, 3, 7, 2, 7, 6,
                                       0, 5, 1, 0, 4, 5, 4, 7, 5, 4, 6, 7, 0, 1, 3, 0, 3, 2};
constexpr uint32 BoxHullVertices = 8;

} // namespace

} // namespace collision_editing_file

using namespace collision_editing_file;

bool HasCollisionShape(const SimpleCollision& collision, const CollisionShapeRef& shape) noexcept {
    return WithShape(collision, shape, [](const auto&) noexcept {});
}

Optional<Transform> CollisionShapeTransform(const SimpleCollision& collision,
                                            const CollisionShapeRef& shape) noexcept {
    Optional<Transform> pose;
    WithShape(collision, shape, [&](const auto& value) noexcept { pose = PoseOf(value); });
    return pose;
}

bool SetCollisionShapeTransform(SimpleCollision& collision, const CollisionShapeRef& shape,
                                const Transform& transform) noexcept {
    const Quatd& q = transform.rotation;
    const double length = math::Sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!transform.translation.IsFinite() || !transform.scale.IsFinite() ||
        !math::IsFinite(length) || length < MinRotationLength) {
        return false;
    }

    Transform pose = transform;
    pose.rotation = Quatd(q.x / length, q.y / length, q.z / length, q.w / length);
    return WithShape(collision, shape, [&](auto& value) noexcept { SetPose(value, pose); });
}

bool ScaleCollisionShape(SimpleCollision& collision, const CollisionShapeRef& shape,
                         const Vec3d& scaleDelta, double meshRadius) noexcept {
    if (!scaleDelta.IsFinite()) {
        return false;
    }

    if (shape.kind == SimpleCollisionShapeKind::Convex) {
        if (shape.index >= collision.convexes.Size()) {
            return false;
        }

        Vec3d& scale = collision.convexes[shape.index].transform.scale;
        const Vec3d scaled = scale + scaleDelta;
        if (!scaled.IsFinite()) {
            return false;
        }

        scale = KeepConvexScale(scale, scaled);
        return true;
    }

    const Vec3d delta = scaleDelta * meshRadius;
    bool resized = false;
    WithShape(collision, shape, [&](auto& value) noexcept {
        if constexpr (!IsSameV<RemoveCvRefT<decltype(value)>, CollisionConvex>) {
            resized = delta.IsFinite() && TryResize(value, delta);
        }
    });
    return resized;
}

bool RestoreCollisionShape(SimpleCollision& collision, const SimpleCollision& saved,
                           const CollisionShapeRef& shape) noexcept {
    if (!HasCollisionShape(collision, shape) || !HasCollisionShape(saved, shape)) {
        return false;
    }

    switch (shape.kind) {
    case SimpleCollisionShapeKind::Sphere:
        collision.spheres[shape.index] = saved.spheres[shape.index];
        break;
    case SimpleCollisionShapeKind::Box:
        collision.boxes[shape.index] = saved.boxes[shape.index];
        break;
    case SimpleCollisionShapeKind::Capsule:
        collision.capsules[shape.index] = saved.capsules[shape.index];
        break;
    case SimpleCollisionShapeKind::TaperedCapsule:
        collision.taperedCapsules[shape.index] = saved.taperedCapsules[shape.index];
        break;
    case SimpleCollisionShapeKind::Cylinder:
        collision.cylinders[shape.index] = saved.cylinders[shape.index];
        break;
    case SimpleCollisionShapeKind::Convex:
        collision.convexes[shape.index] = saved.convexes[shape.index];
        break;
    case SimpleCollisionShapeKind::None:
        return false;
    }

    return true;
}

Result<void> CopySimpleCollision(const SimpleCollision& collision, SimpleCollision& out) noexcept {
    out = SimpleCollision(out.boxes.GetAllocator());
    Result<void> copied = out.spheres.TryAppend(collision.spheres.View());
    if (copied) {
        copied = out.boxes.TryAppend(collision.boxes.View());
    }

    if (copied) {
        copied = out.capsules.TryAppend(collision.capsules.View());
    }

    if (copied) {
        copied = out.taperedCapsules.TryAppend(collision.taperedCapsules.View());
    }

    if (copied) {
        copied = out.cylinders.TryAppend(collision.cylinders.View());
    }

    if (copied) {
        copied = out.convexes.TryAppend(collision.convexes.View());
    }

    if (!copied) {
        out = SimpleCollision(out.boxes.GetAllocator());
    }

    return copied;
}

bool OverlapsCollisionShape(const SimpleCollision& collision,
                            const CollisionShapeRef& shape) noexcept {
    bool overlaps = false;
    WithShapeArray(collision, shape.kind, [&](const auto& shapes) noexcept {
        if (shape.index >= shapes.Size()) {
            return;
        }

        const Transform pose = PoseOf(shapes[shape.index]);
        for (usize index = 0; index < shapes.Size() && !overlaps; ++index) {
            overlaps = index != shape.index && SamePose(pose, PoseOf(shapes[index]));
        }
    });
    return overlaps;
}

bool SeparateCollisionShape(SimpleCollision& collision, const CollisionShapeRef& shape,
                            const Vec3d& step) noexcept {
    if (!HasCollisionShape(collision, shape)) {
        return false;
    }

    // 다른 형상 하나마다 많아야 한 번 겹치므로 형상 수만큼이면 끝난다. 좌표가 아주 커서 step이
    // 반올림으로 사라져도 멈춘다.
    for (usize moves = collision.ElementCount();
         moves > 0 && OverlapsCollisionShape(collision, shape); --moves) {
        Transform pose = CollisionShapeTransform(collision, shape).Value();
        pose.translation += step;
        if (!SetCollisionShapeTransform(collision, shape, pose)) {
            return false;
        }
    }

    return !OverlapsCollisionShape(collision, shape);
}

Optional<Box<double>> CollisionShapeBounds(const SimpleCollision& collision,
                                           const CollisionShapeRef& shape,
                                           Span<const Vec3d> convexVertices) noexcept {
    Optional<Box<double>> bounds;
    WithShape(collision, shape,
              [&](const auto& value) noexcept { bounds = BoundsOf(value, convexVertices); });
    return bounds;
}

usize DeleteCollisionShapes(SimpleCollision& collision,
                            Span<const CollisionShapeRef> shapes) noexcept {
    usize deleted = 0;
    for (const SimpleCollisionShapeKind kind : EditableShapeKinds) {
        WithShapeArray(collision, kind, [&](auto& values) noexcept {
            for (usize index = values.Size(); index-- > 0;) {
                if (ContainsShape(shapes, {.kind = kind, .index = static_cast<uint32>(index)})) {
                    (void)values.TryRemoveAt(index);
                    ++deleted;
                }
            }
        });
    }

    return deleted;
}

Result<void> DuplicateCollisionShapes(SimpleCollision& collision, Span<CollisionShapeRef> shapes,
                                      const Vec3d& offset) noexcept {
    if (!offset.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const CollisionShapeRef& shape : shapes) {
        if (!HasCollisionShape(collision, shape)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (collision.ElementCount() + shapes.Size() > CollisionMaxElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 자리를 모두 잡은 뒤에 더해, 실패하면 아무것도 바뀌지 않게 한다.
    for (const SimpleCollisionShapeKind kind : EditableShapeKinds) {
        usize count = 0;
        for (const CollisionShapeRef& shape : shapes) {
            count += shape.kind == kind ? 1 : 0;
        }

        Result<void> reserved = Result<void>::Success();
        WithShapeArray(collision, kind, [&](auto& values) noexcept {
            reserved = values.TryReserve(values.Size() + count);
        });
        if (!reserved) {
            return reserved;
        }
    }

    for (CollisionShapeRef& shape : shapes) {
        WithShapeArray(collision, shape.kind, [&](auto& values) noexcept {
            const auto copy = values[shape.index];
            shape.index = static_cast<uint32>(values.Size());
            (void)values.TryPushBack(copy);
        });
        Transform pose = CollisionShapeTransform(collision, shape).Value();
        pose.translation += offset;
        (void)SetCollisionShapeTransform(collision, shape, pose);
    }

    return Result<void>::Success();
}

Result<void> MakeBoxConvex(const CollisionBox& box, ConvexGeometry& geometry,
                           CollisionConvex& convex) noexcept {
    geometry.vertices.Clear();
    geometry.indices.Clear();
    if (auto reserved = geometry.vertices.TryReserve(BoxHullVertices); !reserved) {
        return reserved;
    }

    if (auto appended = geometry.indices.TryAppend(Span<const uint32>(BoxHullTriangles));
        !appended) {
        return appended;
    }

    const Vec3d half = box.size * 0.5;
    for (uint32 corner = 0; corner < BoxHullVertices; ++corner) {
        (void)geometry.vertices.TryPushBack(Vec3d((corner & 1u) != 0 ? half.x : -half.x,
                                                  (corner & 2u) != 0 ? half.y : -half.y,
                                                  (corner & 4u) != 0 ? half.z : -half.z));
    }

    convex.name = box.name;
    convex.contributeToMass = box.contributeToMass;
    convex.collisionEnabled = box.collisionEnabled;
    convex.restOffset = box.restOffset;
    convex.transform = PoseOf(box);
    return Result<void>::Success();
}

} // namespace rocks
