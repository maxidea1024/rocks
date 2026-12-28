#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderCustomDepth.h>
#include <RenderData/ViewDesc.h>

// 장면 CD(custom depth·stencil — Docs/Design/Renderer 51.9.5절 PP6b)다. 원점 카메라가 +X를 본다.
// custom depth를 켠 상자들과 지형은 화면을 다 덮는 불투명 벽 뒤에 있고, 벽 앞의 반투명 판이
// 머티리얼 SceneTexture CustomDepth·CustomStencil을 색으로 낸다. 그래서 읽은 장면 색이 곧 가려진
// 물체들의 깊이와 스텐실 값이다.
namespace sandbox {

inline constexpr rocks::IntVec2 CustomDepthSceneSize(192, 96);
// 가려진 상자가 지난 프레임 깊이로 간추려지지 않는가도 보려고 셋째 프레임을 읽는다.
inline constexpr rocks::uint32 CustomDepthSceneFrames = 3;

enum class CustomDepthSceneView : rocks::uint8 {
    Deferred,
    // base pass 앞에 그린다. MSAA 판에서는 이 view만 표본이 여럿이다.
    ForwardFirst,
    DepthOnly,
    Off,
    Count
};

inline constexpr rocks::uint32 CustomDepthSceneViewCount =
    static_cast<rocks::uint32>(CustomDepthSceneView::Count);

rocks::render::ViewDesc MakeCustomDepthSceneView(CustomDepthSceneView kind) noexcept;

enum class CustomDepthSceneObject : rocks::uint8 {
    Probe,
    Wall,
    Opaque,
    Masked,
    // 앞 상자는 Mask1, 뒤 상자는 Mask8로 쓴다. 겹친 자리는 그리는 순서와 상관없이 두 bit 모두다.
    MaskFront,
    MaskBack,
    // 반투명 custom depth 쓰기를 켠 머티리얼이다(U < clip인 자리는 버린다).
    Glass,
    // 켜지 않은 반투명 머티리얼은 custom depth에 그려지지 않는다.
    PlainTranslucent,
    WorldPositionOffset,
    Count
};

inline constexpr rocks::uint32 CustomDepthSceneObjectCount =
    static_cast<rocks::uint32>(CustomDepthSceneObject::Count);

// 상자 하나의 카메라를 보는 앞면 가운데와 반변(cm), custom depth 값이다.
struct CustomDepthSceneBox {
    rocks::Vec3d front;
    rocks::Vec3d half;
    rocks::render::RenderCustomDepthDesc customDepth;
};

CustomDepthSceneBox CustomDepthSceneBoxOf(CustomDepthSceneObject object) noexcept;

// 벽 뒤에 카메라를 보고 선 평평한 지형(37.5s절 6)의 가운데와 한 변(cm), stencil 값이다.
inline const rocks::Vec3d CustomDepthSceneTerrainCenter(225.0, 75.0, 62.0);
inline constexpr double CustomDepthSceneTerrainSize = 40.0;
inline constexpr rocks::uint8 CustomDepthSceneTerrainStencil = 90;

using CustomDepthSceneCheck = void (*)(bool, const char*) noexcept;

// images는 CustomDepthSceneView 순서의 마지막 프레임 장면 색(RGBA16F, CustomDepthSceneSize)이다.
void CheckCustomDepthScene(const rocks::Array<rocks::uint8> (&images)[CustomDepthSceneViewCount],
                           rocks::uint32 samples, CustomDepthSceneCheck check) noexcept;

} // namespace sandbox
