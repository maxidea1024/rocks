// 편집 메시의 삼각형을 구간으로 나누기다(Docs/Design/DynamicMesh 6.4절).
#include "DynamicMeshDrawLayout.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <WorldIntegration/Meshes/SceneMesh.h>

namespace rocks::detail {
namespace {

constexpr uint32 DrawUvChannels = static_cast<uint32>(SceneMeshDesc::MaxExtraUvs) + 1;

bool DrawsBefore(const DynamicMeshDrawSection& left, const DynamicMeshDrawSection& right) noexcept {
    return left.isSecondary != right.isSecondary ? right.isSecondary
                                                 : left.material < right.material;
}

} // namespace

bool FitsDrawBuffer(usize triangles, uint32 uvChannels) noexcept {
    const uint64 corners = uint64{triangles} * 3;
    return SceneMesh::BufferSize(corners, uvChannels, corners) <= NumericLimits<uint32>::Max();
}

Result<void> DynamicMeshDrawLayout::Build(const DynamicMesh& mesh,
                                          const DynamicMeshDrawOptions& options) noexcept {
    auto collected = Collect(mesh, options);
    if (!collected) {
        Clear();
    }

    return collected;
}

Result<void> DynamicMeshDrawLayout::Collect(const DynamicMesh& mesh,
                                            const DynamicMeshDrawOptions& options) noexcept {
    Clear();
    const MeshAttributes& attributes = mesh.Attributes();
    const uint32 layers = attributes.UvLayerCount();
    uvChannels_ = layers < 1 ? 1 : (layers < DrawUvChannels ? layers : DrawUvChannels);
    // 정점을 만들기 전에 본다. 다 만든 뒤에 거절하면 그 몇 배의 메모리를 쓴 뒤다.
    if (!FitsDrawBuffer(mesh.TriangleCount(), uvChannels_)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Allocator& allocator = triangles_.GetAllocator();
    if (auto resized = triangles_.TryResize(mesh.TriangleCount()); !resized) {
        return resized;
    }

    // 삼각형마다 구간의 번호다. 거르는 함수를 삼각형마다 한 번만 부른다.
    Array<uint32> owners(allocator);
    if (auto reserved = owners.TryReserve(mesh.TriangleCount()); !reserved) {
        return reserved;
    }

    HashMap<uint64, uint32> found(allocator);
    uint64 lastKey = 0;
    uint32 owner = InvalidMeshId;
    for (const uint32 triangle : mesh.Triangles()) {
        DynamicMeshDrawSection section;
        section.material =
            attributes.MaterialIds() == nullptr ? 0 : attributes.MaterialIds()->Get(triangle);
        section.isSecondary =
            options.isSecondary.IsBound() && options.isSecondary.Execute(mesh, triangle);
        // 이어진 삼각형은 거의 같은 구간이다.
        const uint64 key = (section.isSecondary ? uint64{1} << 32 : 0) | section.material;
        if (owner == InvalidMeshId || key != lastKey) {
            lastKey = key;
            if (const uint32* const known = found.Find(key); known != nullptr) {
                owner = *known;
            } else {
                owner = static_cast<uint32>(sections_.Size());
                if (auto added = found.InsertOrAssign(key, owner); !added) {
                    return Result<void>::Failure(added.Error());
                }

                if (auto added = sections_.TryPushBack(section); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }
        }

        ++sections_[owner].triangleCount;
        (void)owners.TryPushBack(owner);
    }

    // 처음 나온 차례의 구간 번호를 그리는 차례로 세우고, 구간마다 첫 자리를 정한다.
    Array<uint32> order(allocator);
    Array<uint32> next(allocator);
    if (auto resized = order.TryResize(sections_.Size()); !resized) {
        return resized;
    }

    if (auto resized = next.TryResize(sections_.Size()); !resized) {
        return resized;
    }

    for (uint32 index = 0; index < order.Size(); ++index) {
        order[index] = index;
    }

    algo::Sort(order.View(), [this](uint32 left, uint32 right) noexcept {
        return DrawsBefore(sections_[left], sections_[right]);
    });
    uint32 first = 0;
    for (const uint32 index : order) {
        sections_[index].firstTriangle = first;
        next[index] = first;
        first += sections_[index].triangleCount;
    }

    usize position = 0;
    for (const uint32 triangle : mesh.Triangles()) {
        triangles_[next[owners[position]]++] = triangle;
        ++position;
    }

    algo::Sort(sections_.View(), DrawsBefore);
    return Result<void>::Success();
}

bool DynamicMeshDrawLayout::IsSame(const DynamicMeshDrawLayout& other) const noexcept {
    if (uvChannels_ != other.uvChannels_ || triangles_.Size() != other.triangles_.Size() ||
        sections_.Size() != other.sections_.Size()) {
        return false;
    }

    for (usize index = 0; index < sections_.Size(); ++index) {
        if (!(sections_[index] == other.sections_[index])) {
            return false;
        }
    }

    return triangles_.IsEmpty() ||
           platform::MemoryEquals(triangles_.Data(), other.triangles_.Data(),
                                  triangles_.Size() * sizeof(uint32));
}

void DynamicMeshDrawLayout::Clear() noexcept {
    triangles_.Clear();
    sections_.Clear();
    uvChannels_ = 1;
}

} // namespace rocks::detail
