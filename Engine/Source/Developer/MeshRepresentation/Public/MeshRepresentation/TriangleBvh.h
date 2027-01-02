#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

// 삼각형 묶음 하나의 거리·광선 질의다(Docs/Design/Renderer 37.5a절 RDD1).
namespace rocks {

// 맞은 삼각형이 없을 때의 번호다.
inline constexpr uint32 TriangleBvhNoTriangle = NumericLimits<uint32>::Max();

// 광선이 맞은 삼각형이다. distance는 방향 벡터의 배수다(위치 = origin + direction × distance).
struct TriangleBvhHit {
    uint32 triangle = TriangleBvhNoTriangle;
    double distance = 0.0;
    // 뒷면을 맞았는지다(광선이 앞면 쪽으로 나간다). 앞면은 Cross(c − a, b − a) 쪽이다.
    bool backFace = false;
};

// 광선 질의가 볼 삼각형의 쪽이다.
enum class TriangleBvhSide : uint8 {
    Both,
    // 광선이 앞면으로 들어가는 것만이다.
    Front,
    // 광선이 뒷면에서 나오는 것만이다.
    Back
};

// 이진 BVH다. 답은 나무 모양과 무관하게 정해진다: 거리는 모든 삼각형 가운데 가장 작은 값이고, 같은
// 거리에서 맞은 삼각형은 번호가 작은 쪽이다. 계산은 모두 double이라 한 모서리를 나눠 가진 두 삼각형
// 사이로 광선이 새지 않는다.
//
// 스레드: 만든 뒤에는 여러 스레드가 함께 질의한다.
//
// 사용 예:
//   TriangleBvh bvh(allocator);
//   if (auto built = bvh.Build(positions, indices); !built) { return built; }
//   const double distance = Sqrt(bvh.ClosestDistanceSquared(point, limit * limit));
//   const TriangleBvhHit hit = bvh.ClosestHit(point, direction);
class ROCKS_MESHREPRESENTATION_API TriangleBvh {
public:
    // 가까이 있는 삼각형 몇 개의 묶음이다. first와 count는 이 나무 안의 자리다.
    struct Leaf {
        Vec3 min;
        uint32 first = 0;
        Vec3 max;
        uint32 count = 0;
    };

    explicit TriangleBvh(Allocator& allocator) noexcept : nodes_(allocator), triangles_(allocator) {
    }

    // 삼각형 목록으로 만든다(앞 내용은 버린다). 삼각형 번호는 index 셋의 차례다. 위치는 유한해야
    // 하고 index는 정점 수보다 작아야 한다(호출자가 확인한 메시). 삼각형이 없어도 된다. 오류: index
    // 수가 3의 배수가 아니거나 삼각형이 2^31개 이상 InvalidArgument, 할당 실패.
    Result<void> Build(Span<const Vec3> positions, Span<const uint32> indices) noexcept;

    uint32 TriangleCount() const noexcept {
        return static_cast<uint32>(triangles_.Size());
    }

    // point에서 가장 가까운 삼각형까지의 거리의 제곱이다. limitSquared보다 멀면 limitSquared를
    // 준다.
    double ClosestDistanceSquared(const Vec3d& point, double limitSquared) const noexcept;

    // origin에서 origin + direction까지의 선분이 처음 맞는 삼각형이다. 모서리와 꼭짓점에 닿은 것도
    // 맞은 것이고, 삼각형 면과 나란한 광선은 그 삼각형을 맞지 않는다.
    // side로 한쪽 면만 볼 수 있다.
    TriangleBvhHit ClosestHit(const Vec3d& origin, const Vec3d& direction,
                              TriangleBvhSide side = TriangleBvhSide::Both) const noexcept {
        return ClosestHitAfter(origin, direction, 0.0, TriangleBvhNoTriangle, side);
    }

    // 같은 선분에서 distance가 minimum 이상이고 skip이 아닌 첫 삼각형이다. 광선 하나가 지나는
    // 표면을 차례로 볼 때 쓴다: 앞서 맞은 거리와 그 삼각형을 준다.
    //
    // 사용 예:
    //   TriangleBvhHit hit = bvh.ClosestHit(origin, direction);
    //   while (hit.triangle != TriangleBvhNoTriangle) {
    //       Visit(hit);
    //       hit = bvh.ClosestHitAfter(origin, direction, NextStart(hit), hit.triangle);
    //   }
    TriangleBvhHit ClosestHitAfter(const Vec3d& origin, const Vec3d& direction, double minimum,
                                   uint32 skip,
                                   TriangleBvhSide side = TriangleBvhSide::Both) const noexcept;

    // 상자가 [low, high]와 만나는 잎을 모아 그 수를 돌려준다. leaves보다 많으면 leaves.Size() + 1을
    // 돌려주고 leaves의 내용에는 뜻이 없다. 좁은 자리에서 광선을 여럿 쏠 때 나무를 한 번만
    // 내려간다.
    //
    // 사용 예:
    //   TriangleBvh::Leaf leaves[16];
    //   const uint32 count = bvh.CollectLeaves(low, high, leaves);
    //   TriangleBvhHit hit;
    //   hit.distance = 1.0;
    //   for (uint32 index = 0; count <= 16 && index < count; ++index) {
    //       bvh.HitLeaf(leaves[index], origin, direction, hit);
    //   }
    uint32 CollectLeaves(const Vec3d& low, const Vec3d& high, Span<Leaf> leaves) const noexcept;

    // 잎 하나의 삼각형만 본다. best보다 먼저 맞으면 best를 바꾼다. 맞은 것이 없는 best의 distance는
    // 1이다. [low, high]를 벗어나지 않는 선분으로 CollectLeaves가 준 잎을 모두 보면, 차례와
    // 상관없이 ClosestHit과 같은 삼각형과 거리를 얻는다.
    void HitLeaf(const Leaf& leaf, const Vec3d& origin, const Vec3d& direction,
                 TriangleBvhHit& best) const noexcept;

private:
    // count가 0이면 안쪽 마디이고 first는 왼쪽 자식이다(오른쪽은 first + 1). 아니면 잎이고
    // first부터 count개의 triangles_다.
    using Node = Leaf;

    struct Triangle {
        Vec3 a;
        Vec3 b;
        Vec3 c;
        uint32 index = 0;
    };

    void SetBounds(Node& node) const noexcept;
    uint32 Split(const Node& node, uint32 depth) noexcept;

    Array<Node> nodes_;
    // 잎 순서로 놓은 삼각형이다(index가 원래 번호다).
    Array<Triangle> triangles_;
};

} // namespace rocks
