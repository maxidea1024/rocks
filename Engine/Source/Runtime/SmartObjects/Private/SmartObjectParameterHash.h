#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/PropertyBag.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 매개변수 묶음의 해시다. PropertyBagIdentical이 같다고 하는 두 묶음은 해시도 같다. 실행 중에만
// 쓴다. 이름과 문구, 컨테이너의 원소는 섞지 않으므로 해시가 같아도 값은 다를 수 있다. 오류:
// PropertyBagIdentical과 같다.
Result<uint64> HashSmartObjectParameters(ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         const PropertyBag& parameters,
                                         Allocator& allocator) noexcept;

} // namespace rocks
