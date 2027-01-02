#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <MeshRepresentation/TriangleBvh.h>

// 삼각형 BVH다(Docs/Design/Renderer 37.5a절 RDD1).
namespace rocks {
namespace {

constexpr uint32 BvhLeafTriangles = 4;
constexpr uint32 BvhBins = 16;
// 이 깊이부터는 삼각형 수를 절반으로 나눈다. 절반씩이면 2^31개도 31단계 안에 끝나므로 질의 stack이
// 넘치지 않는다.
constexpr uint32 BvhMaxCostDepth = 48;
constexpr uint32 BvhStackSize = BvhMaxCostDepth + 32;
constexpr usize BvhTriangleCorners = 3;
// 상자 구간 끝의 반올림 여유다(상자를 스치는 광선을 놓치지 않는다).
constexpr double BvhSlabPadding = 1.0 + 4.0 * 2.220446049250313e-16;

Vec3 BvhMin(const Vec3& a, const Vec3& b) noexcept {
    return Vec3(math::Min(a.x, b.x), math::Min(a.y, b.y), math::Min(a.z, b.z));
}

Vec3 BvhMax(const Vec3& a, const Vec3& b) noexcept {
    return Vec3(math::Max(a.x, b.x), math::Max(a.y, b.y), math::Max(a.z, b.z));
}

double BvhAxis(const Vec3d& value, uint32 axis) noexcept {
    return axis == 0 ? value.x : axis == 1 ? value.y : value.z;
}

double BvhAxis(const Vec3& value, uint32 axis) noexcept {
    return axis == 0 ? value.x : axis == 1 ? value.y : value.z;
}

// 상자 겉넓이의 절반이다.
double BvhHalfArea(const Vec3& min, const Vec3& max) noexcept {
    const Vec3d size = Vec3d(max) - Vec3d(min);
    return size.x * size.y + size.y * size.z + size.z * size.x;
}

double BvhBoxDistanceSquared(const Vec3& min, const Vec3& max, const Vec3d& point) noexcept {
    double total = 0.0;
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double value = BvhAxis(point, axis);
        const double outside =
            math::Max(math::Max(BvhAxis(min, axis) - value, value - BvhAxis(max, axis)), 0.0);
        total += outside * outside;
    }

    return total;
}

// 선분 [minimum, limit]가 상자에 들어오는 자리다. 닿지 않으면 음수다.
double BvhBoxEntry(const Vec3& min, const Vec3& max, const Vec3d& origin, const Vec3d& direction,
                   double minimum, double limit) noexcept {
    double enter = minimum;
    double leave = limit;
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double start = BvhAxis(origin, axis);
        const double step = BvhAxis(direction, axis);
        const double low = BvhAxis(min, axis) - start;
        const double high = BvhAxis(max, axis) - start;
        if (step == 0.0) {
            if (low > 0.0 || high < 0.0) {
                return -1.0;
            }

            continue;
        }

        const double first = low / step;
        const double second = high / step;
        enter = math::Max(enter, math::Min(first, second));
        leave = math::Min(leave, math::Max(first, second) * BvhSlabPadding);
    }

    return enter <= leave ? enter : -1.0;
}

// 점에서 삼각형까지 거리의 제곱이다(가장 가까운 점이 놓이는 꼭짓점·모서리·면 영역으로 나눈다).
double BvhTriangleDistanceSquared(const Vec3d& point, const Vec3d& a, const Vec3d& b,
                                  const Vec3d& c) noexcept {
    const Vec3d ab = b - a;
    const Vec3d ac = c - a;
    const Vec3d ap = point - a;
    const double d1 = Dot(ab, ap);
    const double d2 = Dot(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0) {
        return ap.LengthSquared();
    }

    const Vec3d bp = point - b;
    const double d3 = Dot(ab, bp);
    const double d4 = Dot(ac, bp);
    if (d3 >= 0.0 && d4 <= d3) {
        return bp.LengthSquared();
    }

    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
        return (ap - ab * (d1 / (d1 - d3))).LengthSquared();
    }

    const Vec3d cp = point - c;
    const double d5 = Dot(ab, cp);
    const double d6 = Dot(ac, cp);
    if (d6 >= 0.0 && d5 <= d6) {
        return cp.LengthSquared();
    }

    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
        return (ap - ac * (d2 / (d2 - d6))).LengthSquared();
    }

    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && d4 - d3 >= 0.0 && d5 - d6 >= 0.0) {
        const double along = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return (bp - (c - b) * along).LengthSquared();
    }

    const double scale = 1.0 / (va + vb + vc);
    return (ap - ab * (vb * scale) - ac * (vc * scale)).LengthSquared();
}

