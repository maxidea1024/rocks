#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <NetReplication/NetTypeSchema.h>

namespace rocks {
class NamePool;
} // namespace rocks

namespace rocks::net {

// 객체의 복제 필드를 모두 양자화해 낸 해시다. 같은 schema면 값이 같은 두 프로세스에서 같다. 이름과
// 에셋은 글자와 ID로 더한다. ObjectRegistry에 없는 객체(ClassDefaultInstance)를 견줄 때 쓴다. 객체
// 참조는 모두 null로 본다.
//
// 사용 예:
//   ClassDefaultInstance defaults;
//   if (auto made = defaults.Create(allocator, type.Type()); !made) { return made; }
//   auto hash = HashNetValues(type, defaults.Get(), objects.Names());
//
// 오류: OutOfMemory. 보낼 수 없는 값은 오류가 아니라 그 까닭을 더한다.
ROCKS_NETREPLICATION_API Result<ContentHash>
HashNetValues(const NetTypeSchema& type, const Object& object, NamePool* names) noexcept;

} // namespace rocks::net
