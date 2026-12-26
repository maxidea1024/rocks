#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderSimpleElements.h>
#include <Renderer/RenderView.h>

// 장면 X(단순 요소 일반 경로 — Docs/Design/Renderer 39.5a절 RS13a)다. 상자 하나(중심 (400, 0, 0),
// 반 크기 50 cm)와 선 넷·점 하나를 그린다: World 선 셋(상자 뒤 x 500 — 가운데가 가려진다, 상자 앞
// x 300, 상자 앞 두께 5), Foreground 선 하나(상자 뒤 — 늘 보인다), World 점 하나(크기 6). CPU
// 참조는 선 위 표본 점의 투영 픽셀 장면 색(가림은 카메라 → 점 광선과 상자 교차)이다. World sprite
// 하나(39.5c절 RS13c — 상자 앞 아래, 32×32 픽셀, 4×4 시험 텍스처: 왼쪽 반 불투명 흰색, 오른쪽 반
// 알파 0, 기준 0.5)도 그린다.
namespace sandbox {

inline const rocks::Vec3d SimpleSceneCubeCenter(400.0, 0.0, 0.0);
inline constexpr double SimpleSceneCubeHalf = 50.0;
// sprite 시험 텍스처 한 변(텍셀)과 RGBA8 바이트 수다.
inline constexpr rocks::uint32 SimpleSceneSpriteTextureSize = 4;
inline constexpr rocks::uint32 SimpleSceneSpriteTextureBytes =
    SimpleSceneSpriteTextureSize * SimpleSceneSpriteTextureSize * 4;

// sprite 시험 텍스처(RGBA8 Unorm, 행 우선 — 왼쪽 두 열 (255, 255, 255, 255), 오른쪽 두 열 알파 0)를
// 채운다.
void FillSimpleSceneSpriteTexels(rocks::uint8 (&texels)[SimpleSceneSpriteTextureBytes]) noexcept;
// 장면 X sprite다(텍스처는 호출자가 올린 시험 텍스처).
rocks::render::RenderSimpleSprite
SimpleSceneSprite(rocks::render::RenderTextureRef texture) noexcept;

// World 집합(선 셋·점 하나)과 Foreground 집합(선 하나)의 요소다(정적 수명).
rocks::Span<const rocks::render::RenderSimpleLine> SimpleSceneWorldLines() noexcept;
rocks::Span<const rocks::render::RenderSimplePoint> SimpleSceneWorldPoints() noexcept;
rocks::Span<const rocks::render::RenderSimpleLine> SimpleSceneForegroundLines() noexcept;
// World 삼각형 하나(39.5d절 RS13d1 — 꼭짓점 하나는 상자 앞, 둘은 상자 안이라 일부가 가려진다)다.
rocks::Span<const rocks::render::RenderSimpleTriangle> SimpleSceneWorldTriangles() noexcept;
// Foreground 삼각형 둘(39.5f절 — 상자 위 빈 자리에 앞뒤로 겹치고 뒤엣것을 나중에 넣는다)이다. 그룹
// 가림을 켠 집합이면 앞 색이, 끈 집합이면 나중 색이 남는다.
rocks::Span<const rocks::render::RenderSimpleTriangle> SimpleSceneGroupTriangles() noexcept;

// run 종류다(39.5b절 RS13b): 집합의 수집(Normal·Debug·Editor)과 view가 에디터 view인가다.
// EditorOnGameView는 Editor 수집을 에디터가 아닌 view로 그린다(PC9a가 없어야 한다).
enum class SimpleSceneMode : rocks::uint8 {
    Normal,
    Debug,
    Editor,
    EditorOnGameView
};

// run readback이다(두 경로 장면 색 RGBA16Float·표시 RGBA8 sRGB, 그 프레임 view, PC9a·PC9b pass 수).
struct SimpleSceneReadback {
    explicit SimpleSceneReadback(rocks::Allocator& allocator) noexcept
        : forwardColor(allocator), deferredColor(allocator), forwardDisplay(allocator),
          deferredDisplay(allocator) {
    }

    bool present = false;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> forwardColor;
    rocks::Array<rocks::uint8> deferredColor;
    rocks::Array<rocks::uint8> forwardDisplay;
    rocks::Array<rocks::uint8> deferredDisplay;
    rocks::uint32 editorPasses = 0;
    rocks::uint32 debugPasses = 0;
    // 단순 요소 그룹 깊이 pass 수다(39.5f절).
    rocks::uint32 groupDepthPasses = 0;
    rocks::render::RenderView forwardView;
    rocks::render::RenderView deferredView;
};

using SimpleSceneCheck = void (*)(bool, const char*) noexcept;

// 두 경로마다 선 표본(가려짐·보임·Foreground), 두께 5 선의 폭, 점 크기를 CPU 참조와 대조한다.
// sprite는 왼쪽 반 안쪽이 sprite 색(선형)이고 오른쪽 반 안쪽이 버려져 sprite 밖 같은 줄 상자 픽셀과
// 같다. 삼각형은 상자 앞 표본이 삼각형 색이고 상자 안 표본은 아니다.
void CheckSimpleScene(const SimpleSceneReadback& run, SimpleSceneCheck check) noexcept;

// 합성 run을 대조한다(39.5b절 RS13b — 39.4절 (b)·(c)·(d)): 표시 대상에서 선 표본의 보임·가림이 일반
// run의 판정과 같고(Debug는 가림이면 없음, Editor는 가림이면 어둡게 dither), 보이는 선 픽셀이 입력
// sRGB 바이트와 같으며(±1) 일반 run의 같은 픽셀은 tone map을 받아 다르다. pass 수: Debug run은
// PC9b 2(view 둘), Editor run은 PC9a 2, EditorOnGameView는 PC9a 0이고 선이 없다. sprite는 왼쪽 반
// 안쪽이 입력 sRGB 바이트(±1), 오른쪽 반 안쪽은 sprite 밖 같은 줄 픽셀과 같다(EditorOnGameView는
// sprite가 없다). 삼각형은 앞 표본이 입력 sRGB(±1), 가려진 표본은 그 색이 아니다(게임 view는 앞
// 표본도 아니다).
void CheckSimpleSceneComposite(const SimpleSceneReadback& normal,
                               const SimpleSceneReadback& composite, SimpleSceneMode mode,
                               SimpleSceneCheck check) noexcept;

} // namespace sandbox
