#pragma once

// spline layer 갱신 시험 공용 틀이다(Docs/Design/Terrain 8.12.8절): 지형에 곧은 spline 하나를 놓고,
// 변조를 정해 주는 소스를 쓴다. TerrainTools와 TerrainEditor의 시험이 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <TerrainTools/Spline/TerrainSplineModulation.h>
#include <TerrainTools/Spline/TerrainSplineModulationSource.h>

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
