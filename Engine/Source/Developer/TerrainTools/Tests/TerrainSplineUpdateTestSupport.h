#pragma once

// spline layer 갱신 시험 공용 틀이다(Docs/Design/Terrain 8.12.8절): 지형에 곧은 spline 하나를 놓고,
// 변조를 정해 주는 소스를 쓴다. TerrainTools와 TerrainEditor의 시험이 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <Terrain/Splines/TerrainSplineSegmentMesh.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineModulation.h>
#include <TerrainTools/Spline/TerrainSplineModulationSource.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

#include "../../../Runtime/Terrain/Tests/TerrainSplineTestSupport.h"
#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_spline {

// 지형에 놓은 spline 하나다.
struct UpdateSpline {
    bool IsReady() const noexcept {
        return !segment.IsNull();
    }

    ObjectHandle component;
    ObjectHandle start;
    ObjectHandle end;
    ObjectHandle segment;
};

// 폭의 반, 감쇠의 폭, 칠의 폭은 높이와 같다. 끝 감쇠는 없다.
inline constexpr float UpdateHalfWidth = 3.0f;
inline constexpr float UpdateFalloff = 2.0f;

// terrain에 spline component를 붙이고 from에서 to까지 +x로 가는 segment 하나를 놓는다. 좌표는
// World(시험 지형은 정점 간격 1, 높이 1이 128 단위)다. 실패하면 IsReady가 거짓이다.
inline UpdateSpline AddUpdateSpline(World& world, ObjectHandle terrain, const Vec3d& from,
                                    const Vec3d& to, Name layerName = {}) noexcept {
    UpdateSpline made;
    auto added = world.AddComponent<TerrainSplinesComponent>(terrain);
    if (!added) {
        return made;
    }

    made.component = added.Value();
    // 에디터가 만드는 것처럼 지형 root에 붙인다. 지형을 옮기면 spline도 따라간다.
    const auto root =
        world.With<Actor>(terrain, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root || !world.With<TerrainSplinesComponent>(
                     made.component, [&](TerrainSplinesComponent& splines) noexcept {
                         return splines.AttachTo(root.Value());
                     })) {
        return made;
    }

    TerrainSplinePointValues values;
    values.location = from;
    values.width = UpdateHalfWidth;
    values.sideFalloff = UpdateFalloff;
    values.leftSideLayerFalloffFactor = 1.0f;
    values.rightSideLayerFalloffFactor = 1.0f;
    values.endFalloff = 0.0f;
    made.start = AddSplinePoint(world, made.component, values);
    values.location = to;
    made.end = AddSplinePoint(world, made.component, values);
    if (made.start.IsNull() || made.end.IsNull()) {
        return made;
    }

    const float length = static_cast<float>((to - from).Length());
    const ObjectHandle segment =
        AddSplineSegment(world, made.component, made.start, made.end, length, -length);
    if (world.With<TerrainSplineSegment>(
            segment, [&](TerrainSplineSegment& value) noexcept { value.layerName = layerName; })) {
        made.segment = segment;
    }

    return made;
}

// 길의 메시로 쓰는 id다. 에셋은 없다.
inline constexpr AssetId UpdateRoad{Guid{0x726f616400000000ull, 11}};

// 길이가 10이고 폭이 AddUpdateSpline의 길과 같은 메시의 상자 반이다. 늘어나지 않고 10마다 하나씩
// 놓인다.
inline constexpr Vec3d UpdateRoadExtent(5.0, static_cast<double>(UpdateHalfWidth), 1.0);

// spline의 segment에 mesh를 놓게 한다. 기록하지 않는다.
inline bool AddUpdateRoad(World& world, const UpdateSpline& spline,
                          const AssetId& mesh = UpdateRoad) noexcept {
    return world
        .With<TerrainSplineSegment>(
            spline.segment,
            [&](TerrainSplineSegment& segment) noexcept -> Result<void> {
                TerrainSplineSegmentMesh entry(TerrainAllocator());
                if (auto assigned = entry.mesh.TryAssign(mesh, StringView()); !assigned) {
                    return assigned;
                }

                return segment.meshes.TryPushBack(Move(entry));
            })
        .IsOk();
}

// 정해 준 변조나 오류를 주는 소스다.
class UpdateModulation final : public TerrainSplineModulationSource {
public:
    Result<const TerrainSplineModulation*> Find(const AssetId& layerInfo) noexcept override {
        ++calls;
        last = layerInfo;
        return error == ErrorCode::None
                   ? Result<const TerrainSplineModulation*>::Success(modulation)
                   : Result<const TerrainSplineModulation*>::Failure(error);
    }

    const TerrainSplineModulation* modulation = nullptr;
    ErrorCode error = ErrorCode::None;
    usize calls = 0;
    AssetId last;
};

// 높이 z(World)의 16 bit 값이다. 곡선 계산의 반올림으로 1까지 다를 수 있다.
inline bool IsSplineHeight(uint16 value, double z) noexcept {
    const double expected = z * 128.0 + 32768.0;
    return static_cast<double>(value) >= expected - 1.0 &&
           static_cast<double>(value) <= expected + 1.0;
}

} // namespace rocks::test::terrain_spline

#endif // ROCKS_WITH_EDITOR_DATA
