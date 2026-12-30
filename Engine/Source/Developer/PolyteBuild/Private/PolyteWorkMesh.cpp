#include "PolyteWorkMesh.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshSimplify.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <Platform/Memory.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_work_mesh {

constexpr uint32 NoVertex = NumericLimits<uint32>::Max();

// 삼각형의 UV 채널마다의 거울 표시다(UE — 넓이의 부호).
uint32 MirrorBits(const WorkSource& source, const uint32* corners) noexcept {
    const usize stride = source.format.Stride();
    uint32 bits = 0;
    for (uint32 channel = 0; channel < source.format.texCoordChannels; ++channel) {
        const uint32 at = source.format.UvAt(channel);
        const float* const a = source.attributes.Data() + corners[0] * stride + at;
        const float* const b = source.attributes.Data() + corners[1] * stride + at;
        const float* const c = source.attributes.Data() + corners[2] * stride + at;
        const float area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        bits |= (area >= 0.0f ? 1u : 0u) << channel;
    }

    return bits;
}

// 두 정점이 UV로 이어져 있다. 거울처럼 뒤집히는 곳은 값이 같아도 조각의 가장자리다.
bool SameUvs(const WorkMesh& work, uint32 left, uint32 right) noexcept {
    if (((work.kinds[left] ^ work.kinds[right]) >> WorkMirrorShift) != 0) {
        return false;
    }

    const usize stride = work.format.Stride();
    for (uint32 channel = 0; channel < work.format.texCoordChannels; ++channel) {
        const uint32 at = work.format.UvAt(channel);
        const float* const a = &work.attributes[left * stride + at];
        const float* const b = &work.attributes[right * stride + at];
        if (a[0] != b[0] || a[1] != b[1]) {
            return false;
        }
    }

    return true;
}

// uvSeamFlags와 hasUvSeams를 채운다. heads는 자리마다 마지막으로 만든 정점이고, previous는 같은
// 자리에 앞서 만든 정점이다.
Result<void> MarkUvSeams(Span<const uint32> heads, Span<const uint32> previous,
                         WorkMesh& work) noexcept {
    if (auto copied = work.uvSeamFlags.TryAppend(work.flags.View()); !copied) {
        return copied;
    }

    for (const uint32 head : heads) {
        bool seam = false;
        for (uint32 other = head; other != NoVertex && !seam; other = previous[other]) {
            seam = !SameUvs(work, head, other);
        }

        for (uint32 other = head; seam && other != NoVertex; other = previous[other]) {
            work.uvSeamFlags[other] |= MeshSimplifyVertexKeepSeam;
        }

        work.hasUvSeams = work.hasUvSeams || seam;
    }

    return Result<void>::Success();
}

} // namespace polyte_work_mesh

} // namespace

float TriangleArea(const Vec3& a, const Vec3& b, const Vec3& c) noexcept {
    return Cross(b - a, c - a).Length() * 0.5f;
}

uint32 TriangleSection(const WorkMesh& work, const uint32* corners) noexcept {
    const uint32 a = work.Section(corners[0]);
    const uint32 b = work.Section(corners[1]);
    const uint32 c = work.Section(corners[2]);
    return b == c ? b : a;
}

Result<void> BuildWorkMesh(const WorkSource& source, WorkMesh& work) noexcept {
    using polyte_work_mesh::NoVertex;
    work.format = source.format;
    work.positions.Clear();
    work.attributes.Clear();
    work.flags.Clear();
    work.uvSeamFlags.Clear();
    work.hasUvSeams = false;
    work.kinds.Clear();
    work.indices.Clear();
    Allocator& allocator = work.positions.GetAllocator();
    const usize vertices = source.positions.Size();
    const usize stride = source.format.Stride();
    // 위치 정점 → 그 위치에 마지막으로 만든 정점, 만든 정점 → 같은 위치에 앞서 만든 정점이다.
    Array<uint32> owners(allocator);
    Array<uint32> chain(allocator);
    Array<uint32> previous(allocator);
    if (!FillArray(owners, vertices, NoVertex) || !FillArray(chain, vertices, NoVertex) ||
        !work.indices.TryReserve(source.indices.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto found = FindSharedPositions(source.positions, owners.View()); !found) {
        return found;
    }

    for (usize triangle = 0; triangle * 3 < source.indices.Size(); ++triangle) {
        const uint32* const corners = &source.indices[triangle * 3];
        const uint32 places[3] = {owners[corners[0]], owners[corners[1]], owners[corners[2]]};
        if (places[0] == places[1] || places[1] == places[2] || places[2] == places[0]) {
            continue;
        }

        uint32 kind = source.triangleSections[triangle];
        if (source.splitMirroredUvs) {
            kind |= polyte_work_mesh::MirrorBits(source, corners) << WorkMirrorShift;
        }

        for (uint32 corner = 0; corner < 3; ++corner) {
            const uint32 place = places[corner];
            const float* const values = source.attributes.Data() + corners[corner] * stride;
            const uint8 locked =
                !source.locked.IsEmpty() && source.locked[corners[corner]] != 0 ? 1 : 0;
            uint32 same = chain[place];
            uint8 seam = 0;
            while (same != NoVertex) {
                const bool sameSection = ((work.kinds[same] ^ kind) & WorkSectionMask) == 0;
                seam = sameSection ? seam : MeshSimplifyVertexKeepSeam;
                if (work.kinds[same] == kind &&
                    platform::MemoryEquals(work.attributes.Data() + same * stride, values,
                                           stride * sizeof(float))) {
                    break;
                }

                same = previous[same];
            }

            if (same == NoVertex) {
                same = work.VertexCount();
                const uint8 flags =
                    static_cast<uint8>(seam | (locked != 0 ? MeshSimplifyVertexLocked : uint8{0}));
                if (!work.positions.TryPushBack(source.positions[place]) ||
                    !work.attributes.TryAppend(Span<const float>(values, stride)) ||
                    !work.flags.TryPushBack(flags) || !work.kinds.TryPushBack(kind) ||
                    !previous.TryPushBack(chain[place])) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                // 앞서 만든 정점도 이제 섹션 경계에 있다.
                for (uint32 other = chain[place]; seam != 0 && other != NoVertex;
                     other = previous[other]) {
                    work.flags[other] |= seam;
                }

                chain[place] = same;
            } else if (locked != 0) {
                work.flags[same] |= MeshSimplifyVertexLocked;
            }

            (void)work.indices.TryPushBack(same);
        }
    }

    return polyte_work_mesh::MarkUvSeams(chain.View(), previous.View(), work);
}

} // namespace rocks::polyte_build
