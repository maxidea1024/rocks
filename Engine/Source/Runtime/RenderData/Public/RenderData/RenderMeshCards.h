#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

// 렌더 메시의 카드 기술이다(Docs/Design/Renderer 37.5f절 3.1). 다리 층(WorldIntegration)이 쿠킹한
// 카드로 만들고 렌더러가 Radia 장면에 놓는다.
namespace rocks::render {

// 메시 하나의 카드 수 상한과 방향 수다(쿠킹과 같은 값 — Mesh/StaticMesh/StaticMeshCards.h).
// 방향은 0 = −X, 1 = +X, 2 = −Y, 3 = +Y, 4 = −Z, 5 = +Z다.
inline constexpr uint32 RenderMeshMaxCards = 32;
inline constexpr uint32 RenderMeshCardDirections = 6;

// 카드의 x·y(평면)·z(보는 축)가 메시 공간의 어느 축인가다(0 = X, 1 = Y, 2 = Z).
struct RenderMeshCardAxes {
    uint32 x = 0;
    uint32 y = 1;
    uint32 z = 2;

    bool operator==(const RenderMeshCardAxes&) const noexcept = default;
};

// direction은 RenderMeshCardDirections보다 작아야 한다. z의 부호는 direction의 가장 낮은 bit이고
// 1이 +다.
constexpr RenderMeshCardAxes RenderMeshCardAxesOf(uint32 direction) noexcept {
    return direction / 2 == 0   ? RenderMeshCardAxes{1, 2, 0}
           : direction / 2 == 1 ? RenderMeshCardAxes{0, 2, 1}
                                : RenderMeshCardAxes{0, 1, 2};
}

// 메시 표면 일부를 한 방향에서 덮는 상자다.
struct RenderMeshCard {
    // 메시 공간 가운데(cm)와, 카드 축(x·y·z)마다의 반 크기(cm)다.
    Vec3 center;
    Vec3 halfExtent;
    uint32 direction = 0;
};

// 메시 하나의 카드다.
//
// 사용 예:
//   render::RenderMeshCardsDesc cards;
//   cards.boundsMin = Vec3(-50.0f, -50.0f, -50.0f);
//   cards.boundsMax = Vec3(50.0f, 50.0f, 50.0f);
//   cards.cards = storage.View();
//   mesh.cards = &cards;             // 추가를 적용할 때 복사한다
struct RenderMeshCardsDesc {
    // 카드를 만든 메시 상자(메시 공간 cm)다.
    Vec3 boundsMin;
    Vec3 boundsMax;
    // 삼각형이 거의 양면인 메시다.
    bool mostlyTwoSided = false;
    // 1–RenderMeshMaxCards개다.
    Span<const RenderMeshCard> cards;
};

// 기술을 검사한다: 카드 수, 방향, 유한한 값, 0보다 큰 반 크기, 뒤집히지 않은 상자. 오류:
// InvalidArgument.
ROCKS_RENDERDATA_API Result<void> ValidateRenderMeshCards(const RenderMeshCardsDesc& desc) noexcept;

} // namespace rocks::render
