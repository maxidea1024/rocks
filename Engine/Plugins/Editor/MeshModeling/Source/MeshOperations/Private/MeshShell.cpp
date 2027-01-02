#include "MeshShell.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshAppendOffsets.h>
#include <DynamicMesh/MeshAttributes.h>
#include <DynamicMesh/MeshEdgeMerge.h>
#include <DynamicMesh/MeshEdgeMergeOptions.h>

namespace rocks {

namespace {

// 민 면의 경계 모서리 하나다. from에서 to로 도는 삼각형에 붙어 있다.
struct RimEdge {
    uint32 edge = InvalidMeshId;
    uint32 triangle = InvalidMeshId;
    uint32 from = InvalidMeshId;
    uint32 to = InvalidMeshId;
    bool used = false;
};

Result<void> Refused(MeshEditStatus status) noexcept {
    return Result<void>::Failure(ToErrorCode(status));
}

class ShellBuilder {
public:
    explicit ShellBuilder(DynamicMesh& mesh) noexcept
        : mesh_(mesh), rim_(mesh.GetAllocator()), startAt_(mesh.GetAllocator()),
          nextAt_(mesh.GetAllocator()), loop_(mesh.GetAllocator()), lengths_(mesh.GetAllocator()),
          near_(mesh.GetAllocator()), far_(mesh.GetAllocator()), strip_(mesh.GetAllocator()),
          groups_(mesh.GetAllocator()) {
    }

    Result<void> Build(const DynamicMesh& original, bool weld) noexcept {
        if (auto found = FindRim(); !found) {
            return found;
        }

        if (auto appended = mesh_.Append(original, offsets_); !appended) {
            return appended;
        }

        return weld ? Weld() : Join();
    }

private:
    Result<void> FindRim() noexcept {
        if (auto sized = startAt_.TryResize(mesh_.VertexIdLimit()); !sized) {
            return sized;
        }

        for (uint32& first : startAt_) {
            first = InvalidMeshId;
        }

        for (const uint32 edge : mesh_.Edges()) {
            if (!mesh_.IsBoundaryEdge(edge)) {
                continue;
            }

            RimEdge item;
            item.edge = edge;
            item.triangle = mesh_.EdgeTriangles(edge)[0];
            const MeshIndexTriple corners = mesh_.TriangleVertices(item.triangle);
            const MeshIndexTriple sides = mesh_.TriangleEdges(item.triangle);
            for (uint32 side = 0; side < 3; ++side) {
                if (sides[side] == edge) {
                    item.from = corners[side];
                    item.to = corners[(side + 1) % 3];
                }
            }

            if (auto pushed = rim_.TryPushBack(item); !pushed) {
                return pushed;
            }

            if (auto pushed = nextAt_.TryPushBack(startAt_[item.from]); !pushed) {
                return pushed;
            }

            startAt_[item.from] = static_cast<uint32>(rim_.Size() - 1);
        }

        return Result<void>::Success();
    }

    Result<void> Weld() noexcept {
        for (const RimEdge& item : rim_) {
            const uint32 other = item.edge + offsets_.edge;
            // 앞서 붙이면서 함께 붙은 모서리다.
            if (!mesh_.IsEdge(item.edge) || !mesh_.IsEdge(other) ||
                !mesh_.IsBoundaryEdge(item.edge) || !mesh_.IsBoundaryEdge(other)) {
                continue;
            }

            MeshEdgeMerge merge;
            const MeshEditStatus status = mesh_.MergeEdges(item.edge, other, 0.0, {}, merge);
            if (status == MeshEditStatus::OutOfMemory ||
                status == MeshEditStatus::TooManyElements) {
                return Refused(status);
            }
        }

        return Result<void>::Success();
    }

