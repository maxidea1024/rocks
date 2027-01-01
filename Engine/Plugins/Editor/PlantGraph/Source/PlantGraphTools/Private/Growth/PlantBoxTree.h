#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 상자들 가운데 선분이 지나는 것을 찾는 나무다(Docs/Design/Foliage 16.4절).
namespace rocks::plant {

struct PlantBox {
    Vec3d min;
    Vec3d max;
};

// 번호는 만들 때 준 차례다. 스레드: 만든 뒤에는 여러 스레드가 함께 찾는다.
//
// 사용 예(가장 가까운 것):
//   double limit = 1.0;
//   tree.VisitAlong(origin, direction, limit, [&](uint32 item) noexcept {
//       const double distance = HitItem(item);
//       if (distance < limit) { limit = distance; }
//   });
class PlantBoxTree {
public:
    explicit PlantBoxTree(Allocator& allocator) noexcept : nodes_(allocator), items_(allocator) {
    }

    // 앞 내용을 버리고 만든다. 상자는 float의 범위 안이어야 한다. 오류: 상자가
    // 2^31개 이상이면 InvalidArgument, 할당 실패.
    ROCKS_PLANTGRAPHTOOLS_API Result<void> Build(Span<const PlantBox> boxes) noexcept;

    bool IsEmpty() const noexcept {
        return nodes_.IsEmpty();
    }

    // origin에서 모든 상자를 지나칠 만큼 긴 거리다. 비었으면 0이다.
    double ReachFrom(const Vec3d& origin) const noexcept;

    // 선분 [origin, origin + direction × limit]이 지나는 상자마다 visit(번호)를 부른다. visit가
    // limit를 줄이면 그보다 먼 상자는 건너뛴다. 거리가 꼭 limit인 상자는 건너뛰지 않는다. 지나지
    // 않는 상자가 섞일 수 있다.
    template <class Visit>
    void VisitAlong(const Vec3d& origin, const Vec3d& direction, const double& limit,
                    Visit&& visit) const noexcept {
        if (nodes_.IsEmpty()) {
            return;
        }

        const Vec3d inverse(Inverse(direction.x), Inverse(direction.y), Inverse(direction.z));
        uint32 stack[StackSize];
        uint32 size = 0;
        stack[size++] = 0;
        while (size != 0) {
            const Node& node = nodes_[stack[--size]];
            if (Entry(node, origin, inverse) > limit) {
                continue;
            }

            if (node.count != 0) {
                for (uint32 index = 0; index < node.count; ++index) {
                    visit(items_[node.first + index]);
                }

                continue;
            }

            // 가까운 쪽을 먼저 본다.
            const bool rightFirst = Entry(nodes_[node.first + 1], origin, inverse) <
                                    Entry(nodes_[node.first], origin, inverse);
            stack[size++] = node.first + (rightFirst ? 0 : 1);
            stack[size++] = node.first + (rightFirst ? 1 : 0);
        }
    }

private:
    // 이 깊이부터는 수를 절반으로 나눈다. 그러면 2^32개도 32단계 안에 끝난다.
    static constexpr uint32 MaxSpatialDepth = 40;
    static constexpr uint32 StackSize = MaxSpatialDepth + 40;
    static constexpr double Missed = 1.0e300;

    // count가 0이면 first와 first + 1이 자식이다. 아니면 items_[first]부터 count개다. 상자는
    // float로 줄인 만큼 넓혀 둔다.
    struct Node {
        Vec3 min;
        uint32 first = 0;
        Vec3 max;
        uint32 count = 0;
    };

    // 상자를 아직 재지 않은 잎이다.
    static Node RangeOf(uint32 first, uint32 count) noexcept {
        Node node;
        node.first = first;
        node.count = count;
        return node;
    }

    // 0으로 나누지 않게 한 역수다. 0인 축은 상자 안이면 끝없이 길고 밖이면 만나지 않는다.
    static double Inverse(double value) noexcept {
        return math::Abs(value) < 1.0e-290 ? 1.0e290 : 1.0 / value;
    }

    // 상자에 들어가는 거리다. 지나지 않으면 Missed다.
    static double Entry(const Node& node, const Vec3d& origin, const Vec3d& inverse) noexcept {
        const double ax = (static_cast<double>(node.min.x) - origin.x) * inverse.x;
        const double bx = (static_cast<double>(node.max.x) - origin.x) * inverse.x;
        const double ay = (static_cast<double>(node.min.y) - origin.y) * inverse.y;
        const double by = (static_cast<double>(node.max.y) - origin.y) * inverse.y;
        const double az = (static_cast<double>(node.min.z) - origin.z) * inverse.z;
        const double bz = (static_cast<double>(node.max.z) - origin.z) * inverse.z;
        const double enter = math::Max(math::Max(math::Min(ax, bx), math::Min(ay, by)),
                                       math::Max(math::Min(az, bz), 0.0));
        const double leave =
            math::Min(math::Min(math::Max(ax, bx), math::Max(ay, by)), math::Max(az, bz));
        return enter <= leave ? enter : Missed;
    }

    Result<void> Split(Span<const PlantBox> boxes) noexcept;

    Array<Node> nodes_;
    Array<uint32> items_;
};

} // namespace rocks::plant
