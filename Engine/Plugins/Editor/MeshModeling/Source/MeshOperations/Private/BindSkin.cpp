#include "BoneFans.h"
#include "MeshVertexMath.h"
#include "SkinVoxels.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshAttributes.h>
#include <MeshOperations/BindSkin.h>
#include <MeshOperations/MeshOperationStop.h>

namespace rocks {

namespace bind_skin_file {

// 본 바로 위의 정점도 나눌 수 있게 하는 가장 작은 거리다(UE_KINDA_SMALL_NUMBER).
constexpr double SmallestDistance = 1.0e-4;
// 곧은 거리를 잴 때 정점을 이만큼 볼 때마다 그만둘지 묻는다.
constexpr uint32 StopInterval = 256;

// 정점이 따를 수 있는 본 하나다.
struct Influence {
    double weight = 0.0;
    uint16 bone = 0;
};

// 정점마다 무게가 큰 본을 정해진 수만큼 모은다. 같은 무게면 번호가 작은 본이 앞이다.
class InfluenceTable {
public:
    InfluenceTable(Allocator& allocator, uint32 perVertex) noexcept
        : items_(allocator), perVertex_(perVertex) {
    }

    Result<void> Resize(uint32 vertices) noexcept {
        return items_.TryResize(usize{vertices} * perVertex_);
    }

    // 본은 번호 차례로 더한다.
    void Add(uint32 vertex, uint16 bone, double weight) noexcept {
        Influence* const items = items_.Data() + usize{vertex} * perVertex_;
        uint32 at = perVertex_;
        while (at > 0 && weight > items[at - 1].weight) {
            --at;
        }

        if (at == perVertex_) {
            return;
        }

        for (uint32 index = perVertex_ - 1; index > at; --index) {
            items[index] = items[index - 1];
        }

        items[at] = {weight, bone};
    }

    void Clear(uint32 vertex) noexcept {
        for (uint32 index = 0; index < perVertex_; ++index) {
            items_[usize{vertex} * perVertex_ + index] = {};
        }
    }

