#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderTerrainDesc.h>

// 장면 TB(투명·굴절·물 지형 — Docs/Design/Renderer 45.2.12절 TNR1d2)다. 카메라(x 100)가 +X를 보고,
// x 600에 Unlit 상수 큐브(반 변 60 cm), 그 앞에 AlphaComposite 큐브 둘(먼 것·가까운 것)과 세워 놓은
// 지형 component 하나가 있다. 모두 화면 가운데를 덮는다. 배경은 하늘(장면 색 (0, 0, 0, 1))이다.
// 전파와 holdout 지원을 켠 Forward+·Deferred view 둘을 판마다 프레임 하나로 그리고 장면 색을
// 읽는다.
//
// 섞인 그림은 한 층만 그린 판에서 계산한 값과 비교한다. 두 머티리얼의 opacity와 색이 달라 순서가
// 바뀌면 값이 달라진다.
namespace sandbox {

inline constexpr rocks::uint32 TerrainBlendSceneViewCount = 2;

// 판이다. 이름의 Middle은 지형이 두 메시 사이, Front는 둘보다 앞이다.
enum class TerrainBlendSceneMode : rocks::uint8 {
    // 투명 물체가 없다(기준).
    Empty,
    // 한 층만 그린다.
    FarMesh,
    NearMesh,
    MiddleTerrain,
    FrontTerrain,
    // 셋을 모두 그린다. 우선순위 0이라 거리 순서다: 먼 메시, 지형, 가까운 메시.
    MiddleByDistance,
    // 우선순위 0인 앞 지형은 마지막, 우선순위 −1이면 더 가까워도 처음이다.
    FrontByDistance,
    FrontLowPriority,
    // 지형 holdout(투명), IOR 굴절 지형 holdout(분리 반투명 view).
    TranslucentHoldout,
    RefractionHoldout,
    // 물 지형, 물 지형 holdout.
    Water,
    WaterHoldout,
    Count
};

inline constexpr rocks::uint32 TerrainBlendSceneModeCount =
    static_cast<rocks::uint32>(TerrainBlendSceneMode::Count);

// 지형 머티리얼이다(M_Translucent, M_RefractionIor, M_Water).
enum class TerrainBlendSceneMaterial : rocks::uint8 {
    Translucent,
    Refraction,
    Water
};

// 판 설정이다.
struct TerrainBlendSceneOptions {
    bool farMesh = false;
    bool nearMesh = false;
    bool terrain = false;
    // 지형이 두 메시보다 앞이다(아니면 사이).
    bool front = false;
    bool holdout = false;
    // view의 표준 반투명을 따로 그려 합성한다(굴절 판).
    bool separated = false;
    rocks::int32 priority = 0;
    TerrainBlendSceneMaterial material = TerrainBlendSceneMaterial::Translucent;
};

TerrainBlendSceneOptions TerrainBlendSceneOptionsOf(TerrainBlendSceneMode mode) noexcept;

// 반 크기 cubeHalf인 cube를 놓는 변환이다: 0 뒤 큐브, 1 먼 메시, 2 가까운 메시.
inline constexpr rocks::uint32 TerrainBlendSceneMeshCount = 3;
rocks::Mat4d TerrainBlendSceneMesh(rocks::uint32 index, double cubeHalf) noexcept;

// 세워 놓은 지형 component의 렌더 값이다(FillTerrainSceneHeightmap(0, 0) heightmap). materials와
// lodToMaterial은 packet을 적용할 때까지 빌린다.
rocks::render::TerrainRenderDesc
TerrainBlendSceneDesc(const TerrainBlendSceneOptions& options,
                      rocks::render::RenderHandle heightmap,
                      rocks::Span<const rocks::render::RenderMaterialId> materials,
                      rocks::Span<const rocks::uint8> lodToMaterial) noexcept;

// 판 readback이다: 두 view(Forward+·Deferred)의 장면 색(RGBA16Float)이다.
struct TerrainBlendSceneReadback {
    explicit TerrainBlendSceneReadback(rocks::Allocator& allocator) noexcept
        : colors{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)} {
    }

    bool present = false;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> colors[TerrainBlendSceneViewCount];
};

using TerrainBlendSceneCheck = void (*)(bool, const char*) noexcept;

// (a) 섞인 세 판은 모든 픽셀이 기대한 순서로 겹친 값과 허용 안에서 같고, 지형 자리만 바꾼 순서의
// 값과는 셋이 모두 덮는 픽셀에서 다르다. (b) 지형 holdout은 덮은 픽셀의 색을 opacity만큼 지우고
// 그만큼 알파를 채운다(46.7절). IOR 굴절 holdout은 덮은 픽셀이 (0, 0, 0, 1)이다. (c) 물 지형은 투명
// 지형과 같은 픽셀을 덮고 holdout은 그 픽셀을 (0, 0, 0, 1)로 만든다. (b)·(c)의 덮지 않은 픽셀은
// 기준과 같다.
void CheckTerrainBlendScene(const rocks::Array<TerrainBlendSceneReadback>& runs,
                            TerrainBlendSceneCheck check) noexcept;

} // namespace sandbox
