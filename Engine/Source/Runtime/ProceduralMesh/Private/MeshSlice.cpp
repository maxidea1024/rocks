// 메시 하나(구간 여럿과 볼록체 여럿)를 자르는 계산이다(Docs/Design/DynamicMesh 4.5절).
#include "MeshSlice.h"

#include "MeshInputChecks.h"
#include "ProceduralSectionCopy.h"
#include "SolidShapeChecks.h"

#include <Core/Move.h>
#include <ProceduralMesh/ConvexSlice.h>
#include <ProceduralMesh/SectionSlice.h>
#include <ProceduralMesh/SectionSliceEdge.h>
#include <ProceduralMesh/SliceCap.h>

namespace rocks::detail {
namespace {

// 점들이 평면의 어느 쪽에 있는지다. 앞쪽은 거리가 0보다 큰 곳이다(SliceSection과 같다).
enum class PlaneSide : uint8 {
    Front,
    Back,
    Both
};

// 평면에서 이만큼(cm) 안에 있는 점은 평면에 닿은 것으로 본다.
constexpr double TouchTolerance = 0.0001;

template <class T, class Position>
PlaneSide SideOf(Span<const T> values, const Plane<double>& plane, Position&& position) noexcept {
    bool front = false;
    bool back = false;
    for (const T& value : values) {
        const bool ahead = plane.SignedDistance(Vec3d(position(value))) > 0.0;
        front = front || ahead;
        back = back || !ahead;
        if (front && back) {
            return PlaneSide::Both;
        }
    }

    return front ? PlaneSide::Front : PlaneSide::Back;
}

bool IsSliceable(const ProceduralMeshSection& section) noexcept {
    if (section.vertices.IsEmpty() || section.indices.IsEmpty() ||
        !AreTriangleIndices(section.indices.View(), section.vertices.Size())) {
        return false;
    }

    for (const ProceduralMeshVertex& vertex : section.vertices) {
        if (!vertex.position.IsFinite()) {
            return false;
        }
    }

    return true;
}

Result<void> AddPoints(Span<const Vec3> points, Array<ProceduralCollisionConvex>& out) noexcept {
    ProceduralCollisionConvex convex(out.GetAllocator());
    if (auto appended = convex.points.TryAppend(points); !appended) {
        return appended;
    }
    return out.TryPushBack(Move(convex));
}

// 자르는 동안 모으는 값이다.
class MeshSlicer {
public:
    MeshSlicer(const MeshSliceInput& input, MeshSlicePlan& plan) noexcept
        : input_(input), plan_(plan), allocator_(plan.keptSections.GetAllocator()),
          edges_(allocator_) {
    }

