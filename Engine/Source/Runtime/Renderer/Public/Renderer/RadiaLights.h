#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/ForwardLightRecords.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

class RenderLightTable;

// 모은 광원이 비추는 것이다.
enum class RadiaLightUse : uint8 {
    // 확산광만 담는 surface cache다.
    SurfaceCache,
    // 광선이 맞은 자리의 머티리얼이다(Docs/Design/RayScene 8.4.3절). 반사만 비추는 광원도 넣는다.
    RayHits,
    // 경로 추적이다(RayScene 10.6절). 색에 간접광 배율을 곱하지 않고 PathTracingLightScaleCell의
    // z에 따로 담는다. 배율이 0인 광원도 첫 히트를 비추므로 넣는다.
    PathTracing,
    // 대기를 지나는 경로 추적이다(RayScene 13.4절). 대기 광원의 색이 대기 밖의 값인 것만 다르다.
    PathTracingInAtmosphere,
};

// 광원 자료에서 경로 추적용 간접광 배율이 놓이는 칸이다(PathTracing/PathTracingLights.rsh). 다른
// 쓰임에서는 반투명 그림자의 자리다.
inline constexpr uint32 PathTracingLightScaleCell = 10;

// surface cache나 광선이 맞은 자리를 비추는 광원의 자료다(Docs/Design/Renderer 37.5h절 4.3). 배치는
// view의 광원 자료(LightGrid.h PackForwardLightData)와 같고, 색에 광원의 간접광 배율을 곱했다(경로
// 추적은 곱하지 않는다).
// directional의 순서도 view와 같다(구름 그림자 상수가 그 번호를 쓴다).
struct RadiaLights {
    explicit RadiaLights(Allocator& allocator) noexcept : local(allocator), data(allocator) {
    }

    // 담은 local 광원의 행이다.
    Array<uint32> local;
    Array<shader::ShaderFloat4> data;
    // 비추는 광원 수다(directional + local).
    uint32 count = 0;
    // 자료의 상한을 넘어 뺀 local 광원 수다.
    uint32 dropped = 0;
    ForwardLightRecordDrops records{};

    void Clear() noexcept {
        local.Clear();
        data.Clear();
        count = 0;
        dropped = 0;
        records = ForwardLightRecordDrops{};
    }
};

// 장면의 광원 가운데 use를 비추는 것을 모두 모은다. view의 가시성과 거리 fade는 보지 않는다.
// directional은 cameraLocation의 view가 고른 행이고, maxEntries는 장치의 typed buffer 상한이다.
// 오류: 할당 실패(out은 빈다).
//
// 사용 예:
//   BuildRadiaLights(scene.Lights(), slots, view.lights.directional.View(), camera, limit, lights);
ROCKS_RENDERER_API Result<void>
BuildRadiaLights(const RenderLightTable& lights, const ForwardLightAtlasSlots& slots,
                 Span<const uint32> directional, const Vec3d& cameraLocation, uint32 maxEntries,
                 RadiaLights& out, RadiaLightUse use = RadiaLightUse::SurfaceCache) noexcept;

} // namespace rocks::render
