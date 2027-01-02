#pragma once

#include <RenderData/RenderMaterialDesc.h>

namespace rocks {

// 머티리얼의 artifact가 읽는 파라미터 컬렉션의 배치가 desc가 가진 컬렉션의 배치와 모두 같은가다
// (Docs/Design/MaterialSystem 9.9절). 다르면 컬렉션만 다시 저장하고 머티리얼은 아직 다시 쿠킹하지
// 않은 것이다. 없는 컬렉션은 다시 쿠킹해도 생기지 않으므로 세지 않는다.
bool MaterialCollectionLayoutsMatch(const render::RenderMaterialDesc& desc) noexcept;

} // namespace rocks
