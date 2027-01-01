#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Navigation/NavInstanceCell.h>

namespace rocks {

// 칸을 인스턴스마다 하나씩 두는 최대 인스턴스 수다. 넘으면 수평 격자로 묶는다.
inline constexpr usize NavMaxInstanceCells = 1024;

// 형상 한 벌을 여러 자리에 놓은 navmesh 입력이다(Docs/Design/Navigation 13.2절 — UE
// FNavDataPerInstanceTransformDelegate를 단 요소). 인스턴스마다 삼각형으로 펴지 않고 tile을 짓는
// worker가 그 tile에 닿는 인스턴스만 편다. Create로 만들고 그 뒤에는 바꾸지 않는다.
//
// 사용 예:
//   auto surface = NavInstancedSurface::Create(Move(vertices), Move(indices), Move(transforms));
//   if (surface && surface.Value()) {
//       (void)geometry.AddInstancedSurface(surface.Value());
//   }
//
// 스레드: 만든 뒤 바뀌지 않으므로 여러 스레드가 함께 읽어도 된다.
struct ROCKS_NAVIGATION_API NavInstancedSurface {
    NavInstancedSurface() noexcept;

    // 형상 공간의 삼각형(감김은 NavGeometry와 같다)과 인스턴스마다 월드 transform이다. 월드 상자가
    // 비유한이거나 너무 먼 인스턴스는 빼고, skipped가 있으면 뺀 수를 적는다. 남은 인스턴스나
    // 삼각형이 없으면 null로 성공한다. fills면 표면 아래를 채운다(11.3절). 오류:
    // InvalidArgument(번호 수가 3의 배수가 아님, 범위 밖 번호, 비유한 꼭짓점, 32 bit를 넘는 수),
    // OutOfMemory.
    static Result<SharedPtr<const NavInstancedSurface>>
    Create(Array<Vec3d>&& vertices, Array<uint32>&& indices, Array<Transform>&& transforms,
           bool fills = false, usize* skipped = nullptr) noexcept;

    // 형상이 같은지다(삼각형과 채우기 값 — 인스턴스는 보지 않는다).
    bool SameShape(const NavInstancedSurface& other) const noexcept;

    // toWorld에 놓은 인스턴스 하나의 월드 상자다. 표면에서 빼는 자리(비유한이거나 너무 멂)면
    // 유효하지 않은 상자다.
    Box<double> InstanceBox(const Transform& toWorld) const noexcept;

    // 월드 상자에 닿는 칸이 있는지다(경계 포함).
    bool Touches(const Box<double>& box) const noexcept;

    Array<Vec3d> vertices;
    Array<uint32> indices;
    Box<double> localBounds;
    Array<Transform> transforms;
    // 인스턴스마다 월드 상자다(localBounds의 꼭짓점 8개를 옮겨 감싼다).
    Array<Box<double>> boxes;
    Array<NavInstanceCell> cells;
    // 칸 차례로 늘어놓은 인스턴스 번호다(칸 안에서 오름차순).
    Array<uint32> cellInstances;
    Box<double> bounds;
    bool fillUnderneath = false;

private:
    Result<void> BuildCells() noexcept;
};

} // namespace rocks
