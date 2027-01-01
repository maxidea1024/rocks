#include "ExtractBentMeshes.h"

#include "../Fingerprint/BakeFingerprints.h"
#include "Cache/BakeExtractCache.h"
#include "Cache/ExtractKeys.h"
#include "Cache/NoteRead.h"
#include "ExtractGameLane.h"
#include "ExtractParallel.h"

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

// 컴포넌트의 곡선이다. 런타임처럼 단면은 메시의 경계(확장 포함), 맞춤은 확장 없는 경계다. 둘 다
// 쿠킹한 상자와 같다.
Result<SplineMeshCurve> CurveOf(ExtractState& state, const MeshComponent& component) noexcept {
    const MeshAsset& straight = state.meshes[component.mesh];
    const ComponentBounds mesh = ToComponentBounds(straight.materialBounds);
    const ComponentBounds source = ToComponentBounds(straight.lods[0].bounds);
    Optional<SplineMeshCurve> curve;
    auto read = state.lane.Run(ExtractJobKind::ReadBentMesh, [&](ExtractGame& game) noexcept {
        auto found = game.world.With<SplineMeshComponent>(
            component.component,
            [&](SplineMeshComponent& value) noexcept { return value.CurveFor(mesh, source); });
        if (!found) {
            return Result<void>::Failure(ListedObjectError(found.Error()));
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

// 곡선이 정하는 값이다. 정점은 비어 있다(BendLod가 채운다).
Result<BentMeshBuild> StartBentMesh(ExtractState& state, uint32 straight,
                                    const SplineMeshCurve& curve) noexcept {
    using Out = Result<BentMeshBuild>;
    BentMeshBuild bent(state.allocator);
    ContentHasher hasher;
    curve.HashDeform(hasher);
    bent.curveHash = hasher.Finish();
    const ComponentBounds box = curve.DeformBounds();
    bent.materialBounds.boxMin = box.origin - box.boxExtent;
    bent.materialBounds.boxMax = box.origin + box.boxExtent;
    bent.materialBounds.sphereRadius = box.sphereRadius;
    const usize lodCount = state.meshes[straight].lods.Size();
    if (!bent.lods.TryReserve(lodCount)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (usize lod = 0; lod < lodCount; ++lod) {
        (void)bent.lods.TryEmplaceBack(state.allocator);
    }

    return Out::Success(Move(bent));
}

// 곧은 메시에서 휜 모양의 원소를 만들고 번호를 돌려준다.
Result<uint32> AddBentMesh(ExtractState& state, uint32 straight, const ContentHash& shapeKey,
                           BentMeshBuild&& built) noexcept {
    using Out = Result<uint32>;
    MeshAsset bent(state.allocator);
    const MeshAsset& source = state.meshes[straight];
    bent.asset = source.asset;
    bent.skyOnly = source.skyOnly;
    bent.shapeKey = shapeKey;
    bent.uvKey = source.uvKey;
    bent.straightMesh = straight;
    bent.curveHash = built.curveHash;
    bent.lods = Move(built.lods);
    bent.isAssembly = source.isAssembly;
    bent.materialBounds = built.materialBounds;
    bent.hasBoundsExtension = source.hasBoundsExtension;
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
        !bent.dependencies.TryAppend(source.dependencies.View())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const auto number = static_cast<uint32>(state.meshes.Size());
    if (auto pushed = state.meshes.TryPushBack(Move(bent)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(number);
}

// component를 휜 메시로 바꾼다. 처음 보는 모양이면 bent에 넣는다.
Result<void> UseBentMesh(ExtractState& state, MeshComponent& component,
                         HashMap<ContentHash, uint32, SeededHash<ContentHash>>& known,
                         Array<BentMesh>& bent) noexcept {
    const MeshAsset& straight = state.meshes[component.mesh];
    auto shapeKey = BentMeshShapeKey(straight.shapeKey, component.bend);
    if (!shapeKey) {
        return Result<void>::Failure(shapeKey.Error());
    }

    auto key = BentMeshKey(straight.asset, shapeKey.Value());
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    if (const uint32* found = known.Find(key.Value()); found != nullptr) {
        component.mesh = *found;
        return Result<void>::Success();
    }

    // 간직한 것이 있으면 곡선도 읽지 않는다. 기댄 에셋은 곧은 메시가 이미 적었다.
    Optional<BentMeshBuild> built;
    if (state.cache != nullptr) {
        built = state.cache->bentMeshes.Take(key.Value());
    }

    Optional<SplineMeshCurve> curve;
    if (!built.HasValue()) {
        auto read = CurveOf(state, component);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        curve = read.Value();
        auto started = StartBentMesh(state, component.mesh, curve.Value());
        if (!started) {
            return Result<void>::Failure(started.Error());
        }

        built.Emplace(Move(started.Value()));
    }

    auto added = AddBentMesh(state, component.mesh, shapeKey.Value(), Move(built.Value()));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    component.mesh = added.Value();
    if (auto inserted = known.Insert(key.Value(), added.Value()); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    if (!curve.HasValue()) {
        state.meshes[added.Value()].isComplete = true;
        return Result<void>::Success();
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

    if (state.cache != nullptr) {
        // 꺼내지 않은 것은 이 장면에 없는 모양이다. 스플라인을 끄는 동안 쌓이지 않게 버린다.
        state.cache->bentMeshes.Clear();
    }

    Array<BendTask> tasks(state.allocator);
    for (uint32 number = 0; number < bent.Size(); ++number) {
        for (uint32 lod = 0; lod < state.meshes[bent[number].mesh].lods.Size(); ++lod) {
            if (auto pushed = tasks.TryPushBack(BendTask{number, lod}); !pushed) {
                return pushed;
            }
        }
    }

    auto ran = RunExtractTasks(state, tasks.Size(), [&](usize index) noexcept {
        const BendTask& task = tasks[index];
        const BentMesh& item = bent[task.bent];
        MeshAsset& mesh = state.meshes[item.mesh];
        auto made = BendLod(item.curve, state.meshes[mesh.straightMesh].lods[task.lod],
                            mesh.lods[task.lod]);
        return made ? ErrorCode::None : made.Error();
    });
    if (!ran) {
        return ran;
    }

    for (const BentMesh& item : bent) {
        state.meshes[item.mesh].isComplete = true;
    }

    if (state.cache != nullptr) {
        state.cache->made.bentMeshes = static_cast<uint32>(bent.Size());
    }

    return ran;
}

} // namespace rocks::bake_extract