    // 모은 본이 없으면 루트만 따른다.
    MeshBoneWeights WeightsOf(uint32 vertex) const noexcept {
        const Influence* const items = items_.Data() + usize{vertex} * perVertex_;
        double total = 0.0;
        for (uint32 index = 0; index < perVertex_; ++index) {
            total += items[index].weight;
        }

        if (!(total > 0.0)) {
            const MeshBoneWeight root{0, MeshBoneWeights::Total};
            return MeshBoneWeights::From({&root, 1});
        }

        MeshBoneWeight weights[MeshBoneWeights::MaxCount];
        for (uint32 index = 0; index < perVertex_; ++index) {
            const double share = items[index].weight / total;
            weights[index] = {items[index].bone,
                              static_cast<uint16>(share * MeshBoneWeights::Total + 0.5)};
        }

        return MeshBoneWeights::From({weights, perVertex_});
    }

private:
    Array<Influence> items_;
    uint32 perVertex_ = 1;
};

// distance는 메시 상자의 대각선에 견준 거리다.
double WeightAt(double distance, double stiffness) noexcept {
    const double length = math::Max(distance, SmallestDistance);
    const double stiffened = (1.0 - stiffness) * length + stiffness * length * length;
    const double weight = 1.0 / stiffened;
    return weight * weight;
}

Vec3d ExtentOf(const DynamicMesh& mesh) noexcept {
    constexpr double Largest = NumericLimits<double>::Max();
    Vec3d low(Largest, Largest, Largest);
    Vec3d high(-Largest, -Largest, -Largest);
    for (const uint32 vertex : mesh.Vertices()) {
        const Vec3d position = mesh.Position(vertex);
        low = Vec3d(math::Min(low.x, position.x), math::Min(low.y, position.y),
                    math::Min(low.z, position.z));
        high = Vec3d(math::Max(high.x, position.x), math::Max(high.y, position.y),
                     math::Max(high.z, position.z));
    }

    return high - low;
}

// 끝 본은 하나만 따를 때 쓰지 않는다.
bool IsUsed(const BoneFans& fans, const MeshBindSettings& settings, uint32 bone) noexcept {
    return settings.maxInfluences > 1 || !fans.IsEnd(bone);
}

// 곧은 거리로 무게를 모은다.
void AddDirectWeights(const DynamicMesh& mesh, const BoneFans& fans,
                      const MeshBindSettings& settings, double diagonal, uint32 vertex,
                      InfluenceTable& table) noexcept {
    const Vec3d position = mesh.Position(vertex);
    for (uint32 bone = 0; bone < fans.Count(); ++bone) {
        if (IsUsed(fans, settings, bone)) {
            table.Add(vertex, static_cast<uint16>(bone),
                      WeightAt(fans.Distance(bone, position) / diagonal, settings.stiffness));
        }
    }
}

// 메시 안을 지나는 거리로 무게를 모은다. 어느 본도 닿지 못한 정점(떨어진 조각)은 곧은 거리를 쓴다.
Result<void> AddVoxelWeights(const DynamicMesh& mesh, const BoneFans& fans,
                             const MeshBindSettings& settings, double diagonal,
                             const MeshOperationStop& stop, InfluenceTable& table) noexcept {
    Allocator& allocator = mesh.GetAllocator();
    Array<Vec3d> positions(allocator);
    if (auto read = mesh_vertex_math::ReadPositions(mesh, positions); !read) {
        return read;
    }

    SkinVoxels voxels(allocator);
    auto built = voxels.Build(mesh, positions.View(), settings.voxelResolution, stop);
    if (!built || stop.IsRequested()) {
        return built;
    }

    Array<float> distances(allocator);
    if (auto sized = distances.TryResize(voxels.SlotCount()); !sized) {
        return sized;
    }

    Array<uint8> reached(allocator);
    if (auto sized = reached.TryResize(mesh.VertexIdLimit()); !sized) {
        return sized;
    }

    const float farthest = static_cast<float>(diagonal);
    for (uint32 bone = 0; bone < fans.Count(); ++bone) {
        if (!IsUsed(fans, settings, bone)) {
            continue;
        }

        voxels.Spread(fans.Start(bone), fans.Ends(bone), farthest, distances.View(), stop);
        if (stop.IsRequested()) {
            return Result<void>::Success();
        }

        for (const uint32 vertex : mesh.Vertices()) {
            // 정점이 든 칸은 늘 번호가 있다.
            const uint32 slot = voxels.SlotOf(positions[vertex]);
            reached[vertex] |= distances[slot] < farthest ? 1 : 0;
            const double distance = static_cast<double>(distances[slot]) +
                                    Distance(voxels.Center(slot), positions[vertex]);
            table.Add(vertex, static_cast<uint16>(bone),
                      WeightAt(distance / diagonal, settings.stiffness));
        }
    }

    for (const uint32 vertex : mesh.Vertices()) {
        if (reached[vertex] == 0) {
            table.Clear(vertex);
            AddDirectWeights(mesh, fans, settings, diagonal, vertex, table);
        }
    }

    return Result<void>::Success();
}

} // namespace bind_skin_file

using namespace bind_skin_file;

Result<void> BindSkin(DynamicMesh& mesh, Span<const MeshBindBone> bones,
                      const MeshBindSettings& settings, const MeshOperationStop& stop) noexcept {
    if (!(settings.stiffness >= 0.0 && settings.stiffness <= 1.0) || settings.maxInfluences == 0 ||
        settings.maxInfluences > MeshBoneWeights::MaxCount || settings.voxelResolution == 0 ||
        settings.voxelResolution > MeshBindSettings::MaxVoxelResolution) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = mesh.GetAllocator();
    BoneFans fans(allocator);
    if (auto built = fans.Build(bones); !built) {
        return built;
    }

    InfluenceTable table(allocator, settings.maxInfluences);
    if (auto sized = table.Resize(mesh.VertexIdLimit()); !sized) {
        return sized;
    }

    // 크기가 없는 메시는 나눌 칸도 견줄 대각선도 없다.
    const double length = mesh.VertexCount() > 0 ? ExtentOf(mesh).Length() : 0.0;
    const double diagonal = length > 0.0 ? length : 1.0;
    if (settings.type == MeshBindType::GeodesicVoxel && length > 0.0) {
        auto added = AddVoxelWeights(mesh, fans, settings, diagonal, stop, table);
        if (!added) {
            return added;
        }
    } else {
        uint32 seen = 0;
        for (const uint32 vertex : mesh.Vertices()) {
            if (seen++ % StopInterval == 0 && stop.IsRequested()) {
                break;
            }

            AddDirectWeights(mesh, fans, settings, diagonal, vertex, table);
        }
    }

    if (stop.IsRequested()) {
        return Result<void>::Success();
    }

    auto layer = mesh.Attributes().AddSkinLayer(StringView{});
    if (!layer) {
        return Result<void>::Failure(layer.Error());
    }

    MeshSkinLayer& weights = *mesh.Attributes().SkinLayer(layer.Value());
    for (const uint32 vertex : mesh.Vertices()) {
        (void)weights.Set(vertex, table.WeightsOf(vertex));
    }

    return Result<void>::Success();
}

} // namespace rocks