// 선분 [0, 1]과 삼각형의 교차다. 광선이 모서리의 어느 쪽을 지나는지는 두 삼각형이 정확히 반대
// 부호로 계산하므로, 0을 양쪽 모두 맞은 것으로 보면 모서리에 틈이 없다.
bool BvhTriangleHit(const Vec3d& origin, const Vec3d& direction, const Vec3& a, const Vec3& b,
                    const Vec3& c, double& distance, bool& backFace) noexcept {
    const Vec3d pa = Vec3d(a) - origin;
    const Vec3d pb = Vec3d(b) - origin;
    const Vec3d pc = Vec3d(c) - origin;
    const double u = Dot(Cross(pc, pb), direction);
    const double v = Dot(Cross(pa, pc), direction);
    const double w = Dot(Cross(pb, pa), direction);
    if ((u < 0.0 || v < 0.0 || w < 0.0) && (u > 0.0 || v > 0.0 || w > 0.0)) {
        return false;
    }

    const Vec3d front = Cross(pc - pa, pb - pa);
    const double facing = Dot(front, direction);
    if (facing == 0.0) {
        return false;
    }

    distance = Dot(front, pa) / facing;
    backFace = facing > 0.0;
    return distance >= 0.0 && distance <= 1.0;
}

struct BvhBin {
    Vec3 min;
    Vec3 max;
    uint32 count = 0;

    void Add(const Vec3& low, const Vec3& high, uint32 triangles) noexcept {
        min = count == 0 ? low : BvhMin(min, low);
        max = count == 0 ? high : BvhMax(max, high);
        count += triangles;
    }
};

} // namespace

void TriangleBvh::SetBounds(Node& node) const noexcept {
    const Triangle& start = triangles_[node.first];
    node.min = start.a;
    node.max = start.a;
    for (uint32 index = 0; index < node.count; ++index) {
        const Triangle& triangle = triangles_[node.first + index];
        node.min = BvhMin(node.min, BvhMin(triangle.a, BvhMin(triangle.b, triangle.c)));
        node.max = BvhMax(node.max, BvhMax(triangle.a, BvhMax(triangle.b, triangle.c)));
    }
}

// 잎을 둘로 나눌 자리다: 삼각형을 옮겨 앞쪽 수를 돌려준다(0이면 나누지 않는다).
uint32 TriangleBvh::Split(const Node& node, uint32 depth) noexcept {
    if (node.count <= BvhLeafTriangles) {
        return 0;
    }

    const auto low = [](const Triangle& t) noexcept { return BvhMin(t.a, BvhMin(t.b, t.c)); };
    const auto high = [](const Triangle& t) noexcept { return BvhMax(t.a, BvhMax(t.b, t.c)); };
    const auto center = [&](const Triangle& t, uint32 axis) noexcept {
        return 0.5 * (BvhAxis(low(t), axis) + BvhAxis(high(t), axis));
    };

    const uint32 half = node.count / 2;
    if (depth >= BvhMaxCostDepth) {
        return half;
    }

    double bestCost = 0.0;
    uint32 bestAxis = 0;
    uint32 bestBin = 0;
    double bestStart = 0.0;
    double bestScale = 0.0;
    bool found = false;
    for (uint32 axis = 0; axis < 3; ++axis) {
        double start = center(triangles_[node.first], axis);
        double end = start;
        for (uint32 index = 1; index < node.count; ++index) {
            const double value = center(triangles_[node.first + index], axis);
            start = math::Min(start, value);
            end = math::Max(end, value);
        }

        if (!(end > start)) {
            continue;
        }

        const double scale = static_cast<double>(BvhBins) / (end - start);
        BvhBin bins[BvhBins];
        for (uint32 index = 0; index < node.count; ++index) {
            const Triangle& triangle = triangles_[node.first + index];
            const auto bin = math::Min(
                static_cast<uint32>((center(triangle, axis) - start) * scale), BvhBins - 1);
            bins[bin].Add(low(triangle), high(triangle), 1);
        }

        // 오른쪽에서부터 모은 넓이 × 수다.
        double after[BvhBins] = {};
        BvhBin side;
        for (uint32 bin = BvhBins - 1; bin > 0; --bin) {
            if (bins[bin].count != 0) {
                side.Add(bins[bin].min, bins[bin].max, bins[bin].count);
            }

            after[bin] = side.count == 0 ? 0.0 : BvhHalfArea(side.min, side.max) * side.count;
        }

        side = BvhBin{};
        for (uint32 bin = 0; bin + 1 < BvhBins; ++bin) {
            if (bins[bin].count != 0) {
                side.Add(bins[bin].min, bins[bin].max, bins[bin].count);
            }

            if (side.count == 0 || side.count == node.count) {
                continue;
            }

            const double cost = BvhHalfArea(side.min, side.max) * side.count + after[bin + 1];
            if (!found || cost < bestCost) {
                found = true;
                bestCost = cost;
                bestAxis = axis;
                bestBin = bin;
                bestStart = start;
                bestScale = scale;
            }
        }
    }

    // 가운데가 모두 같으면 어떻게 나눠도 같다.
    if (!found) {
        return half;
    }

    uint32 front = 0;
    uint32 back = node.count;
    while (front < back) {
        Triangle& triangle = triangles_[node.first + front];
        const auto bin = math::Min(
            static_cast<uint32>((center(triangle, bestAxis) - bestStart) * bestScale), BvhBins - 1);
        if (bin <= bestBin) {
            ++front;
            continue;
        }

        --back;
        const Triangle moved = triangle;
        triangle = triangles_[node.first + back];
        triangles_[node.first + back] = moved;
    }

    return front;
}

