#include "ExtractBentMeshes.h"

#include "../Fingerprint/BakeFingerprints.h"
#include "ExtractGameLane.h"
#include "ExtractParallel.h"

#include <AssetNugget/NuggetKey.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Optional.h>
#include <World/World.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

// 스플라인으로 휜 메시를 만든다(Docs/Design/Ignis 14.8.8절). 자리와 방향의 식은 런타임
// 컴포넌트와 같은 SplineMeshCurve다.
namespace rocks::bake_extract {

namespace extract_bent_meshes {

namespace {

constexpr usize TriangleCorners = 3;

// 휠 메시 하나다.
struct BentMesh {
    // ExtractState::meshes 번호다.
    uint32 mesh = 0;
    SplineMeshCurve curve;
};

struct BendTask {
    uint32 bent = 0;
    uint32 lod = 0;
};

MeshBuildBounds BoundsOf(const Array<Vec3>& positions) noexcept {
    MeshBuildBounds bounds;
    if (positions.IsEmpty()) {
        return bounds;
    }

    bounds.boxMin = Vec3d(positions[0]);
    bounds.boxMax = bounds.boxMin;
    for (const Vec3& position : positions) {
        bounds.boxMin = ComponentMin(bounds.boxMin, Vec3d(position));
        bounds.boxMax = ComponentMax(bounds.boxMax, Vec3d(position));
    }

    const Vec3d center = (bounds.boxMin + bounds.boxMax) * 0.5;
    double squared = 0.0;
    for (const Vec3& position : positions) {
        squared = math::Max(squared, (Vec3d(position) - center).LengthSquared());
    }

    bounds.sphereRadius = math::Sqrt(squared);
    return bounds;
}

ComponentBounds ToComponentBounds(const MeshBuildBounds& bounds) noexcept {
    ComponentBounds box;
    box.origin = (bounds.boxMin + bounds.boxMax) * 0.5;
    box.boxExtent = (bounds.boxMax - bounds.boxMin) * 0.5;
    box.sphereRadius = bounds.sphereRadius;
    return box;
}

// 컴포넌트의 곡선이다. 런타임처럼 단면은 메시의 경계(확장 포함), 맞춤은 LOD 0 정점의 상자다.
Result<SplineMeshCurve> CurveOf(ExtractState& state, const MeshComponent& component) noexcept {
    const StaticMeshBuildResult& lod = state.meshes[component.mesh].lods[0];
    const ComponentBounds mesh = ToComponentBounds(lod.bounds);
    const ComponentBounds source = ToComponentBounds(BoundsOf(lod.positions));
    Optional<SplineMeshCurve> curve;
    auto read = state.lane.Run(ExtractJobKind::ReadBentMesh, [&](ExtractGame& game) noexcept {
        auto found = game.world.With<SplineMeshComponent>(
            component.component,
            [&](SplineMeshComponent& value) noexcept { return value.CurveFor(mesh, source); });
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        curve = found.Value();
        return Result<void>::Success();
    });
    return read ? Result<SplineMeshCurve>::Success(curve.Value())
                : Result<SplineMeshCurve>::Failure(read.Error());
}

// 단위 벡터로 맞춘 휜 방향이다. 길이가 없으면(소스가 0 벡터이거나 단면이 한 점으로 준 자리) 0이다.
Vec3 BendDirection(const SplineMeshCurve& curve, double distance, const Vec3& direction) noexcept {
    constexpr double MinSquaredLength = 1.0e-8;
    const Vec3d bent = curve.DeformDirection(distance, Vec3d(direction));
    const double squared = bent.LengthSquared();
    return squared < MinSquaredLength ? Vec3() : Vec3(bent * (1.0 / math::Sqrt(squared)));
}

double ForwardOf(const Vec3& position, SplineMeshAxis axis) noexcept {
    const float value = axis == SplineMeshAxis::X
                            ? position.x
                            : (axis == SplineMeshAxis::Y ? position.y : position.z);
    return static_cast<double>(value);
}

// source를 curve로 휘어 out을 채운다. UV, 색, 섹션은 그대로다.
Result<void> BendLod(const SplineMeshCurve& curve, const StaticMeshBuildResult& source,
                     StaticMeshBuildResult& out) noexcept {
    const usize vertices = source.positions.Size();
    if (!out.positions.TryReserve(vertices) || !out.normals.TryReserve(vertices) ||
        !out.tangents.TryReserve(vertices) || !out.binormalSigns.TryReserve(vertices) ||
        !out.texCoords.TryAppend(source.texCoords.View()) ||
        !out.colors.TryAppend(source.colors.View()) ||
        !out.indices.TryAppend(source.indices.View()) ||
        !out.sections.TryAppend(source.sections.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.texCoordChannels = source.texCoordChannels;
    const SplineMeshAxis axis = curve.ForwardAxis();
    for (usize vertex = 0; vertex < vertices; ++vertex) {
        const Vec3& position = source.positions[vertex];
        const double distance = ForwardOf(position, axis);
        const float sign = curve.IsMirroredAt(distance) ? -1.0f : 1.0f;
        (void)out.positions.TryPushBack(Vec3(curve.DeformPoint(Vec3d(position))));
        (void)out.normals.TryPushBack(BendDirection(curve, distance, source.normals[vertex]));
        (void)out.tangents.TryPushBack(BendDirection(curve, distance, source.tangents[vertex]));
        (void)out.binormalSigns.TryPushBack(source.binormalSigns[vertex] * sign);
    }

    // 거울상인 자리의 삼각형은 순서를 바꿔야 바깥이 앞면으로 남는다(충돌의 BendTriangleMesh와
    // 같다).
    for (usize first = 0; first + TriangleCorners <= out.indices.Size(); first += TriangleCorners) {
        double forward = 0.0;
        for (usize corner = 0; corner < TriangleCorners; ++corner) {
            forward += ForwardOf(source.positions[source.indices[first + corner]], axis);
        }

        if (curve.IsMirroredAt(forward / static_cast<double>(TriangleCorners))) {
            const uint32 second = out.indices[first + 1];
            out.indices[first + 1] = out.indices[first + 2];
            out.indices[first + 2] = second;
        }
    }

    out.bounds = BoundsOf(out.positions);
    return Result<void>::Success();
}

// 곧은 메시에서 휜 모양의 원소를 만들고 번호를 돌려준다. 정점은 비어 있다(BendLod가 채운다).
Result<uint32> AddBentMesh(ExtractState& state, uint32 straight, const ContentHash& shapeKey,
                           const SplineMeshCurve& curve) noexcept {
    using Out = Result<uint32>;
    MeshAsset bent(state.allocator);
    const MeshAsset& source = state.meshes[straight];
    bent.asset = source.asset;
    bent.skyOnly = source.skyOnly;
    bent.shapeKey = shapeKey;
    bent.straightMesh = straight;
    ContentHasher hasher;
    curve.HashDeform(hasher);
    bent.curveHash = hasher.Finish();
    bent.usable = true;
    bent.resolution = source.resolution;
    bent.lightmapChannel = source.lightmapChannel;
    bent.adjusted = source.adjusted;
    bent.shareLods = source.shareLods;
    bent.firstUser = source.firstUser;
    bent.firstUserKey = source.firstUserKey;
    bent.hasUser = source.hasUser;
    bent.firstLightmapUser = source.firstLightmapUser;
    bent.firstLightmapUserKey = source.firstLightmapUserKey;
    bent.hasLightmapUser = source.hasLightmapUser;
    if (!bent.slotMaterials.TryAppend(source.slotMaterials.View()) ||
        !bent.checks.TryAppend(source.checks.View()) ||
        !bent.checkNeeded.TryAppend(source.checkNeeded.View()) ||
        !bent.lodMismatch.TryAppend(source.lodMismatch.View()) ||
        !bent.lods.TryReserve(source.lods.Size())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (usize lod = 0; lod < source.lods.Size(); ++lod) {
        (void)bent.lods.TryEmplaceBack(state.allocator);
    }

    const ComponentBounds box = curve.DeformBounds();
    bent.materialBounds.boxMin = box.origin - box.boxExtent;
    bent.materialBounds.boxMax = box.origin + box.boxExtent;
    bent.materialBounds.sphereRadius = box.sphereRadius;

    const auto number = static_cast<uint32>(state.meshes.Size());
    if (auto pushed = state.meshes.TryPushBack(Move(bent)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(number);
}

// 메시와 모양이 같은 컴포넌트를 묶는 열쇠다. 다른 에셋이 같은 소스를 쓸 수 있어 번호도 넣는다.
Result<ContentHash> SharingKey(uint32 straight, const ContentHash& shapeKey) noexcept {
    NuggetKeyWriter writer;
    writer.WriteU32(straight);
    writer.WriteDigest(shapeKey);
    return writer.Finish();
}

// component를 휜 메시로 바꾼다. 처음 보는 모양이면 bent에 넣는다.
Result<void> UseBentMesh(ExtractState& state, MeshComponent& component,
                         HashMap<ContentHash, uint32, SeededHash<ContentHash>>& known,
                         Array<BentMesh>& bent) noexcept {
    auto shapeKey = BentMeshShapeKey(state.meshes[component.mesh].shapeKey, component.bend);
    if (!shapeKey) {
        return Result<void>::Failure(shapeKey.Error());
    }

    auto key = SharingKey(component.mesh, shapeKey.Value());
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    if (const uint32* found = known.Find(key.Value()); found != nullptr) {
        component.mesh = *found;
        return Result<void>::Success();
    }

    auto curve = CurveOf(state, component);
    if (!curve) {
        return Result<void>::Failure(curve.Error());
    }

    auto added = AddBentMesh(state, component.mesh, shapeKey.Value(), curve.Value());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    component.mesh = added.Value();
    if (auto kept = known.Insert(key.Value(), added.Value()); !kept) {
        return Result<void>::Failure(kept.Error());
    }

    return bent.TryPushBack(BentMesh{added.Value(), curve.Value()});
}

} // namespace

} // namespace extract_bent_meshes

Result<void> BendMeshes(ExtractState& state) noexcept {
    using namespace extract_bent_meshes;
    Array<BentMesh> bent(state.allocator);
    HashMap<ContentHash, uint32, SeededHash<ContentHash>> known(state.allocator);
    for (MeshComponent& component : state.meshComponents) {
        if (component.bend == ContentHash{} || !state.meshes[component.mesh].usable) {
            continue;
        }

        if (auto used = UseBentMesh(state, component, known, bent); !used) {
            return used;
        }
    }

    Array<BendTask> tasks(state.allocator);
    for (uint32 number = 0; number < bent.Size(); ++number) {
        for (uint32 lod = 0; lod < state.meshes[bent[number].mesh].lods.Size(); ++lod) {
            if (auto pushed = tasks.TryPushBack(BendTask{number, lod}); !pushed) {
                return pushed;
            }
        }
    }

    return RunExtractTasks(state, tasks.Size(), [&](usize index) noexcept {
        const BendTask& task = tasks[index];
        const BentMesh& item = bent[task.bent];
        MeshAsset& mesh = state.meshes[item.mesh];
        auto made = BendLod(item.curve, state.meshes[mesh.straightMesh].lods[task.lod],
                            mesh.lods[task.lod]);
        return made ? ErrorCode::None : made.Error();
    });
}

} // namespace rocks::bake_extract
