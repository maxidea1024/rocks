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

// box와 닿는 요소의 형상과 modifier를 handle 순으로 geometry 뒤에 더한다. tile 다시 짓기와 디버그
// 표시가 같이 쓴다. withGeometry가 거짓이면 형상 요소를 뺀다(저장한 표면에서 지을 때 — 14.5절).
// 인스턴스 표면은 색인이 쥔 것을 공유하고, box에 닿는 칸이 없으면 더하지 않는다(13.2절). handles는
// 부른 쪽이 다시 쓰는 임시 배열이다. link는 더하지 않는다. 오류: 색인 질의와 수집의 오류.
//
// 스레드: World의 게임 스레드 전용이다.
Result<void> CollectElementsInBox(World& world, const PhysicsSettings& physics,
                                  const NavAreaTable& areas, const NavDynamicState& state,
                                  const Box<double>& box, bool withGeometry,
                                  Array<ObjectHandle>& handles, NavCollectWarnings& warnings,
                                  NavGeometry& geometry) noexcept;

} // namespace rocks::navigation
