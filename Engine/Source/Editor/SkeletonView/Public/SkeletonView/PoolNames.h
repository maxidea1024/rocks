#pragma once

#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

// from의 이름 name과 글이 같은 to의 이름이다. 편집기의 문서와 미리보기의 메시는 이름 pool이 다를 수
// 있어 그 사이에서 이름을 견줄 때 쓴다. to에 없으면 None이다. 오류: name을 읽지 못함.
//
// 사용 예:
//   const Result<Name> known = FindNameIn(*mesh.names, target.name, documentNames);
//   if (known && !known.Value().IsNone()) { ... }
ROCKS_SKELETONVIEW_API Result<Name> FindNameIn(NamePool& from, Name name, NamePool& to) noexcept;

} // namespace rocks::editor
