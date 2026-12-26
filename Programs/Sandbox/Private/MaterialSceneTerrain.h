#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/TerrainDrawRecord.h>
#include <Renderer/TerrainSharedGeometry.h>

// 장면 TR(지형 그리기 기록 — Docs/Design/Renderer 45.2.10절 TNR1b3b2)이다. 절차 heightmap 지형
// 2×2 component(subsection 7칸 둘, 엔진 기본 머티리얼)와 그림자 directional 하나를 멈춘 카메라의
// view 셋(Forward+ Lit, Deferred Lit, Forward+ Wireframe)으로 프레임 여섯 그린다: (1) 추가 — 지형
// 자료 상한을 1 원소로 낮춤(overLimit), (2) 그대로, (3) 상한을 장치 값으로 되돌림 — heightmap은
// 예약만 했다(Pending), (4) 그대로, (5) heightmap 텍스처를 이음(Ready), (6) 변경 없음. 캐시 켬
// run(CSM 캐시)과 끔 run을 같은 순서로 그린다.
namespace sandbox {

inline constexpr rocks::uint32 TerrainSceneFrames = 6;
inline constexpr rocks::uint32 TerrainSceneComponents = 4;
// 상한을 되돌리는 프레임과 heightmap을 잇는 프레임(0부터)이다.
inline constexpr rocks::uint32 TerrainSceneLimitLiftFrame = 2;
inline constexpr rocks::uint32 TerrainSceneHeightmapFrame = 4;
// view 번호다(packet 순서 — LOD 블록 시작 = view 번호 × LOD 칸 수).
inline constexpr rocks::uint32 TerrainSceneForwardView = 0;
inline constexpr rocks::uint32 TerrainSceneDeferredView = 1;
inline constexpr rocks::uint32 TerrainSceneWireframeView = 2;
inline constexpr rocks::uint32 TerrainSceneViewCount = 3;

// run readback이다. frames는 run이 프레임마다 하나씩 채운다(TerrainSceneFrames개).
struct TerrainSceneReadback {
    // 프레임 하나: Forward+ view 표시 텍스처(RGBA8 sRGB), 그 프레임의 지형 그리기 진단
    // (RendererGpu::LastFrameTerrainDraws), 그림자 view마다 (종류, 캐시 방식) 값
    // (render::ShadowViewKind·ShadowCacheMode의 uint8), component 행마다 레코드 시작
    // (TerrainFrame::recordOfRow — 없으면 NoTerrainRecord)과 LOD 칸 수다.
    struct Frame {
        explicit Frame(rocks::Allocator& allocator) noexcept
            : display(allocator), draws(allocator), kinds(allocator), modes(allocator) {
        }

        rocks::Array<rocks::uint8> display;
        rocks::Array<rocks::render::TerrainDrawRecord> draws;
        rocks::Array<rocks::uint8> kinds;
        rocks::Array<rocks::uint8> modes;
        rocks::uint32 records[TerrainSceneComponents] = {};
        rocks::uint32 lodCellCount = 0;
    };

    explicit TerrainSceneReadback(rocks::Allocator& allocator) noexcept : frames(allocator) {
    }

    bool present = false;
    bool cacheEnabled = false;
    // 장치에 wireframe 채우기가 있는가다(없으면 Wireframe view는 Lit으로 그린다).
    bool wireframeFill = false;
    rocks::IntVec2 size;
    // 공유 기하의 LOD index 범위(BuildTerrainSharedGeometry(7, 2) — 기록 대조 기준)다.
    rocks::uint32 lodCount = 0;
    rocks::render::TerrainLodIndexRange lods[rocks::render::TerrainMaxLodCount];
    rocks::Array<Frame> frames;
};

using TerrainSceneCheck = void (*)(bool, const char*) noexcept;

// (a) 그리기 값: 모든 지형 그리기의 행은 component 행이고 레코드 시작은 그 프레임 recordOfRow, LOD
// index 범위는 그 LOD의 공유 기하 범위, LOD 블록 시작은 LOD 칸 수의 배수다. (b) 상한 초과 프레임
// (1)·(2)는 지형 그리기가 없다. 그 뒤 프레임마다 Lit view 둘은 1차 depth·2차 depth·base에
// component 넷씩(블록 시작 = view 번호 × LOD 칸 수), Wireframe view는 Wireframe pass에 넷(채우기가
// 없으면 base에 넷)이다. (c) heightmap Pending 프레임 (3)·(4)는 모든 그리기가 검정 fallback이고
// (5)·(6)은 아니다. (d) 켬 run: (2)–(5)는 덜 그린 캐시 항목 때문에 Refresh view가 있고 (3)–(5)는
// 캐시 정적 pass에 지형을 그린다. (6)은 모든 view가 Reuse이고 그림자 지형 그리기가 없다. 끔 run:
// 모든 view가 Uncached이고 (3)부터 그림자 지형은 atlas pass에만 그린다. (e) (5)·(6)의 두 run 표시
// byte가 같고, (6) 화면은 지형 없는 (1) 화면과 지형 픽셀 하한 이상 다르다.
void CheckTerrainScene(const TerrainSceneReadback& cached, const TerrainSceneReadback& uncached,
                       TerrainSceneCheck check) noexcept;

} // namespace sandbox
