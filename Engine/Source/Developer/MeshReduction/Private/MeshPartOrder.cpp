#include "MeshPartOrder.h"

#include <Core/Math/RandomStream.h>

#include "MeshReductionRuntime.h"

#include <meshoptimizer.h>

namespace rocks::mesh_reduction {
namespace {

namespace mesh_part_order {

// 차례를 섞는 난수의 씨앗이다. 바꾸면 축소의 결과가 달라지므로 빌드 버전도 올린다.
constexpr uint64 ShuffleSeed = 0x9d3f27c1u;

// 묶음의 대표를 찾으며 지나온 길을 줄인다.
uint32 RootOf(Span<uint32> parents, uint32 vertex) noexcept {
    while (parents[vertex] != vertex) {
        parents[vertex] = parents[parents[vertex]];
        vertex = parents[vertex];
    }

    return vertex;
}

void Join(Span<uint32> parents, uint32 left, uint32 right) noexcept {
    const uint32 a = RootOf(parents, left);
    const uint32 b = RootOf(parents, right);
    if (a < b) {
        parents[b] = a;
    } else {
        parents[a] = b;
    }
}

} // namespace mesh_part_order

} // namespace

Result<void> MeshPartOrder::FindParts(Span<const Vec3> positions,
                                      Span<const uint32> indices) noexcept {
    using namespace mesh_part_order;
    const usize vertexCount = positions.Size();
    Array<uint32> parents(vertexParts_.GetAllocator());
    if (auto sized = parents.TryResize(vertexCount); !sized) {
        return sized;
    }

    // 정점은 늘 앞선 번호나 자기를 가리키므로 처음부터 바른 묶음 표다.
    meshopt_generatePositionRemap(parents.Data(), PositionData(positions), vertexCount,
                                  sizeof(Vec3));
    const Span<uint32> links = parents.View();
    for (usize index = 0; index < indices.Size(); index += 3) {
        Join(links, indices[index], indices[index + 1]);
        Join(links, indices[index], indices[index + 2]);
    }

    if (auto sized = vertexParts_.TryResize(vertexCount); !sized) {
        return sized;
    }

    for (uint32& part : vertexParts_) {
        part = NoPart;
    }

    // 대표에 번호를 매긴 뒤 다른 정점에 옮긴다.
    uint32 partCount = 0;
    for (usize index = 0; index < indices.Size(); index += 3) {
        uint32& part = vertexParts_[RootOf(links, indices[index])];
        if (part == NoPart) {
            part = partCount++;
        }
    }

    for (uint32 vertex = 0; vertex < vertexCount; ++vertex) {
        vertexParts_[vertex] = vertexParts_[RootOf(links, vertex)];
    }

    return partRanks_.TryResize(partCount);
}

Result<void> MeshPartOrder::ShuffleRanks() noexcept {
    const Span<uint32> ranks = partRanks_.View();
    for (uint32 part = 0; part < ranks.Size(); ++part) {
        ranks[part] = part;
    }

    RandomStream random(mesh_part_order::ShuffleSeed);
    for (uint32 left = static_cast<uint32>(ranks.Size()); left > 1; --left) {
        const uint32 other = random.NextUInt32Below(left);
        const uint32 rank = ranks[left - 1];
        ranks[left - 1] = ranks[other];
        ranks[other] = rank;
    }

    return starts_.TryResize(ranks.Size() + 1);
}

void MeshPartOrder::Sort(Span<const uint32> ranks, Span<uint32> indices) noexcept {
    const auto rankOf = [&](uint32 vertex) noexcept {
        const uint32 part = vertexParts_[vertex];
        return ranks.IsEmpty() ? part : ranks[part];
    };
    for (uint32& start : starts_) {
        start = 0;
    }

    for (usize index = 0; index < indices.Size(); index += 3) {
        ++starts_[rankOf(indices[index]) + 1];
    }

    for (usize rank = 1; rank < starts_.Size(); ++rank) {
        starts_[rank] += starts_[rank - 1];
    }

    for (usize index = 0; index < indices.Size(); index += 3) {
        const usize at = static_cast<usize>(starts_[rankOf(indices[index])]++) * 3;
        scratch_[at] = indices[index];
        scratch_[at + 1] = indices[index + 1];
        scratch_[at + 2] = indices[index + 2];
    }

    for (usize index = 0; index < indices.Size(); ++index) {
        indices[index] = scratch_[index];
    }
}

Result<void> MeshPartOrder::Shuffle(Span<const Vec3> positions, Span<uint32> indices) noexcept {
    vertexParts_.Clear();
    partRanks_.Clear();
    if (indices.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto found = FindParts(positions, indices); !found) {
        return found;
    }

    if (partRanks_.Size() < 2) {
        partRanks_.Clear();
        return Result<void>::Success();
    }

    if (auto shuffled = ShuffleRanks(); !shuffled) {
        return shuffled;
    }

    if (auto sized = scratch_.TryResize(indices.Size()); !sized) {
        return sized;
    }

    Sort(partRanks_.View(), indices);
    return Result<void>::Success();
}

void MeshPartOrder::Restore(Span<uint32> indices) noexcept {
    if (!partRanks_.IsEmpty()) {
        Sort(Span<const uint32>(), indices);
    }
}

} // namespace rocks::mesh_reduction
