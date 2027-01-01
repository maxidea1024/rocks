#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Renderer/VirtualShadowHzbReference.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowPageReference.h>

namespace rocks::render {

// 물체를 그림자에 그릴지에 대한 막는 물체의 답이다(Docs/Design/VirtualShadows 11.3절).
enum class VirtualShadowOcclusion : uint8 {
    Visible,
    // 지난 HZB로는 가려졌다. 이번 HZB를 만든 뒤 다시 묻는다.
    Deferred,
    Hidden
};

// 어긋남을 덮는 여유다. culling과 래스터는 정점의 자리를 다른 식으로 구한다.
struct VirtualShadowOcclusionSlack {
    // 상자의 가장 가까운 깊이에 더한다.
    double depth = 0.0;
    // HZB를 읽는 사각형을 이만큼 넓힌다(mip 0의 texel).
    double texels = 0.0;
};

// depth는 상자의 가장 가까운 깊이(맵의 깊이), camera는 맵 자료의 원점을 잰 카메라다.
ROCKS_RENDERER_API VirtualShadowOcclusionSlack VirtualShadowOcclusionSlackOf(
    const VirtualShadowMap& map, const Vec3d& camera, double depth) noexcept;

// 가림 시험이 읽는 것이다. 페이지 관리의 CPU 기준이 준다.
struct VirtualShadowOcclusionInputs {
    Span<const VirtualShadowMap> maps;
    Span<const uint32> table;
    Span<const uint32> flags;
    Span<const VirtualShadowPageReference::Page> pages;
    const VirtualShadowHzbReference* hzb = nullptr;
    Vec3d camera;
};

// 맵의 mip 하나에 투영한 상자다. 광원의 near 평면에 걸친 상자는 묻지 않는다.
struct VirtualShadowOcclusionBox {
    uint32 map = 0;
    uint32 mip = 0;
    // 그 mip의 texel이다(왼쪽 위가 0). 맵 밖으로 나가도 된다.
    double low[2] = {};
    double high[2] = {};
    // 가장 가까운 깊이(맵의 깊이)다.
    double depth = 0.0;
    // 정적 층에 그리는 물체인가다.
    bool toStatic = false;
    // 이번 HZB를 만든 뒤인가다. 참이면 답이 Deferred인 일이 없다.
    bool afterHzb = false;
};

// 물체를 가림으로 거르는 셰이더의 CPU 기준이다. 그릴 페이지가 하나도 없으면 Hidden이다. 시험에만
// 쓴다.
//
// 사용 예:
//   if (FindVirtualShadowOcclusion(inputs, box) == VirtualShadowOcclusion::Visible) { ... 그린다 }
ROCKS_RENDERER_API VirtualShadowOcclusion FindVirtualShadowOcclusion(
    const VirtualShadowOcclusionInputs& inputs, const VirtualShadowOcclusionBox& box) noexcept;

} // namespace rocks::render
