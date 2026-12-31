#include "MeshPolyteSettings.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <PolyteBuild/PolyteCut.h>

#include "MeshPolyteBuild.h"

namespace rocks::mesh_cook {

namespace {

namespace mesh_polyte_settings {

// 광선은 16개씩 묶어 쏜다.
constexpr uint32 VoxelRayPacket = 16;
constexpr uint32 VoxelMaxRays = 1024;

// 대체 메시는 삼각형뿐이므로 Voxelize에서도 넓이를 지킨다(10.5절).
bool FallbackKeepsArea(const VirtualGeometrySettings& settings) noexcept {
    return settings.shapePreservation != VirtualGeometryShapePreservation::None;
}

// 삼각형 수의 percent(0–1)만큼이다. 붙임을 센 수는 32 bit를 넘을 수 있다.
uint32 ShareOf(uint64 triangles, float percent) noexcept {
    const double share =
        static_cast<double>(triangles) * static_cast<double>(math::Clamp(percent, 0.0f, 1.0f));
    return static_cast<uint32>(math::Min(share, static_cast<double>(NumericLimits<uint32>::Max())));
}

bool TrimsHierarchy(const VirtualGeometrySettings& settings) noexcept {
    return settings.keepPercentTriangles < 1.0f || settings.trimRelativeError > 0.0f;
}

} // namespace mesh_polyte_settings

} // namespace

bool AreMeshVoxelSettingsValid(const VirtualGeometrySettings& settings) noexcept {
    return settings.shapePreservation != VirtualGeometryShapePreservation::Voxelize ||
           (settings.voxelLevel >= 0 && settings.numRays >= 0 && settings.rayBackUp >= 0.0f &&
            math::IsFinite(settings.rayBackUp));
}

PolyteVoxelSettings MeshVoxelSettings(const VirtualGeometrySettings& settings) noexcept {
    using namespace mesh_polyte_settings;
    PolyteVoxelSettings voxels;
    if (settings.shapePreservation != VirtualGeometryShapePreservation::Voxelize) {
        return voxels;
    }

    const uint32 rays =
        math::Clamp(static_cast<uint32>(math::Max(settings.numRays, 0)), 1u, VoxelMaxRays);
    voxels.enabled = true;
    voxels.level = static_cast<uint32>(settings.voxelLevel);
    voxels.rayCount = rays == 1 ? 1 : (rays + VoxelRayPacket - 1) / VoxelRayPacket * VoxelRayPacket;
    voxels.separable = settings.separable;
    voxels.rayBackUp = settings.rayBackUp;
    voxels.normalDistribution = settings.voxelNdf;
    voxels.opacity = settings.voxelOpacity;
    return voxels;
}

PolyteDagInput MeshPolyteDagInput(const VirtualGeometrySettings& settings,
                                  WorkerScheduler* scheduler, Allocator* scratch) noexcept {
    PolyteDagInput input;
    input.explicitTangents = settings.explicitTangents;
    input.lerpUvs = settings.lerpUvs;
    // voxel 단계의 오차는 부풀리지 않은 삼각형과 견준 것이라 둘을 함께 쓰지 않는다(10.3절).
    input.preserveArea =
        settings.shapePreservation == VirtualGeometryShapePreservation::PreserveArea;
    input.voxels = MeshVoxelSettings(settings);
    input.maxEdgeLengthFactor = math::Max(settings.maxEdgeLengthFactor, 0.0f);
    input.scheduler = scheduler;
    input.scratch = scratch;
    return input;
}

Result<void> TrimMeshPolyte(const VirtualGeometrySettings& settings, PolyteDag& dag) noexcept {
    using namespace mesh_polyte_settings;
    if (!TrimsHierarchy(settings)) {
        return Result<void>::Success();
    }

    PolyteCutTarget target;
    target.triangles = ShareOf(dag.leafTriangles, settings.keepPercentTriangles);
    target.error = math::Max(settings.trimRelativeError, 0.0f) * PolyteRelativeErrorUnit(dag);
    return TrimPolyteDag(dag, target);
}

bool ChooseMeshFallback(const VirtualGeometrySettings& settings, const PolyteDag& dag,
                        PolyteFallbackSettings& out) noexcept {
    using namespace mesh_polyte_settings;
    float percent = 1.0f;
    float relativeError = 0.0f;
    switch (settings.fallbackTarget) {
    case VirtualGeometryFallbackTarget::Auto:
        relativeError = 1.0f;
        break;
    case VirtualGeometryFallbackTarget::PercentTriangles:
        percent = settings.fallbackPercentTriangles;
        break;
    case VirtualGeometryFallbackTarget::RelativeError:
        relativeError = math::Max(settings.fallbackRelativeError, 0.0f);
        break;
    }

    out.targetTriangles = ShareOf(dag.leafTriangles, percent);
    out.targetError = relativeError * PolyteRelativeErrorUnit(dag);
    out.lerpUvs = settings.lerpUvs;
    out.preserveArea = FallbackKeepsArea(settings);
    return percent < 1.0f || relativeError > 0.0f || TrimsHierarchy(settings);
}

} // namespace rocks::mesh_cook