    Result<void> Run() noexcept {
        if (!input_.plane.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 뒤쪽에 닿기만 한 평면이 닿은 면을 떼어 내지 않게 한다.
        if (!HasAnythingBehind()) {
            return Result<void>::Success();
        }

        for (usize index = 0; index < input_.sections.Size(); ++index) {
            if (auto sliced = AddSection(index); !sliced) {
                return sliced;
            }
        }

        if (auto capped = AddCap(); !capped) {
            return capped;
        }

        for (const ProceduralCollisionConvex& convex : input_.convexes) {
            if (auto sliced = AddConvex(convex.points.View()); !sliced) {
                return sliced;
            }
        }

        return Result<void>::Success();
    }

private:
    bool IsBehind(const Vec3& point) const noexcept {
        return input_.plane.SignedDistance(Vec3d(point)) < -TouchTolerance;
    }

    // 자를 수 있는 구간이나 볼록체에 평면 뒤쪽 점이 있다.
    bool HasAnythingBehind() const noexcept {
        for (const ProceduralMeshSection& section : input_.sections) {
            if (!IsSliceable(section)) {
                continue;
            }
            for (const ProceduralMeshVertex& vertex : section.vertices) {
                if (IsBehind(vertex.position)) {
                    return true;
                }
            }
        }

        for (const ProceduralCollisionConvex& convex : input_.convexes) {
            if (!AreFinite(convex.points.View())) {
                continue;
            }
            for (const Vec3& point : convex.points) {
                if (IsBehind(point)) {
                    return true;
                }
            }
        }

        return false;
    }

    Result<void> AddSection(usize index) noexcept {
        const ProceduralMeshSection& source = input_.sections[index];
        ProceduralMeshSection kept(allocator_);
        ProceduralMeshSection other(allocator_);
        const PlaneSide side = IsSliceable(source)
                                   ? SideOf(source.vertices.View(), input_.plane,
                                            [](const ProceduralMeshVertex& vertex) noexcept {
                                                return vertex.position;
                                            })
                                   : PlaneSide::Front;
        if (side == PlaneSide::Front) {
            if (auto copied = CopyMeshSection(source, kept); !copied) {
                return copied;
            }
        } else if (side == PlaneSide::Back) {
            plan_.changed = true;
            if (input_.otherHalf) {
                if (auto copied = CopyMeshSection(source, other); !copied) {
                    return copied;
                }
            }
        } else {
            plan_.changed = true;
            cutCollision_ = cutCollision_ || source.collisionEnabled;
            if (auto sliced = SliceSection(source, input_.plane, kept,
                                           input_.otherHalf ? &other : nullptr, edges_);
                !sliced) {
                return sliced;
            }
        }

        if (auto added = plan_.keptSections.TryPushBack(Move(kept)); !added) {
            return added;
        }
        // 평면이 꼭짓점만 스치면 넓이가 없는 삼각형만 나온다. 조각으로 치지 않는다.
        const bool sliver = side == PlaneSide::Both && !HasSurface(other);
        return other.indices.IsEmpty() || sliver ? Result<void>::Success()
                                                 : AddOther(Move(other), static_cast<int32>(index));
    }

    Result<void> AddOther(ProceduralMeshSection&& section, int32 slot) noexcept {
        if (auto added = plan_.otherSlots.TryPushBack(slot); !added) {
            return added;
        }
        return plan_.otherSections.TryPushBack(Move(section));
    }

    Result<void> AddCap() noexcept {
        if (input_.cap == ProceduralMeshCapOption::NoCap || edges_.IsEmpty()) {
            return Result<void>::Success();
        }

        const bool separate = input_.cap == ProceduralMeshCapOption::CreateNewSection;
        ProceduralMeshSection added(allocator_);
        added.collisionEnabled = cutCollision_;
        ProceduralMeshSection& kept = separate ? added : plan_.keptSections.Last();
        const usize firstVertex = kept.vertices.Size();
        const usize firstIndex = kept.indices.Size();
        if (auto made = AppendSliceCap(edges_.View(), input_.plane, kept, plan_.cap); !made) {
            return made;
        }
        if (kept.indices.Size() == firstIndex) {
            return Result<void>::Success();
        }
        if (auto made = AddOtherCap(kept, firstVertex, firstIndex, separate); !made) {
            return made;
        }
        if (!separate) {
            return Result<void>::Success();
        }

        plan_.addedCapSection = true;
        return plan_.keptSections.TryPushBack(Move(added));
    }

    Result<void> AddOtherCap(const ProceduralMeshSection& kept, usize firstVertex, usize firstIndex,
                             bool separate) noexcept {
        if (!input_.otherHalf) {
            return Result<void>::Success();
        }
        // 자른 자리가 평면에 거의 닿으면 빠지는 조각에 삼각형이 하나도 없을 수 있다.
        if (!separate && !plan_.otherSections.IsEmpty()) {
            return AppendFlippedCap(kept, firstVertex, firstIndex, plan_.otherSections.Last());
        }

        ProceduralMeshSection section(allocator_);
        section.collisionEnabled = kept.collisionEnabled;
        section.visible = kept.visible;
        if (auto made = AppendFlippedCap(kept, firstVertex, firstIndex, section); !made) {
            return made;
        }

        const auto lastSlot = static_cast<int32>(input_.sections.Size()) - 1;
        return AddOther(Move(section), separate ? MeshSlicePlan::CapSlot : lastSlot);
    }

    Result<void> AddConvex(Span<const Vec3> points) noexcept {
        const PlaneSide side =
            points.IsEmpty() || !AreFinite(points)
                ? PlaneSide::Front
                : SideOf(points, input_.plane, [](const Vec3& point) noexcept { return point; });
        if (side == PlaneSide::Front) {
            return AddPoints(points, plan_.keptConvexes);
        }

        plan_.changed = true;
        if (side == PlaneSide::Back) {
            return input_.otherHalf ? AddPoints(points, plan_.otherConvexes)
                                    : Result<void>::Success();
        }
        if (auto sliced = AddConvexPiece(points, input_.plane, plan_.keptConvexes); !sliced) {
            return sliced;
        }
        return input_.otherHalf
                   ? AddConvexPiece(points, input_.plane.Flipped(), plan_.otherConvexes)
                   : Result<void>::Success();
    }

    Result<void> AddConvexPiece(Span<const Vec3> points, const Plane<double>& plane,
                                Array<ProceduralCollisionConvex>& out) noexcept {
        ProceduralCollisionConvex piece(allocator_);
        if (auto sliced = SliceConvexPoints(points, plane, piece.points); !sliced) {
            return sliced;
        }
        // 평면이 면을 스치면 두께가 없는 조각이 나온다. 부딪칠 것이 없으므로 버린다.
        return IsSolidConvex(piece.points.View()) ? out.TryPushBack(Move(piece))
                                                  : Result<void>::Success();
    }

    const MeshSliceInput& input_;
    MeshSlicePlan& plan_;
    Allocator& allocator_;
    Array<SectionSliceEdge> edges_;
    // 잘린 구간 가운데 충돌을 켠 것이 있다. 새로 만드는 자른 면도 충돌한다.
    bool cutCollision_ = false;
};

} // namespace

Result<void> PlanMeshSlice(const MeshSliceInput& input, MeshSlicePlan& plan) noexcept {
    return MeshSlicer(input, plan).Run();
}

} // namespace rocks::detail
