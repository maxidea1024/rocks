#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/VisibleInstances.h>

namespace rocks::render {

class GpuScene;
class RenderMeshTable;
class RendererPolyte;
class RenderScene;

// 인스턴스를 Polyte가 아니라 보통 메시로 그리는 이유다(Docs/Design/Polyte 1.3절과 6.5.2절).
enum class PolyteFallbackReason : uint8 {
    // Polyte로 그린다.
    None,
    // 이 화면이나 장면이 Polyte를 쓰지 않는다: 꺼짐, Forward+, Wireframe.
    Off,
    NotStaticMesh,
    // 메시에 Polyte 데이터가 없다.
    NoData,
    // 루트 page가 아직 올라오지 않았다.
    NotLoaded,
    // 컴포넌트가 껐다.
    Component,
    // 지원하지 않는 머티리얼이거나 아직 준비되지 않았다.
    Material,
    // Masked이고 render.polyte.allow_masked가 꺼졌다.
    Masked,
    // 머티리얼에 Polyte 셰이더가 없거나, 섹션 표나 셰이딩 bin이 찼다.
    Shaders,
    // 라이트맵을 가졌다. 라이트맵은 보통 메시의 base pass만 읽는다(Renderer 30.6.1절 RS7e6).
    Lightmap
};

inline constexpr uint32 PolyteFallbackReasonCount = 10;

// 이유의 색(sRGB)과 화면에 쓰는 이름이다. None은 이름이 비었다.
ROCKS_RENDERER_API Color PolyteFallbackColorOf(PolyteFallbackReason reason) noexcept;
ROCKS_RENDERER_API const char* PolyteFallbackNameOf(PolyteFallbackReason reason) noexcept;

// 칠할 경계 상자 하나다(Shared/PolyteVisibilityLayout.h PolyteFallbackBoxWords).
struct PolyteFallbackBox {
    uint32 gpuRow = 0;
    // sRGB RGBA8이고 R이 하위다.
    uint32 color = 0;
};

struct PolyteFallbackRows {
    explicit PolyteFallbackRows(Allocator& allocator) noexcept : boxes(allocator) {
    }

    // 큰 상자가 앞이다. GPU Scene에 없는 인스턴스는 상자가 없고 수에만 든다. 인스턴스 묶음은
    // 그리는 인스턴스마다 하나다.
    Array<PolyteFallbackBox> boxes;
    uint32 counts[PolyteFallbackReasonCount] = {};
};

struct PolyteFallbackInputs {
    const RenderScene* scene = nullptr;
    const GpuScene* gpuScene = nullptr;
    const RenderMeshTable* meshes = nullptr;
    const RendererPolyte* polyte = nullptr;
    // 화면이 보통 메시로 그리는 장면 행과, 묶음에서 그리는 chunk다. 입자와 주 pass에서 숨긴 행은
    // 건너뛴다.
    DrawRows rows;
    // 이 화면이 Polyte를 그릴 수 있는 화면인가다. 거짓이면 모든 이유가 Off다.
    bool viewDrawsPolyte = false;
    // 인스턴스의 그리기 거리를 재는 화면 카메라의 world 위치다. 직교 화면은 거리로 버리지 않으므로
    // null이다.
    const Vec3d* distanceCamera = nullptr;
};

// 보통 메시로 그린 인스턴스의 이유와 상자를 모은다. 시각화를 볼 때만 부른다. 오류: 할당 실패.
//
// 사용 예:
//   PolyteFallbackRows fallbacks(allocator);
//   (void)CollectPolyteFallbacks({&scene, &gpuScene, &meshes, &polyte, view.MeshRows(), true,
//                                 &view.view.cameraLocation},
//                                fallbacks);
ROCKS_RENDERER_API Result<void> CollectPolyteFallbacks(const PolyteFallbackInputs& inputs,
                                                       PolyteFallbackRows& out) noexcept;

} // namespace rocks::render
