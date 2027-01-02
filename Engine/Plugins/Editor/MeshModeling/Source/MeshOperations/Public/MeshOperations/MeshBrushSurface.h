#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <MeshOperations/MeshBrushHit.h>
#include <MeshOperations/MeshBrushVertex.h>
#include <MeshOperations/MeshFaceSide.h>
#include <MeshOperations/MeshPickRay.h>

namespace rocks {

class DynamicMesh;

// 붓이 칠할 면이다(Docs/Design/MeshModeling 6.3절 — UE USkinWeightsPaintTool의 octree 둘과
// TMeshLocalParam). 정점의 자리는 메시와 따로 갖는다. 그래서 자세를 입힌 모양 위에서 칠할 수 있다.
//
// 사용 예:
//   MeshBrushSurface surface(allocator);
//   if (auto built = surface.Build(mesh, posedPositions); !built) { return built; }
//   if (const auto hit = surface.Trace(ray.origin, ray.direction); hit.HasValue()) {
//       (void)surface.CollectSurface(*hit, radius, touched);
//   }
//   ...정점 몇 개의 자리가 바뀌었다...
//   surface.Move(moved, posedPositions);
//
// 수명: mesh보다 먼저 부순다. mesh의 이웃이 바뀌면 다시 짓는다. 한 번에 한 스레드만 쓴다.
class ROCKS_MESHOPERATIONS_API MeshBrushSurface {
public:
    explicit MeshBrushSurface(Allocator& allocator) noexcept;

    // positions는 정점 번호로 찾는다. 오류: 길이가 VertexIdLimit이 아니면 InvalidArgument, 할당
    // 실패.
    Result<void> Build(const DynamicMesh& mesh, Span<const Vec3d> positions) noexcept;
    // vertices의 자리를 positions(정점 번호로 찾는다)의 것으로 바꾼다.
    void Move(Span<const uint32> vertices, Span<const Vec3d> positions) noexcept;

    // 광선이 맞힌 가장 가까운 면이다. direction은 0이 아니면 길이는 상관없다.
    Optional<MeshBrushHit> Trace(const Vec3d& origin, const Vec3d& direction,
                                 MeshFaceSide side = MeshFaceSide::Front) const noexcept;
    // ray에 닿았을 수 있는 삼각형을 out에 더한다. 닿지 않은 것도 섞인다. 오류: 할당 실패.
    Result<void> CollectNearRay(const MeshPickRay& ray, Array<uint32>& out) const noexcept;

    // center에서 곧은 거리가 radius보다 가까운 정점을 모은다. 삼각형이 없는 정점은 빠진다.
    // 오류: 할당 실패.
    Result<void> CollectBall(const Vec3d& center, double radius,
                             Array<MeshBrushVertex>& out) noexcept;
    // hit에서 겉을 따라간 거리가 radius보다 가까운 정점을 모은다. 오류: 할당 실패.
    Result<void> CollectSurface(const MeshBrushHit& hit, double radius,
                                Array<MeshBrushVertex>& out) noexcept;

    Span<const Vec3d> Positions() const noexcept {
        return positions_.View();
    }

private:
    struct Node {
        Vec3d min;
        Vec3d max;
        // 잎이면 triangles_의 시작이고, 아니면 첫 자식이다(둘째는 그 다음 칸).
        uint32 first = 0;
        // 잎의 삼각형 수다. 0이면 잎이 아니다.
        uint32 count = 0;
        uint32 parent = 0;
    };

    // 겉을 따라 퍼지는 동안의 정점이다. round가 지금 것이 아니면 처음 보는 정점이다.
    struct Walk {
        uint32 round = 0;
        bool isSeed = false;
        bool isFixed = false;
        double length = 0.0;
        // 붓의 가운데를 원점으로 편 좌표다.
        Vec2d flat;
        Vec3d normal;
    };

    struct Front {
        double length = 0.0;
        uint32 vertex = 0;
    };

    // node의 상자를 다시 센다. 달라졌으면 참이다.
    bool Fit(Node& node) const noexcept;
    uint32 Split(const Node& node, uint32 depth) noexcept;
    Vec3d CenterOf(uint32 triangle) const noexcept;
    Vec3d NormalAt(uint32 vertex, const Vec3d& fallback) const noexcept;
    Walk& WalkOf(uint32 vertex, const Vec3d& fallback) noexcept;
    Result<void> PushFront(uint32 vertex, double length) noexcept;
    void NextRound() noexcept;

    const DynamicMesh* mesh_ = nullptr;
    Array<Vec3d> positions_;
    Array<Node> nodes_;
    Array<uint32> triangles_;
    // 삼각형 번호로 찾는 잎이다.
    Array<uint32> leaves_;
    Array<Walk> walks_;
    Array<Front> front_;
    uint32 round_ = 0;
};

// 붓의 가운데에서 distance만큼 떨어진 곳의 세기(0–1)다(UE CalculateBrushFalloff). falloff가 0이면
// 가장자리까지 1이고, 1이면 가운데부터 줄어든다.
ROCKS_MESHOPERATIONS_API double BrushStrengthAt(double distance, double radius,
                                                double falloff) noexcept;

} // namespace rocks
