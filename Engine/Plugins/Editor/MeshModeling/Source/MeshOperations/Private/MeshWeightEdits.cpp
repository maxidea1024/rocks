#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Containers/BitArray.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/MeshWeightEdits.h>

namespace rocks {

namespace mesh_weight_edits_file {

constexpr uint32 MaxCount = EditedBoneWeights::MaxCount;
// 합이 1에서 이보다 적게 벗어난 것은 실수의 반올림이다.
constexpr float SumTolerance = 1.0e-5f;

// 본마다 모은 합이다.
struct Share {
    uint32 bone = 0;
    double weight = 0.0;
};

// 가까운 것이 먼저, 거리가 같으면 source가 작은 것이 먼저다.
struct Reach {
    double length = 0.0;
    uint32 source = InvalidMeshId;
    uint32 vertex = InvalidMeshId;
};

bool IsFarther(const Reach& left, const Reach& right) noexcept {
    return left.length != right.length ? left.length > right.length : left.source > right.source;
}

// 남긴 items로 만든다. 비면 루트, 모두 0이면 고르게 나눈다.
EditedBoneWeights FromKept(EditedBoneWeight (&items)[MaxCount], uint32 count) noexcept {
    float total = 0.0f;
    for (uint32 index = 0; index < count; ++index) {
        total += items[index].weight;
    }

    if (!(total > 0.0f)) {
        for (uint32 index = 0; index < count; ++index) {
            items[index].weight = 1.0f;
        }
    }

    return EditedBoneWeights::FromItems(Span<const EditedBoneWeight>(items, count));
}

template <typename Keeps>
EditedBoneWeights KeepWhere(const EditedBoneWeights& weights, Keeps&& keeps) noexcept {
    EditedBoneWeight kept[MaxCount];
    uint32 count = 0;
    for (const EditedBoneWeight& item : weights.Items()) {
        if (keeps(item)) {
            kept[count++] = item;
        }
    }

    return count == weights.Items().Size() ? weights : FromKept(kept, count);
}

} // namespace mesh_weight_edits_file

using namespace mesh_weight_edits_file;

Result<void> AverageWeights(Allocator& allocator, Span<const uint32> vertices,
                            Span<const EditedBoneWeights> weights,
                            EditedBoneWeights& out) noexcept {
    Array<Share> shares(allocator);
    for (const uint32 vertex : vertices) {
        for (const EditedBoneWeight& item : weights[vertex].Items()) {
            usize at = 0;
            while (at < shares.Size() && shares[at].bone != item.bone) {
                ++at;
            }

            if (at == shares.Size()) {
                if (auto added = shares.TryPushBack({item.bone, 0.0}); !added) {
                    return added;
                }
            }

            shares[at].weight += item.weight;
        }
    }

    Array<EditedBoneWeight> items(allocator);
    for (const Share& share : shares) {
        if (share.weight > 0.0) {
            const double even = share.weight / static_cast<double>(vertices.Size());
            if (auto added = items.TryPushBack({share.bone, static_cast<float>(even)}); !added) {
                return added;
            }
        }
    }

    out = EditedBoneWeights::FromItems(items.View());
    return Result<void>::Success();
}

EditedBoneWeights BlendWeights(const EditedBoneWeights& from, const EditedBoneWeights& to,
                               float amount) noexcept {
    amount = math::Clamp(amount, 0.0f, 1.0f);
    if (amount == 0.0f) {
        return from;
    }

    EditedBoneWeight items[MaxCount * 2];
    uint32 count = 0;
    for (const EditedBoneWeight& item : from.Items()) {
        items[count++] = {item.bone,
                          item.weight * (1.0f - amount) + to.WeightOf(item.bone) * amount};
    }

    for (const EditedBoneWeight& item : to.Items()) {
        bool isKnown = false;
        for (const EditedBoneWeight& known : from.Items()) {
            isKnown = isKnown || known.bone == item.bone;
        }

        if (!isKnown && item.weight > 0.0f) {
            items[count++] = {item.bone, item.weight * amount};
        }
    }

    return EditedBoneWeights::FromItems(Span<const EditedBoneWeight>(items, count));
}

EditedBoneWeights NormalizedWeights(const EditedBoneWeights& weights) noexcept {
    float total = 0.0f;
    for (const EditedBoneWeight& item : weights.Items()) {
        total += item.weight;
    }

    return math::Abs(total - 1.0f) <= SumTolerance ? weights
                                                   : EditedBoneWeights::FromItems(weights.Items());
}

EditedBoneWeights PrunedWeights(const EditedBoneWeights& weights, float threshold) noexcept {
    return KeepWhere(weights, [threshold](const EditedBoneWeight& item) noexcept {
        return !(item.weight < threshold);
    });
}

EditedBoneWeights WeightsWithoutBone(const EditedBoneWeights& weights, uint32 bone) noexcept {
    return KeepWhere(weights,
                     [bone](const EditedBoneWeight& item) noexcept { return item.bone != bone; });
}

EditedBoneWeights ClampedWeights(const EditedBoneWeights& weights, uint32 count) noexcept {
    const Span<const EditedBoneWeight> items = weights.Items();
    return KeepWhere(weights, [items, count](const EditedBoneWeight& item) noexcept {
        uint32 larger = 0;
        for (const EditedBoneWeight& other : items) {
            const bool isBefore = &other < &item;
            larger +=
                other.weight > item.weight || (isBefore && other.weight == item.weight) ? 1 : 0;
        }

        return larger < count;
    });
}

Result<void> FindNearestOutside(const DynamicMesh& mesh, Span<const Vec3d> positions,
                                Span<const uint32> vertices, Array<uint32>& nearest) noexcept {
    if (positions.Size() != mesh.VertexIdLimit()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = nearest.GetAllocator();
    BitArray inside(allocator);
    Array<uint32> sources(allocator);
    Array<Reach> front(allocator);
    Result<void> made = inside.TryResize(mesh.VertexIdLimit());
    if (made) {
        made = sources.TryResize(mesh.VertexIdLimit());
    }

    if (!made) {
        return made;
    }

    for (uint32& source : sources) {
        source = InvalidMeshId;
    }

    for (const uint32 vertex : vertices) {
        inside[vertex] = true;
    }

    const auto push = [&](const Reach& reach) noexcept {
        if (auto pushed = front.TryPushBack(reach); !pushed) {
            return pushed;
        }

        algo::PushHeap(front.View(), IsFarther);
        return Result<void>::Success();
    };
    // 밖에서 안으로 들어가는 길은 반드시 바로 바깥의 이웃을 지나므로 거기서만 시작한다.
    for (const uint32 vertex : vertices) {
        for (const uint32 neighbor : mesh.VertexNeighbors(vertex)) {
            if (inside[neighbor]) {
                continue;
            }

            const double length = Distance(positions[vertex], positions[neighbor]);
            if (auto pushed = push({length, neighbor, vertex}); !pushed) {
                return pushed;
            }
        }
    }

    while (!front.IsEmpty()) {
        algo::PopHeap(front.View(), IsFarther);
        const Reach next = front.Last();
        (void)front.TryPopBack();
        if (sources[next.vertex] != InvalidMeshId) {
            continue;
        }

        sources[next.vertex] = next.source;
        for (const uint32 neighbor : mesh.VertexNeighbors(next.vertex)) {
            if (!inside[neighbor] || sources[neighbor] != InvalidMeshId) {
                continue;
            }

            const double length =
                next.length + Distance(positions[next.vertex], positions[neighbor]);
            if (auto pushed = push({length, next.source, neighbor}); !pushed) {
                return pushed;
            }
        }
    }

    nearest.Clear();
    if (auto reserved = nearest.TryReserve(vertices.Size()); !reserved) {
        return reserved;
    }

    for (const uint32 vertex : vertices) {
        (void)nearest.TryPushBack(sources[vertex]);
    }

    return Result<void>::Success();
}

} // namespace rocks
