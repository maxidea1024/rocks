#pragma once

#include <Object/AssetId.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::bake_session {

// 게시한 data를 world에서 에셋이 level인 Level에 적용한다. 레벨 인스턴스는 주 Level의 자료를 쓰므로
// 건너뛴다. 그런 Level이 없거나 지우는 중이면 할 일이 없고 참이다. World가 바빠서 지금 할 수 없으면
// 거짓이다. 다음 프레임에 다시 부른다.
ROCKS_IGNIS_API bool ApplyLightingData(World& world, AssetId level, AssetId data) noexcept;

} // namespace rocks::bake_session
