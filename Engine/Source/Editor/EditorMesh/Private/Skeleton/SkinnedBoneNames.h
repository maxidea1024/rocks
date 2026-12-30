#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class NamePool;
struct SkinnedMeshShared;

} // namespace rocks

namespace rocks::editor {

// 로드한 메시의 본 bone의 이름을 편집기의 이름으로 바꾼다. 로드한 메시는 다른 pool의 이름을 쓸 수
// 있어 글로 찾는다. 편집기가 모르는 이름이거나 본이 없으면 None이다.
//
// 사용 예:
//   auto name = FindSkinnedBoneName(mesh, 3, *registry.Names());
//   if (name && !name.Value().IsNone()) { ... }
//
// 오류: 메시에 pool이 없음 InvalidArgument, 이름 읽기의 오류.
Result<Name> FindSkinnedBoneName(const SkinnedMeshShared& mesh, uint32 bone,
                                 NamePool& names) noexcept;

} // namespace rocks::editor
