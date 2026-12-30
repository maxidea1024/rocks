#include <Core/Math/BoxSphereBounds.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

// 인스턴스 정적 메시의 인스턴스 겹침 질의다(Docs/Design/EngineRuntime 43.6절 — UE
// GetInstancesOverlappingSphere·GetInstancesOverlappingBox, ISM.cpp:4683·:4709).
namespace rocks {

namespace {

// UE FSphere::Intersects의 허용 오차다(UE_KINDA_SMALL_NUMBER — Sphere.h:186–189).
constexpr double InstanceSphereTolerance = 1.0e-4;

// UE FMatrix::GetMaximumAxisScale: 행 0–2 길이의 최댓값이다.
double MaximumAxisScale(const Mat4d& matrix) noexcept {
    double largest = 0.0;
    for (int axis = 0; axis < 3; ++axis) {
        const double squared = matrix.GetScaledAxis(axis).LengthSquared();
        largest = squared > largest ? squared : largest;
    }

    return math::Sqrt(largest);
}

// UE FTransform::GetMaximumAxisScale: scale 성분 절댓값의 최댓값이다.
double MaximumAxisScale(const Vec3d& scale) noexcept {
    return math::Max(math::Max(math::Abs(scale.x), math::Abs(scale.y)), math::Abs(scale.z));
}

// UE FBox::TransformBy(FMatrix): 상자를 옮겨 감싸는 상자다(중심·extent 식).
Box<double> TransformBox(const Box<double>& box, const Mat4d& matrix) noexcept {
    ComponentBounds local;
    local.origin = (box.min + box.max) * 0.5;
    local.boxExtent = (box.max - box.min) * 0.5;
    const ComponentBounds moved =
        TransformBoxSphereBounds(local, matrix, BoundsSphereRule::BoxExtent);
    return Box<double>(moved.origin - moved.boxExtent, moved.origin + moved.boxExtent);
}

// UE FBox::Intersect: 경계를 포함한다.
bool BoxesIntersect(const Box<double>& a, const Box<double>& b) noexcept {
    return !(a.min.x > b.max.x || b.min.x > a.max.x || a.min.y > b.max.y || b.min.y > a.max.y ||
             a.min.z > b.max.z || b.min.z > a.max.z);
}

} // namespace

Result<void> InstancedStaticMeshComponent::GetInstancesOverlappingSphere(
    const Vec3d& center, double radius, Array<int32>& out, bool sphereInWorldSpace) const noexcept {
    if (!center.IsFinite() || !math::IsFinite(radius) || radius < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.Clear();
    if (!HasLoadedMeshInfo()) {
        return Result<void>::Success();
    }

    Vec3d queryCenter = center;
    double queryRadius = radius;
    if (sphereInWorldSpace) {
        // UE Sphere.TransformBy(GetComponentTransform().Inverse()) — Sphere.h:314–321.
        const Transform3d inverse = ComponentToWorld().InverseDiscardShear();
        queryCenter = inverse.TransformPoint(center);
        queryRadius = radius * MaximumAxisScale(inverse.scale);
    }

    const ComponentBounds& mesh = LoadedMeshInfo().bounds;
    for (usize index = 0; index < perInstanceSmData_.Size(); ++index) {
        // UE StaticMeshSphere.TransformBy(InstanceMatrix) — Sphere.h:296–310.
        const Mat4d matrix = perInstanceSmData_[index].transform.ToMatrix();
        const Vec3d instanceCenter = matrix.TransformPoint(mesh.origin);
        const double instanceRadius = mesh.sphereRadius * MaximumAxisScale(matrix);
        const double reach = math::Max(0.0, queryRadius + instanceRadius + InstanceSphereTolerance);
        if ((instanceCenter - queryCenter).LengthSquared() <= reach * reach) {
            if (auto pushed = out.TryPushBack(static_cast<int32>(index)); !pushed) {
                out.Clear();
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void>
InstancedStaticMeshComponent::GetInstancesOverlappingBox(const Box<double>& box, Array<int32>& out,
                                                         bool boxInWorldSpace) const noexcept {
    if (!box.min.IsFinite() || !box.max.IsFinite() || box.min.x > box.max.x ||
        box.min.y > box.max.y || box.min.z > box.max.z) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.Clear();
    if (!HasLoadedMeshInfo()) {
        return Result<void>::Success();
    }

    // UE Box.TransformBy(GetComponentTransform().Inverse()) = 역변환 ToMatrixWithScale 판.
    const Box<double> query =
        boxInWorldSpace ? TransformBox(box, ComponentToWorld().InverseDiscardShear().ToMatrix())
                        : box;
    const ComponentBounds& mesh = LoadedMeshInfo().bounds;
    const Box<double> meshBox(mesh.origin - mesh.boxExtent, mesh.origin + mesh.boxExtent);
    for (usize index = 0; index < perInstanceSmData_.Size(); ++index) {
        const Box<double> instance =
            TransformBox(meshBox, perInstanceSmData_[index].transform.ToMatrix());
        if (BoxesIntersect(query, instance)) {
            if (auto pushed = out.TryPushBack(static_cast<int32>(index)); !pushed) {
                out.Clear();
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