Result<void> TriangleBvh::Build(Span<const Vec3> positions, Span<const uint32> indices) noexcept {
    nodes_.Clear();
    triangles_.Clear();
    const usize count = indices.Size() / BvhTriangleCorners;
    if (indices.Size() % BvhTriangleCorners != 0 || count >= (usize{1} << 31)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (count == 0) {
        return Result<void>::Success();
    }

    if (auto reserved = triangles_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        const uint32* corners = indices.Data() + index * BvhTriangleCorners;
        (void)triangles_.TryPushBack(Triangle{positions[corners[0]], positions[corners[1]],
                                              positions[corners[2]], static_cast<uint32>(index)});
    }

    Node root;
    root.count = static_cast<uint32>(count);
    SetBounds(root);
    if (auto pushed = nodes_.TryPushBack(root); !pushed) {
        return pushed;
    }

    // 나눌 마디를 쌓아 둔다(깊은 쪽부터 처리하므로 stack 크기는 깊이를 넘지 않는다).
    struct Pending {
        uint32 node = 0;
        uint32 depth = 0;
    };
    Pending stack[BvhStackSize];
    uint32 pending = 0;
    stack[pending++] = Pending{0, 0};
    while (pending != 0) {
        const Pending task = stack[--pending];
        const Node node = nodes_[task.node];
        const uint32 front = Split(node, task.depth);
        if (front == 0) {
            continue;
        }

        Node children[2];
        children[0].first = node.first;
        children[0].count = front;
        children[1].first = node.first + front;
        children[1].count = node.count - front;
        const auto first = static_cast<uint32>(nodes_.Size());
        for (Node& child : children) {
            SetBounds(child);
            if (auto pushed = nodes_.TryPushBack(child); !pushed) {
                return pushed;
            }
        }

        nodes_[task.node].first = first;
        nodes_[task.node].count = 0;
        // 큰 쪽을 먼저 쌓아 작은 쪽부터 처리한다.
        const uint32 larger = children[0].count >= children[1].count ? 0u : 1u;
        stack[pending++] = Pending{first + larger, task.depth + 1};
        stack[pending++] = Pending{first + (1u - larger), task.depth + 1};
    }

    return Result<void>::Success();
}

double TriangleBvh::ClosestDistanceSquared(const Vec3d& point, double limitSquared) const noexcept {
    double best = limitSquared;
    if (nodes_.IsEmpty() || BvhBoxDistanceSquared(nodes_[0].min, nodes_[0].max, point) > best) {
        return best;
    }

    struct Entry {
        uint32 node = 0;
        double distance = 0.0;
    };
    Entry stack[BvhStackSize];
    uint32 size = 0;
    stack[size++] = Entry{0, 0.0};
    while (size != 0) {
        const Entry entry = stack[--size];
        if (entry.distance > best) {
            continue;
        }

        const Node& node = nodes_[entry.node];
        if (node.count != 0) {
            for (uint32 index = 0; index < node.count; ++index) {
                const Triangle& triangle = triangles_[node.first + index];
                best = math::Min(best,
                                 BvhTriangleDistanceSquared(point, Vec3d(triangle.a),
                                                            Vec3d(triangle.b), Vec3d(triangle.c)));
            }

            continue;
        }

        const Node& left = nodes_[node.first];
        const Node& right = nodes_[node.first + 1];
        Entry nearEntry{node.first, BvhBoxDistanceSquared(left.min, left.max, point)};
        Entry farEntry{node.first + 1, BvhBoxDistanceSquared(right.min, right.max, point)};
        if (farEntry.distance < nearEntry.distance) {
            const Entry swapped = nearEntry;
            nearEntry = farEntry;
            farEntry = swapped;
        }

        if (farEntry.distance <= best) {
            stack[size++] = farEntry;
        }

        if (nearEntry.distance <= best) {
            stack[size++] = nearEntry;
        }
    }

    return best;
}

TriangleBvhHit TriangleBvh::ClosestHitAfter(const Vec3d& origin, const Vec3d& direction,
                                            double minimum, uint32 skip,
                                            TriangleBvhSide side) const noexcept {
    TriangleBvhHit best;
    best.distance = 1.0;
    if (nodes_.IsEmpty() || BvhBoxEntry(nodes_[0].min, nodes_[0].max, origin, direction, minimum,
                                        best.distance) < 0.0) {
        return TriangleBvhHit{};
    }

    struct Entry {
        uint32 node = 0;
        double distance = 0.0;
    };
    Entry stack[BvhStackSize];
    uint32 size = 0;
    stack[size++] = Entry{0, 0.0};
    while (size != 0) {
        const Entry entry = stack[--size];
        // 같은 거리는 번호가 작은 삼각형을 고르므로 더 본다. 구간 여유와 같은 몫을 둔다.
        if (entry.distance > best.distance * BvhSlabPadding) {
            continue;
        }

        const Node& node = nodes_[entry.node];
        if (node.count != 0) {
            for (uint32 index = 0; index < node.count; ++index) {
                const Triangle& triangle = triangles_[node.first + index];
                double distance = 0.0;
                bool backFace = false;
                if (triangle.index == skip ||
                    !BvhTriangleHit(origin, direction, triangle.a, triangle.b, triangle.c, distance,
                                    backFace) ||
                    distance < minimum ||
                    (side != TriangleBvhSide::Both &&
                     backFace != (side == TriangleBvhSide::Back))) {
                    continue;
                }

                if (distance < best.distance ||
                    (distance == best.distance && triangle.index < best.triangle)) {
                    best = TriangleBvhHit{triangle.index, distance, backFace};
                }
            }

            continue;
        }

        const double limit = best.distance * BvhSlabPadding;
        const Node& left = nodes_[node.first];
        const Node& right = nodes_[node.first + 1];
        Entry nearEntry{node.first,
                        BvhBoxEntry(left.min, left.max, origin, direction, minimum, limit)};
        Entry farEntry{node.first + 1,
                       BvhBoxEntry(right.min, right.max, origin, direction, minimum, limit)};
        if (farEntry.distance < nearEntry.distance) {
            const Entry swapped = nearEntry;
            nearEntry = farEntry;
            farEntry = swapped;
        }

        if (farEntry.distance >= 0.0) {
            stack[size++] = farEntry;
        }

        if (nearEntry.distance >= 0.0) {
            stack[size++] = nearEntry;
        }
    }

    return best.triangle == TriangleBvhNoTriangle ? TriangleBvhHit{} : best;
}

uint32 TriangleBvh::CollectLeaves(const Vec3d& low, const Vec3d& high,
                                  Span<Leaf> leaves) const noexcept {
    const auto meets = [&](const Node& node) noexcept {
        return static_cast<double>(node.min.x) <= high.x &&
               static_cast<double>(node.max.x) >= low.x &&
               static_cast<double>(node.min.y) <= high.y &&
               static_cast<double>(node.max.y) >= low.y &&
               static_cast<double>(node.min.z) <= high.z &&
               static_cast<double>(node.max.z) >= low.z;
    };
    if (nodes_.IsEmpty() || !meets(nodes_[0])) {
        return 0;
    }

    uint32 stack[BvhStackSize] = {};
    uint32 size = 1;
    uint32 found = 0;
    while (size != 0) {
        const Node& node = nodes_[stack[--size]];
        if (node.count != 0) {
            if (found == leaves.Size()) {
                return found + 1;
            }

            leaves[found++] = node;
            continue;
        }

        for (uint32 child = node.first; child < node.first + 2; ++child) {
            if (meets(nodes_[child])) {
                stack[size++] = child;
            }
        }
    }

    return found;
}

void TriangleBvh::HitLeaf(const Leaf& leaf, const Vec3d& origin, const Vec3d& direction,
                          TriangleBvhHit& best) const noexcept {
    for (uint32 index = 0; index < leaf.count; ++index) {
        const Triangle& triangle = triangles_[leaf.first + index];
        double distance = 0.0;
        bool backFace = false;
        if (!BvhTriangleHit(origin, direction, triangle.a, triangle.b, triangle.c, distance,
                            backFace) ||
            distance > best.distance ||
            (distance == best.distance && triangle.index >= best.triangle)) {
            continue;
        }

        // 나무를 내려가는 질의는 상자를 지나지 않는 광선의 삼각형을 보지 않는다.
        if (BvhBoxEntry(leaf.min, leaf.max, origin, direction, 0.0, 1.0) >= 0.0) {
            best = TriangleBvhHit{triangle.index, distance, backFace};
        }
    }
}

} // namespace rocks
