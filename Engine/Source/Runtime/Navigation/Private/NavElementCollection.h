#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NavAreaTable;
class NavCollectWarnings;
class World;
struct NavGeometry;
struct PhysicsSettings;

} // namespace rocks

namespace rocks::navigation {

struct NavDynamicState;
struct NavFrozenRange;

// 고정 형상 source에서 한 요소(range)의 삼각형, heightfield, 인스턴스 표면을 geometry 뒤에 더한다.
// heightfield 샘플과 인스턴스 표면은 공유한다. box가 있으면 그 상자에 닿지 않는 인스턴스 표면은
// 뺀다. 오류: OutOfMemory(geometry는 더하던 중일 수 있다).
Result<void> AppendFrozenSurface(const NavGeometry& source, const NavFrozenRange& range,
                                 const Box<double>* box, NavGeometry& geometry) noexcept;

// box와 닿는 요소의 형상과 modifier를 handle 순으로 geometry 뒤에 더한다. tile 다시 짓기와 디버그
// 표시가 같이 쓴다. 고정 형상이 있으면(DynamicModifiersOnly) 고정 색인도 찾고, 따라가는 색인에 없는
// handle은 고정 형상을 쓴다. 인스턴스 표면은 색인이 쥔 것을 공유하고, box에 닿는 칸이 없으면
// 더하지 않는다(13.2절). handles는 부른 쪽이 다시 쓰는 임시 배열이다. link는 더하지 않는다.
// 오류: 색인 질의와 수집의 오류.
//
// 스레드: World의 게임 스레드 전용이다.
Result<void> CollectElementsInBox(World& world, const PhysicsSettings& physics,
                                  const NavAreaTable& areas, const NavDynamicState& state,
                                  const Box<double>& box, Array<ObjectHandle>& handles,
                                  NavCollectWarnings& warnings, NavGeometry& geometry) noexcept;

// 따라가는 색인과 고정 색인의 모든 요소를 handles 뒤에 더한다(차례는 정하지 않는다).
Result<void> ListFollowedElements(const NavDynamicState& state,
                                  Array<ObjectHandle>& handles) noexcept;

// CollectElementsInBox와 같은 규칙으로, 찾는 대신 받은 handles를 모은다. handles는 handle 순으로
// 정렬하고, 같은 handle은 한 번만 더한다. 고정 형상이 켜져 있어야 한다.
Result<void> CollectListedElements(World& world, const PhysicsSettings& physics,
                                   const NavAreaTable& areas, const NavDynamicState& state,
                                   Array<ObjectHandle>& handles, NavCollectWarnings& warnings,
                                   NavGeometry& geometry) noexcept;

} // namespace rocks::navigation
