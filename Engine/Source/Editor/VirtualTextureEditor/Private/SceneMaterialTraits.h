#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <World/Materials/SceneMaterialRef.h>

namespace rocks {

class RenderSceneConnection;

} // namespace rocks

namespace rocks::editor {

// 장면이 material을 그리는 셰이더의 특성이다(Docs/Design/VirtualTexture 9.1.3절). 읽거나 컴파일하는
// 중이라 아직 모르면 거짓이다. 로드에 실패한 머티리얼은 장면이 대신 쓰는 엔진 기본 머티리얼로
// 답한다.
bool FindSceneMaterialTraits(const RenderSceneConnection& scene, const SceneMaterialRef& material,
                             material::MaterialShaderTraitsFixed& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
