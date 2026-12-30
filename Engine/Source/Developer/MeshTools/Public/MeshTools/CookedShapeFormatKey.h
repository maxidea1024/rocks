#pragma once

#include <AssetNugget/NuggetKey.h>
#include <Physics/PhysicsSettings.h>

namespace rocks {

// 쿠킹 형상 형식의 모든 필드(판, commit, patch, schema, 축, 단위, margin)를 키에 쓴다. 물리 형상을
// 굽는 쿠커의 키는 모두 이것을 담아야 한다. Jolt 판이나 Rocks.patch가 바뀌면 증분 쿠킹도 다시
// 굽는다(Docs/Design/PhysicsModule 9.9.3절).
ROCKS_MESHTOOLS_API void WriteCookedShapeFormatKey(NuggetKeyWriter& writer,
                                                   const PhysicsSettings& settings) noexcept;

} // namespace rocks