    Result<void> Join() noexcept {
        MeshAttributes& attributes = mesh_.Attributes();
        for (uint32 layer = 0; layer < attributes.GroupLayerCount(); ++layer) {
            uint32 highest = 0;
            for (const uint32 triangle : mesh_.Triangles()) {
                highest = math::Max(highest, attributes.GroupLayer(layer)->Get(triangle));
            }

            if (auto pushed = groups_.TryPushBack(highest + 1); !pushed) {
                return pushed;
            }
        }

        for (uint32 first = 0; first < rim_.Size(); ++first) {
            if (rim_[first].used) {
                continue;
            }

            if (auto walked = Walk(first); !walked) {
                return walked;
            }

            if (auto added = AddStrip(); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // first에서 이어지는 경계를 따라 loop_에 모은다. 경계가 만나는 정점에서는 남은 것 하나를
    // 고른다.
    Result<void> Walk(uint32 first) noexcept {
        loop_.Clear();
        uint32 index = first;
        while (index != InvalidMeshId) {
            rim_[index].used = true;
            if (auto pushed = loop_.TryPushBack(index); !pushed) {
                return pushed;
            }

            if (rim_[index].to == rim_[first].from) {
                break;
            }

            index = startAt_[rim_[index].to];
            while (index != InvalidMeshId && rim_[index].used) {
                index = nextAt_[index];
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddStrip() noexcept {
        strip_.Clear();
        for (const uint32 index : loop_) {
            const RimEdge& item = rim_[index];
            const uint32 from = item.from + offsets_.vertex;
            const uint32 to = item.to + offsets_.vertex;
            // 민 면은 from에서 to로, 사본은 to에서 from으로 돈다. 띠는 그 반대로 돌아야 한다.
            for (const MeshIndexTriple& corners : {MeshIndexTriple{{item.to, item.from, from}},
                                                   MeshIndexTriple{{item.to, from, to}}}) {
                uint32 triangle = InvalidMeshId;
                if (const auto status = mesh_.AddTriangle(corners, triangle);
                    status != MeshEditStatus::Ok) {
                    return Refused(status);
                }

                if (auto pushed = strip_.TryPushBack(triangle); !pushed) {
                    return pushed;
                }

                CopyFaceValues(item, triangle);
            }
        }

        if (MeshNormalOverlay* normals = mesh_.Attributes().Normals(); normals != nullptr) {
            // 값은 부르는 쪽이 다시 센다.
            if (auto set = SetStripLayer(
                    *normals, true, [](uint32, bool) noexcept { return Vec3(0.0f, 0.0f, 1.0f); });
                !set) {
                return set;
            }
        }

        return AddStripUvs();
    }

    // 붙은 면의 머티리얼과 색, 새 묶음이다.
    void CopyFaceValues(const RimEdge& item, uint32 triangle) noexcept {
        MeshAttributes& attributes = mesh_.Attributes();
        if (MeshTriangleLayer* materials = attributes.MaterialIds(); materials != nullptr) {
            (void)materials->Set(triangle, materials->Get(item.triangle));
        }

        for (uint32 layer = 0; layer < groups_.Size(); ++layer) {
            (void)attributes.GroupLayer(layer)->Set(triangle, groups_[layer]);
        }

        MeshColorOverlay* colors = attributes.Colors();
        const uint32 copied = item.triangle + offsets_.triangle;
        if (colors == nullptr || !colors->IsTriangleSet(item.triangle) ||
            !colors->IsTriangleSet(copied)) {
            return;
        }

        const MeshIndexTriple corners = mesh_.TriangleVertices(triangle);
        MeshIndexTriple elements;
        for (uint32 corner = 0; corner < 3; ++corner) {
            const bool moved = corners[corner] < offsets_.vertex;
            elements[corner] = colors->ElementAt(moved ? item.triangle : copied, corners[corner]);
        }

        (void)colors->SetTriangle(triangle, elements);
    }

    // 띠의 코너 값을 이어진 원소로 만든다. value(차례, 사본 쪽인가)가 자리마다의 값이다. closed면
    // 마지막 자리가 첫 자리의 원소를 쓴다.
    template <typename Overlay, typename Value>
    Result<void> SetStripLayer(Overlay& layer, bool closed, const Value& value) noexcept {
        near_.Clear();
        far_.Clear();
        const uint32 count = static_cast<uint32>(loop_.Size());
        const bool loops = rim_[loop_[count - 1]].to == rim_[loop_[0]].from;
        const uint32 rows = closed && loops ? count : count + 1;
        for (uint32 row = 0; row < rows; ++row) {
            for (Array<uint32>* side : {&near_, &far_}) {
                auto added = layer.AddElement(value(row, side == &far_));
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }

                if (auto pushed = side->TryPushBack(added.Value()); !pushed) {
                    return pushed;
                }
            }
        }

        for (uint32 quad = 0; quad < count; ++quad) {
            const uint32 end = (quad + 1) % rows;
            const MeshIndexTriple elements[2] = {{{near_[end], near_[quad], far_[quad]}},
                                                 {{near_[end], far_[quad], far_[end]}}};
            for (uint32 half = 0; half < 2; ++half) {
                if (const auto status = layer.SetTriangle(strip_[quad * 2 + half], elements[half]);
                    status != MeshEditStatus::Ok) {
                    return Refused(status);
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddStripUvs() noexcept {
        MeshAttributes& attributes = mesh_.Attributes();
        if (attributes.UvLayerCount() == 0) {
            return Result<void>::Success();
        }

        // 띠의 가운데를 따라 잰 길이와 평균 너비다.
        lengths_.Clear();
        double length = 0.0;
        double width = 0.0;
        if (auto pushed = lengths_.TryPushBack(0.0); !pushed) {
            return pushed;
        }

        for (const uint32 index : loop_) {
            const RimEdge& item = rim_[index];
            length += Distance(Middle(item.from), Middle(item.to));
            width +=
                Distance(mesh_.Position(item.from), mesh_.Position(item.from + offsets_.vertex));
            if (auto pushed = lengths_.TryPushBack(length); !pushed) {
                return pushed;
            }
        }

        width /= static_cast<double>(loop_.Size());
        for (uint32 layer = 0; layer < attributes.UvLayerCount(); ++layer) {
            MeshUvOverlay& uvs = *attributes.UvLayer(layer);
            const double scale = UvScale(uvs);
            if (auto set =
                    SetStripLayer(uvs, false,
                                  [&](uint32 row, bool far) noexcept {
                                      return Vec2(static_cast<float>(lengths_[row] * scale),
                                                  far ? static_cast<float>(width * scale) : 0.0f);
                                  });
                !set) {
                return set;
            }
        }

        return Result<void>::Success();
    }

    Vec3d Middle(uint32 vertex) const noexcept {
        return (mesh_.Position(vertex) + mesh_.Position(vertex + offsets_.vertex)) * 0.5;
    }

    // 경계에 붙은 삼각형에서 길이 1이 UV로 얼마인지의 평균이다.
    double UvScale(const MeshUvOverlay& uvs) const noexcept {
        double sum = 0.0;
        uint32 count = 0;
        for (const uint32 index : loop_) {
            for (const uint32 triangle :
                 {rim_[index].triangle, rim_[index].triangle + offsets_.triangle}) {
                if (!uvs.IsTriangleSet(triangle)) {
                    continue;
                }

                const MeshIndexTriple corners = mesh_.TriangleVertices(triangle);
                const MeshIndexTriple elements = uvs.TriangleElements(triangle);
                for (uint32 corner = 0; corner < 3; ++corner) {
                    const uint32 next = (corner + 1) % 3;
                    const double edge =
                        Distance(mesh_.Position(corners[corner]), mesh_.Position(corners[next]));
                    if (edge > 0.0) {
                        sum += static_cast<double>(
                                   (uvs.GetValue(elements[next]) - uvs.GetValue(elements[corner]))
                                       .Length()) /
                               edge;
                        ++count;
                    }
                }
            }
        }

        return sum > 0.0 ? sum / static_cast<double>(count) : 1.0;
    }

    DynamicMesh& mesh_;
    MeshAppendOffsets offsets_;
    Array<RimEdge> rim_;
    // 정점에서 나가는 첫 경계와, 같은 정점의 다음 경계다.
    Array<uint32> startAt_;
    Array<uint32> nextAt_;
    // 지금 잇는 경계다(rim_의 번호).
    Array<uint32> loop_;
    Array<double> lengths_;
    Array<uint32> near_;
    Array<uint32> far_;
    Array<uint32> strip_;
    // 층마다 띠의 묶음 번호다.
    Array<uint32> groups_;
};

} // namespace

Result<void> CloseMeshShell(DynamicMesh& moved, const DynamicMesh& original, bool weld) noexcept {
    return ShellBuilder(moved).Build(original, weld);
}

} // namespace rocks
