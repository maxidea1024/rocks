#pragma once

#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::bake_session {

// world에서 에셋이 level인 Level이다. 레벨 인스턴스는 주 Level의 자료를 쓰므로 빼고 찾는다. 없으면
// null이다.
ObjectHandle FindLevelByAsset(World& world, AssetId level) noexcept;

} // namespace rocks::bake_session
