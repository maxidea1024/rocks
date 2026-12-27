// 절차 메시 컴포넌트를 둘로 나누기다(Docs/Design/DynamicMesh 4.5절). 계산은 MeshSlice.cpp에 있다.
#include "MeshSlice.h"
#include "ProceduralMeshCopy.h"
#include "ProceduralMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Object/SoftObjectRef.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <ProceduralMesh/ProceduralMeshSlicing.h>
#include <World/World.h>

namespace rocks {
namespace {

using detail::MeshSliceInput;
using detail::MeshSlicePlan;

// 새 컴포넌트에 옮길 값이다. 원본을 빌린 동안 모은다.
struct SliceTransfer {
    explicit SliceTransfer(Allocator& allocator) noexcept
        : collision(allocator), materials(allocator) {
    }

    ObjectHandle actor;
    Transform transform;
    detail::CollisionCopy collision;
    // MeshSlicePlan::otherSections와 길이가 같다.
    Array<SoftObjectRef<MaterialBase>> materials;
    bool complexAsSimple = true;
    bool asyncCooking = false;
    // 계산할 때 원본의 내용 번호다.
    uint64 revision = 0;
};

// 월드 평면을 mesh의 공간으로 옮긴다. 행 벡터 p의 월드 자리는 p·M이므로 평면의 식에 그대로 넣으면
// 축마다의 내적이 지역 법선이다. 0이거나 어긋난 축척에서도 맞다.
Result<Plane<double>> LocalPlane(const ProceduralMeshComponent& mesh, const Vec3d& position,
                                 const Vec3d& normal) noexcept {
    auto world = Plane<double>::TryFromPointNormal(position, normal);
    if (!world) {
        return world;
    }

    const Mat4d matrix = mesh.WorldMatrix();
    const Vec3d& unit = world.Value().normal;
    const auto along = [&](usize row) noexcept {
        return Dot(Vec3d(matrix.At(row, 0), matrix.At(row, 1), matrix.At(row, 2)), unit);
    };
    return Plane<double>::TryMake(Vec3d(along(0), along(1), along(2)),
                                  world.Value().distance - along(3));
}

Result<void> CopyMaterial(const SoftObjectRef<MaterialBase>* material,
                          Array<SoftObjectRef<MaterialBase>>& out) noexcept {
    SoftObjectRef<MaterialBase> copy(out.GetAllocator());
    if (material != nullptr) {
        if (auto copied = copy.TryAssign(*material); !copied) {
            return copied;
        }
    }
    return out.TryPushBack(Move(copy));
}

Result<void> CollectTransfer(const ProceduralMeshComponent& mesh, const MeshSlicePlan& plan,
                             const SoftObjectRef<MaterialBase>* capMaterial,
                             SliceTransfer& out) noexcept {
    auto transform = mesh.TryWorldTransform();
    if (!transform) {
        return Result<void>::Failure(transform.Error());
    }
    if (auto copied = out.collision.Read(mesh); !copied) {
        return copied;
    }

    out.actor = mesh.GetOwner();
    out.transform = transform.Value();
    out.complexAsSimple = mesh.UsesComplexAsSimpleCollision();
    out.asyncCooking = mesh.UsesAsyncCooking();
    for (const int32 slot : plan.otherSlots) {
        const SoftObjectRef<MaterialBase>* material =
            slot == MeshSlicePlan::CapSlot ? capMaterial : mesh.OverrideMaterial(slot);
        if (auto copied = CopyMaterial(material, out.materials); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

// 조각의 충돌은 비동기를 켠 메시도 바로 만든다. 한쪽을 기다리는 동안 자르기 전 형상이 남으면 두
// 조각이 겹쳐 서로 튕긴다(DMD25).
Result<void> ReplaceAtOnce(ProceduralMeshComponent& mesh, Array<ProceduralMeshSection>&& sections,
                           Array<ProceduralCollisionConvex>&& convexes) noexcept {
    auto replaced = mesh.ReplaceContents(Move(sections), Move(convexes));
    if (replaced) {
        mesh.BuildPendingCollision();
    }
    return replaced;
}

Result<void> FillOtherHalf(ProceduralMeshComponent& mesh, const SliceTransfer& transfer,
                           MeshSlicePlan& plan) noexcept {
    if (auto placed = mesh.SetRelativeTransform(transfer.transform); !placed) {
        return placed;
    }
    if (auto copied = transfer.collision.Write(mesh); !copied) {
        return copied;
    }

    mesh.SetUseComplexAsSimpleCollision(transfer.complexAsSimple);
    mesh.SetUseAsyncCooking(transfer.asyncCooking);
    for (usize slot = 0; slot < transfer.materials.Size(); ++slot) {
        if (transfer.materials[slot].IsNull()) {
            continue;
        }
        if (auto set = mesh.SetMaterial(static_cast<int32>(slot), transfer.materials[slot]); !set) {
            return set;
        }
    }

    return ReplaceAtOnce(mesh, Move(plan.otherSections), Move(plan.otherConvexes));
}

// 남는 조각을 원본에 넣는다. 실패하면 자른 면의 슬롯 머티리얼도 되돌린다.
Result<void> FillKeptHalf(ProceduralMeshComponent& mesh,
                          const SoftObjectRef<MaterialBase>* capMaterial, Allocator& allocator,
                          MeshSlicePlan& plan) noexcept {
    if (!plan.addedCapSection) {
        return ReplaceAtOnce(mesh, Move(plan.keptSections), Move(plan.keptConvexes));
    }

    const auto slot = static_cast<int32>(plan.keptSections.Size()) - 1;
    const SoftObjectRef<MaterialBase>* current = mesh.OverrideMaterial(slot);
    SoftObjectRef<MaterialBase> before(allocator);
    SoftObjectRef<MaterialBase> none(allocator);
    if (current != nullptr) {
        if (auto copied = before.TryAssign(*current); !copied) {
            return copied;
        }
    }

    const SoftObjectRef<MaterialBase>& wanted = capMaterial != nullptr ? *capMaterial : none;
    const bool replaced = !wanted.IsNull() || !before.IsNull();
    if (replaced) {
        if (auto set = mesh.SetMaterial(slot, wanted); !set) {
            (void)mesh.SetMaterial(slot, before);
            return set;
        }
    }

    auto filled = ReplaceAtOnce(mesh, Move(plan.keptSections), Move(plan.keptConvexes));
    if (!filled && replaced) {
        (void)mesh.SetMaterial(slot, before);
    }
    return filled;
}

} // namespace

Result<ObjectHandle> SliceProceduralMesh(World& world, ObjectHandle component,
                                         const Vec3d& planePosition, const Vec3d& planeNormal,
                                         const ProceduralMeshSliceOptions& options) noexcept {
    using HandleResult = Result<ObjectHandle>;
    Allocator& allocator = world.Objects().ObjectAllocator();
    MeshSlicePlan plan(allocator);
    SliceTransfer transfer(allocator);
    auto planned = world.With<ProceduralMeshComponent>(
        component, [&](ProceduralMeshComponent& mesh) noexcept -> Result<void> {
            transfer.revision = mesh.ContentRevision();
            auto plane = LocalPlane(mesh, planePosition, planeNormal);
            if (!plane) {
                return Result<void>::Failure(plane.Error());
            }

            MeshSliceInput input;
            input.sections = mesh.MeshSections();
            input.convexes = mesh.CollisionConvexMeshes();
            input.plane = plane.Value();
            input.cap = options.cap;
            input.otherHalf = options.createOtherHalf;
            if (auto sliced = PlanMeshSlice(input, plan); !sliced) {
                return sliced;
            }
            if (plan.otherSections.IsEmpty() && plan.otherConvexes.IsEmpty()) {
                return Result<void>::Success();
            }
            return CollectTransfer(mesh, plan, options.capMaterial, transfer);
        });
    if (!planned) {
        return HandleResult::Failure(planned.Error());
    }
    if (!plan.changed) {
        return HandleResult::Success(ObjectHandle{});
    }
    if (plan.keptSections.Size() > static_cast<usize>(MeshComponent::MaxMaterialSlots)) {
        return HandleResult::Failure(ErrorCode::CapacityExceeded);
    }

    ObjectHandle other;
    if (!transfer.actor.IsNull()) {
        auto added = world.AddComponent<ProceduralMeshComponent>(transfer.actor);
        if (!added) {
            return added;
        }

        other = added.Value();
        auto filled =
            world.With<ProceduralMeshComponent>(other, [&](ProceduralMeshComponent& mesh) noexcept {
                return FillOtherHalf(mesh, transfer, plan);
            });
        if (!filled) {
            (void)world.DestroyComponent(other);
            return HandleResult::Failure(filled.Error());
        }
    }

    auto kept =
        world.With<ProceduralMeshComponent>(component, [&](ProceduralMeshComponent& mesh) noexcept {
            // 새 컴포넌트의 겹침 이벤트를 받은 코드가 원본을 바꿨으면 앞 내용으로 만든 조각을 넣지
            // 않는다.
            return mesh.ContentRevision() == transfer.revision
                       ? FillKeptHalf(mesh, options.capMaterial, allocator, plan)
                       : Result<void>::Failure(ErrorCode::Busy);
        });
    if (!kept) {
        if (!other.IsNull()) {
            (void)world.DestroyComponent(other);
        }
        return HandleResult::Failure(kept.Error());
    }

    if (plan.cap.IsIncomplete()) {
        LogContextScope context("World", world.Name());
        Log::Warning(LogProceduralMesh,
                     "Procedural mesh component #{Slot} was sliced, but its cut is not fully "
                     "capped: {Open} open edge chains and {Failed} polygons were skipped; the mesh "
                     "is not closed",
                     component.slot, plan.cap.openChains, plan.cap.failedPolygons);
    }
    return HandleResult::Success(other);
}

} // namespace rocks
