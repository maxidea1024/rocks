#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <RenderData/ViewDesc.h>

#include "MaterialSceneDecals.h"

// 장면 RA(반응 AA 스텐실 — Docs/Design/Renderer 53.8절 FU8)다. 원점 카메라가 +X의 벽을 보고, 벽
// 앞에 반투명 판 넷(DOF 앞·뒤 pass × 반응 AA 켬·끔)이 2×2로 서 있다. 가운데의 불투명 띠가 판들의
// 안쪽을 가린다. TAA view의 장면 스텐실은 반응 AA 판이 보이는 화소에만 그 bit가 켜지고, AA를 끈
// view에는 켜지지 않는다.
namespace sandbox {

enum class ResponsiveObject : rocks::uint8 {
    Wall,
    // 세로 띠다. 판 넷의 안쪽 가장자리를 가린다.
    Occluder,
    ResponsiveBeforeDof,
    PlainBeforeDof,
    ResponsiveAfterDof,
    PlainAfterDof,
    Count
};

inline constexpr rocks::uint32 ResponsiveObjectCount =
    static_cast<rocks::uint32>(ResponsiveObject::Count);

inline constexpr rocks::uint32 ResponsiveViewCount = 2;

// view 0은 TAA, view 1은 AA 없음이다.
rocks::render::ViewDesc MakeResponsiveView(rocks::render::RenderPath path,
                                           rocks::uint32 view) noexcept;

rocks::Mat4d ResponsiveObjectTransform(ResponsiveObject object) noexcept;

// stencil은 그 view의 장면 스텐실 plane(view bufferSize)이다.
void CheckResponsiveScene(rocks::render::RenderPath path, rocks::uint32 view,
                          const rocks::Array<rocks::uint8>& stencil, DecalCheck check) noexcept;

} // namespace sandbox
