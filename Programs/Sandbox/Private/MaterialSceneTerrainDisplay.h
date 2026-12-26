#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/TerrainEditorDisplay.h>

// 장면 TE(지형 편집 표시 — Docs/Design/Renderer 45.2.14절 TNR5)다. 카메라(x 100)가 +X를 보고, 세워
// 놓은 지형 component 하나(M_LitConstant)가 뒤의 벽(M_LitConstant 큐브)에 태양 그림자를 드리운다.
// 태양이 비스듬해 그림자의 일부가 지형 옆으로 보인다. 판마다 프레임 하나로 같은 장면을 view 셋
// (편집 Forward+, 편집 Deferred, 게임 Forward+)으로 그리고 장면 색을 읽는다.
//
// 덧그린 그림은 한 층만 그린 판에서 계산한 값과 비교한다. 두 머티리얼의 opacity와 색이 달라 순서가
// 바뀌면 값이 달라진다.
namespace sandbox {

inline constexpr rocks::uint32 TerrainDisplaySceneViewCount = 4;
// 게임 view 번호다. 앞의 둘은 editor view이고 뒤의 하나는 Wireframe 보기의 editor view다.
inline constexpr rocks::uint32 TerrainDisplaySceneGameView = 2;
inline constexpr rocks::uint32 TerrainDisplaySceneWireframeView = 3;

// 판이다.
enum class TerrainDisplaySceneMode : rocks::uint8 {
    // 표시가 없다(기준).
    Original,
    // 표시 없이 지형 그림자만 끈다(그림자가 화면에 보이는지 확인하는 기준).
    NoShadow,
    // 바탕을 불투명 단색(M_UnlitConstant)과 구멍 뚫린 마스크(M_Masked)로 바꾼다.
    SolidBase,
    MaskedBase,
    // 덧그리기 하나씩과 두 순서다(First는 M_Translucent, Second는 M_AlphaComposite).
    FirstOverlay,
    SecondOverlay,
    FirstThenSecond,
    SecondThenFirst,
    // First를 wireframe으로 덧그린다.
    WireOverlay,
    // 표시를 없앤다.
    Cleared,
    Count
};

inline constexpr rocks::uint32 TerrainDisplaySceneModeCount =
    static_cast<rocks::uint32>(TerrainDisplaySceneMode::Count);

// 장면에 쓰는 머티리얼이다.
struct TerrainDisplaySceneMaterials {
    rocks::render::RenderMaterialId solid;
    rocks::render::RenderMaterialId masked;
    rocks::render::RenderMaterialId first;
    rocks::render::RenderMaterialId second;
};

inline constexpr rocks::uint32 TerrainDisplaySceneMaxOverlays = 2;

// 판 하나의 편집 표시 값이다. Update가 돌려주는 값은 이 구조체의 배열을 빌린다.
struct TerrainDisplaySceneDisplay {
    rocks::render::RenderMaterialId base;
    rocks::render::TerrainEditorOverlay overlays[TerrainDisplaySceneMaxOverlays];
    rocks::uint32 baseCount = 0;
    rocks::uint32 overlayCount = 0;

    rocks::render::RenderTerrainEditorDisplayUpdate
    Update(rocks::render::RenderTerrainId id) const noexcept {
        rocks::render::RenderTerrainEditorDisplayUpdate update;
        update.id = id;
        update.baseMaterials = rocks::Span<const rocks::render::RenderMaterialId>(&base, baseCount);
        update.overlays =
            rocks::Span<const rocks::render::TerrainEditorOverlay>(overlays, overlayCount);
        return update;
    }
};

TerrainDisplaySceneDisplay
TerrainDisplaySceneDisplayOf(TerrainDisplaySceneMode mode,
                             const TerrainDisplaySceneMaterials& materials) noexcept;

// 태양 쪽 방향(정규화하지 않은 값)과 밝기다.
inline const rocks::Vec3d TerrainDisplaySceneSunToward(-1.0, -1.0, 0.2);
inline constexpr double TerrainDisplaySceneSunLevel = 2.0;

// 반 크기 cubeHalf인 cube를 벽으로 놓는 변환이다.
rocks::Mat4d TerrainDisplaySceneWall(double cubeHalf) noexcept;

// 세워 놓은 지형 component의 렌더 값이다(FillTerrainSceneHeightmap(0, 0) heightmap). materials와
// lodToMaterial은 packet을 적용할 때까지 빌린다.
rocks::render::TerrainRenderDesc
TerrainDisplaySceneDesc(TerrainDisplaySceneMode mode, rocks::render::RenderHandle heightmap,
                        rocks::Span<const rocks::render::RenderMaterialId> materials,
                        rocks::Span<const rocks::uint8> lodToMaterial) noexcept;

// 판 readback이다: view마다 장면 색(RGBA16Float)이다.
struct TerrainDisplaySceneReadback {
    explicit TerrainDisplaySceneReadback(rocks::Allocator& allocator) noexcept
        : colors{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)} {
    }

    bool present = false;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> colors[TerrainDisplaySceneViewCount];
};

using TerrainDisplaySceneCheck = void (*)(bool, const char*) noexcept;

// 편집 view 둘에서 (a) 단색 바탕은 지형 픽셀이 모두 그 색이고, 마스크 바탕은 그 색과 구멍이 모두
// 있다. 두 판 모두 지형 밖 픽셀(벽의 그림자 포함)은 기준과 같다. 그림자를 끈 판과의 차이로 그
// 그림자가 화면에 있음을 확인한다. (b) 덧그리기 둘은 목록 순서로 겹친 값과 같고 반대 순서의 값과
// 다르다. (c) wireframe 덧그리기의 지형 픽셀은 기준이거나 First를 한 번 이상 겹친 값이고 둘 다
// 있다(이웃한 삼각형이 같은 모서리를 저마다 그린다). 선은 지형 픽셀의 이웃까지 나갈 수 있다.
// wireframeFill이 거짓인 장치에서는 기준과 같다. (d) 표시를 없앤 판은 기준과 같다. 게임 view는
// 그림자를 끈 판을 빼고 모든 판이 기준과 같다. Wireframe 보기는 바탕을 바꿔도 기준과 같고, First를
// 덧그리면 선 사이의 지형 픽셀이 모두 First와 섞인다(wireframeFill이 있을 때만 본다).
void CheckTerrainDisplayScene(const rocks::Array<TerrainDisplaySceneReadback>& runs,
                              bool wireframeFill, TerrainDisplaySceneCheck check) noexcept;

} // namespace sandbox
