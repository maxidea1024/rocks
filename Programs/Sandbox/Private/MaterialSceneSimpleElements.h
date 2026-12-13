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
// 참조는 선 위 표본 점의 투영 픽셀 장면 색(가림은 카메라 → 점 광선과 상자 교차)이다.
namespace sandbox {

inline const rocks::Vec3d SimpleSceneCubeCenter(400.0, 0.0, 0.0);
inline constexpr double SimpleSceneCubeHalf = 50.0;

// World 집합(선 셋·점 하나)과 Foreground 집합(선 하나)의 요소다(정적 수명).
rocks::Span<const rocks::render::RenderSimpleLine> SimpleSceneWorldLines() noexcept;
rocks::Span<const rocks::render::RenderSimplePoint> SimpleSceneWorldPoints() noexcept;
rocks::Span<const rocks::render::RenderSimpleLine> SimpleSceneForegroundLines() noexcept;

// run readback이다(두 경로 장면 색 RGBA16Float, 그 프레임 view).
struct SimpleSceneReadback {
    explicit SimpleSceneReadback(rocks::Allocator& allocator) noexcept
        : forwardColor(allocator), deferredColor(allocator) {
    }

    bool present = false;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> forwardColor;
    rocks::Array<rocks::uint8> deferredColor;
    rocks::render::RenderView forwardView;
    rocks::render::RenderView deferredView;
};

using SimpleSceneCheck = void (*)(bool, const char*) noexcept;

// 두 경로마다 선 표본(가려짐·보임·Foreground), 두께 5 선의 폭, 점 크기를 CPU 참조와 대조한다.
void CheckSimpleScene(const SimpleSceneReadback& run, SimpleSceneCheck check) noexcept;

} // namespace sandbox
