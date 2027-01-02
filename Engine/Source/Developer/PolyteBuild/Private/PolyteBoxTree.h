#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

// 상자 여럿 가운데 선분이 지나는 것을 찾는다(Docs/Design/Polyte 11.3.3절). 붙임마다의 광선을
// 줄인다.
namespace rocks::polyte_build {

// 이진 트리다. 만든 뒤에는 여러 스레드가 함께 읽는다.
class ROCKS_POLYTEBUILD_API BoxTree {
public:
    struct Box {
        Vec3 min{};
        Vec3 max{};
    };

    explicit BoxTree(Allocator& allocator) noexcept : nodes_(allocator), items_(allocator) {
    }

    // 앞 내용은 버린다. 오류: 할당 실패.
    Result<void> Build(Span<const Box> boxes) noexcept;

    // origin에서 origin + direction × limit까지의 선분이 지날 수 있는 상자마다 visit(번호, limit)을
    // 부른다. visit이 돌려준 값이 새 limit이다. 차례는 정해져 있지 않다.
    template <class Visit>
    void ForEachHit(const Vec3d& origin, const Vec3d& direction, double limit,
                    const Visit& visit) const noexcept {
        if (nodes_.IsEmpty()) {
            return;
        }

        uint32 stack[MaxDepth] = {};
        uint32 depth = 1;
        while (depth != 0) {
            const Node& node = nodes_[stack[--depth]];
            if (!Crosses(node.box, origin, direction, limit)) {
                continue;
            }

            if (node.count == 0) {
                stack[depth++] = node.first;
                stack[depth++] = node.first + 1;
                continue;
            }

            for (uint32 at = 0; at < node.count; ++at) {
                limit = visit(items_[node.first + at], limit);
            }
        }
    }

    // 상자가 [low, high]와 만나는 것마다 visit(번호)을 부른다. visit이 거짓을 돌려주면 멈춘다.
    template <class Visit>
    void ForEachIn(const Vec3d& low, const Vec3d& high, const Visit& visit) const noexcept {
        uint32 stack[MaxDepth] = {};
        uint32 depth = nodes_.IsEmpty() ? 0 : 1;
        while (depth != 0) {
            const Node& node = nodes_[stack[--depth]];
            if (!Meets(node.box, low, high)) {
                continue;
            }

            if (node.count == 0) {
                stack[depth++] = node.first;
                stack[depth++] = node.first + 1;
                continue;
            }

            for (uint32 at = 0; at < node.count; ++at) {
                if (!visit(items_[node.first + at])) {
                    return;
                }
            }
        }
    }

    // 선분이 상자를 지날 수 있는지다. ForEachHit이 보는 것과 같다.
    static bool Crosses(const Box& box, const Vec3d& origin, const Vec3d& direction,
                        double limit) noexcept;

    static bool Meets(const Box& box, const Vec3d& low, const Vec3d& high) noexcept {
        return static_cast<double>(box.min.x) <= high.x &&
               static_cast<double>(box.max.x) >= low.x &&
               static_cast<double>(box.min.y) <= high.y &&
               static_cast<double>(box.max.y) >= low.y &&
               static_cast<double>(box.min.z) <= high.z && static_cast<double>(box.max.z) >= low.z;
    }

private:
    // 수를 반으로 가르므로 깊이는 32를 넘지 않는다. 내려갈 때마다 하나씩 남는다.
    static constexpr uint32 MaxDepth = 64;

    // count가 0이면 안쪽 마디이고 자식은 first와 first + 1이다. 아니면 items_의 first부터
    // count개다.
    struct Node {
        Box box;
        uint32 first = 0;
        uint32 count = 0;
    };

    Array<Node> nodes_;
    Array<uint32> items_;
};

} // namespace rocks::polyte_build
