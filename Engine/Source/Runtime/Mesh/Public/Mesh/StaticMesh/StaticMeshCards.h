#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

// 정적 메시의 쿠킹 카드다(Docs/Design/Renderer 37.5e절 RD3a, UE FMeshCardsBuildData).
namespace rocks {

// 메시 하나의 카드 수 상한이다(셰이더가 32 bit mask로 고른다).
inline constexpr uint32 StaticMeshMaxCards = 32;
// 카드가 보는 방향 수다: 0 = −X, 1 = +X, 2 = −Y, 3 = +Y, 4 = −Z, 5 = +Z.
inline constexpr uint32 StaticMeshCardDirections = 6;

// 카드의 세 축이다(메시 공간 단위 벡터). x·y는 카드 평면이고 z는 카드가 보는 쪽(바깥)이다.
struct StaticMeshCardAxes {
    Vec3 x;
    Vec3 y;
    Vec3 z;
};

// 방향 번호의 축이다. direction은 StaticMeshCardDirections보다 작아야 한다.
//
// 사용 예:
//   const StaticMeshCardAxes axes = StaticMeshCardAxesOf(card.direction);
//   const Vec3 corner = card.center + axes.x * card.halfExtent.x + axes.z * card.halfExtent.z;
ROCKS_MESH_API StaticMeshCardAxes StaticMeshCardAxesOf(uint32 direction) noexcept;

// 메시 표면 일부를 한 방향에서 덮는 상자다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct StaticMeshCard {
    ROCKS_GENERATED_BODY()

    // 메시 공간 가운데(cm)다.
    ROCKS_PROPERTY() Vec3 center {};
    // 카드 축(StaticMeshCardAxesOf의 x·y·z)마다의 반 크기(cm)다.
    ROCKS_PROPERTY() Vec3 halfExtent {};
    // 보는 방향이다(StaticMeshCardDirections).
    ROCKS_PROPERTY() uint32 direction = 0;
};

// 메시를 덮는 카드 묶음이다. 에디터 패키지·서버 쿠킹·거리장이 없는 메시는 비어 있다.
//
// 사용 예:
//   for (const StaticMeshCard& card : mesh.cards.cards) { Capture(card); }
ROCKS_STRUCT()
struct StaticMeshCards {
    ROCKS_GENERATED_BODY()

    explicit StaticMeshCards(Allocator& allocator) noexcept : cards(allocator) {
    }

    bool IsPresent() const noexcept {
        return !cards.IsEmpty();
    }

    // 비운다(할당기는 그대로).
    void Reset() noexcept {
        bounds = Box<double>{};
        mostlyTwoSided = false;
        cards.Clear();
    }

    // 카드를 만든 메시 상자다(메시 공간 cm — 값은 float로 정확하다).
    ROCKS_PROPERTY() Box<double> bounds {};
    // 양면 섹션이 넷에 하나를 넘는 메시다(StaticMeshDistanceField와 같은 판정).
    ROCKS_PROPERTY() bool mostlyTwoSided = false;
    // 방향 순서이고, 한 방향 안에서는 표면을 많이 덮는 순서다.
    ROCKS_PROPERTY() Array<StaticMeshCard> cards;
};

} // namespace rocks
