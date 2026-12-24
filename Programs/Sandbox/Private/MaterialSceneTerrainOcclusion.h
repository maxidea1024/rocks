#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Renderer/TerrainDrawRecord.h>

// 장면 TO(지형 HZB 가림과 holdout — Docs/Design/Renderer 45.2.12절 TNR1d1)이다. 지형 component 셋을
// Forward+·Deferred view로 그린다: 벽(메시) 뒤 언덕, 산(지형 component) 뒤 언덕, 산. 가림 켬·끔
// run은 프레임 다섯이다: (1) 추가, (2)·(3) 그대로, (4) 벽과 산을 치움, (5) 그대로. holdout run은
// 프레임 하나이고 지원·전파·component 플래그 조합마다 하나다.
//
// 지형 그리기는 instance 목록을 읽지 않아 인자가 틀려도 깊이 판정이 그림을 맞춰 준다. 그래서 그림과
// 별도로 단계(P1·P2·F)마다 간접 인자의 instance 수를 읽는다.
namespace sandbox {

inline constexpr rocks::uint32 TerrainOcclusionSceneFrames = 5;
// 벽과 산을 치우는 프레임(0부터)이다.
inline constexpr rocks::uint32 TerrainOcclusionSceneRemoveFrame = 3;
inline constexpr rocks::uint32 TerrainOcclusionSceneViewCount = 2;

// component 번호(= 렌더 테이블 행)다. 산은 마지막 행이라 치워도 앞 두 행이 그대로다.
inline constexpr rocks::uint32 TerrainOcclusionSceneBehindWall = 0;
inline constexpr rocks::uint32 TerrainOcclusionSceneBehindMountain = 1;
inline constexpr rocks::uint32 TerrainOcclusionSceneMountain = 2;
inline constexpr rocks::uint32 TerrainOcclusionSceneComponents = 3;

// instance 수를 읽는 단계 번호다(P1 깊이, P2 깊이, F base).
inline constexpr rocks::uint32 TerrainOcclusionSceneDepthFirst = 0;
inline constexpr rocks::uint32 TerrainOcclusionSceneDepthSecond = 1;
inline constexpr rocks::uint32 TerrainOcclusionSceneFinal = 2;
inline constexpr rocks::uint32 TerrainOcclusionScenePhases = 3;

// 그 단계에 그 component의 간접 그리기가 없다는 값이다.
inline constexpr rocks::uint32 TerrainOcclusionSceneNoDraw =
    rocks::NumericLimits<rocks::uint32>::Max();

// run 종류다(이름 — 가림 / 지원·전파·holdout 플래그).
enum class TerrainOcclusionSceneMode : rocks::uint8 {
    Occlusion,
    NoOcclusion,
    // 지형이 없는 장면이다(지형이 덮는 픽셀을 고른다). 지원·전파를 켠다.
    NoTerrain,
    // 지원·전파를 켜고 플래그는 끈다(기준), 켠다(holdout).
    HoldoutBase,
    Holdout,
    // 지원을 끄고 전파·플래그를 켠다.
    HoldoutUnsupported,
    // 전파를 끄고 지원을 켠다: 플래그 끔(기준), 켬.
    NotPropagatedBase,
    NotPropagated,
    Count
};

inline constexpr rocks::uint32 TerrainOcclusionSceneRunCount =
    static_cast<rocks::uint32>(TerrainOcclusionSceneMode::Count);

// run 설정이다.
struct TerrainOcclusionSceneOptions {
    bool occlusion = true;
    bool support = false;
    bool propagate = false;
    bool holdout = false;
    bool terrain = true;
    rocks::uint32 frames = 1;
};

TerrainOcclusionSceneOptions
TerrainOcclusionSceneOptionsOf(TerrainOcclusionSceneMode mode) noexcept;

// 벽(반 크기 50 cube)의 배치다.
rocks::Mat4d TerrainOcclusionSceneWall(double cubeHalf) noexcept;

// component의 렌더 값이다. materials·lodToMaterial은 packet을 적용할 때까지 빌린다. 산은
// FillTerrainSceneRidgeHeightmap, 나머지는 FillTerrainSceneHeightmap(0, 0) heightmap을 쓴다.
rocks::render::TerrainRenderDesc
TerrainOcclusionSceneDesc(rocks::uint32 component, rocks::render::RenderHandle heightmap,
                          rocks::Span<const rocks::render::RenderMaterialId> materials,
                          rocks::Span<const rocks::uint8> lodToMaterial, bool holdout) noexcept;

// run readback이다. frames는 run이 프레임마다 하나씩 채운다.
struct TerrainOcclusionSceneReadback {
    // view 하나의 결과: 깊이(float), 장면 색(RGBA16Float), 단계·component마다 간접 인자의 instance
    // 수(없으면 TerrainOcclusionSceneNoDraw), 그 view에서 HZB 가림을 했는가다.
    struct View {
        explicit View(rocks::Allocator& allocator) noexcept : depth(allocator), color(allocator) {
        }

        rocks::Array<rocks::uint8> depth;
        rocks::Array<rocks::uint8> color;
        rocks::uint32 instances[TerrainOcclusionScenePhases][TerrainOcclusionSceneComponents] = {};
        bool occlusion = false;
    };

    struct Frame {
        explicit Frame(rocks::Allocator& allocator) noexcept
            : views{View(allocator), View(allocator)} {
        }

        View views[TerrainOcclusionSceneViewCount];
    };

    explicit TerrainOcclusionSceneReadback(rocks::Allocator& allocator) noexcept
        : frames(allocator) {
    }

    bool present = false;
    rocks::IntVec2 size;
    rocks::Array<Frame> frames;
};

// view(LOD 블록 시작이 blockStart)의 단계 phase에서 지형 그리기가 읽는 간접 인자 앞부분의 uint32
// 수다(그리기가 없으면 0).
rocks::usize TerrainOcclusionArgWords(rocks::Span<const rocks::render::TerrainDrawRecord> draws,
                                      rocks::uint32 blockStart, rocks::uint32 phase) noexcept;

// 지형 그리기 진단에서 view의 간접 인자 자리를 단계·component마다 고른다. args는 단계마다 그
// 인자 버퍼의 uint32 값(빈 Span = 그 단계 없음)이고 결과를 out.instances에 쓴다. 자리가 버퍼
// 밖이면 거짓이다.
bool ReadTerrainOcclusionInstances(
    rocks::Span<const rocks::render::TerrainDrawRecord> draws, rocks::uint32 blockStart,
    const rocks::Span<const rocks::uint32> (&args)[TerrainOcclusionScenePhases],
    TerrainOcclusionSceneReadback::View& out) noexcept;

using TerrainOcclusionSceneCheck = void (*)(bool, const char*) noexcept;

// (a) 가림 켬 run은 둘째 프레임부터 HZB 가림을 하고, (2)·(3)에서 두 언덕의 P1·P2·F가 모두 0,
// 산은 1·0·1이다. (4)에서 두 언덕은 0·1·1이고 (5)에서 1·0·1이다. (b) 가림 끔 run은 모든 프레임에서
// P1·F가 1이고 P2가 없다. (c) 모든 프레임의 깊이와 장면 색이 두 run에서 bit로 같다. (d) holdout을
// 켠 지형의 안쪽 픽셀은 정확히 (0, 0, 0, 1)이고 지형 밖은 기준과 byte가 같다. 지원이나 전파를 끄면
// 전체가 기준과 byte가 같다.
void CheckTerrainOcclusionScene(const rocks::Array<TerrainOcclusionSceneReadback>& runs,
                                TerrainOcclusionSceneCheck check) noexcept;

} // namespace sandbox
