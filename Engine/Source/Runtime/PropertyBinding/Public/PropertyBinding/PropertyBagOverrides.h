#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/PropertyBag.h>

namespace rocks {

class TypeRegistry;

// 매개변수 묶음의 기본값에 바꾼 값만 얹는다(UE MigrateToNewBagInstanceWithOverrides). 매개변수를
// 가진 에셋과 그것을 쓰는 쪽이 같이 쓴다. 바꾸지 않은 매개변수는 에셋의 기본값을 따라간다.
//
// 사용 예:
//   Array<Guid> skipped(allocator);
//   if (auto kept = PropertyBagOverrides::Keep(types, values, overrides, defaults, skipped,
//                                              allocator);
//       !kept) { return kept; }
//   auto parameters = PropertyBagOverrides::Merge(values, defaults, skipped, allocator);
//   for (const Guid& id : skipped) { ... }   // 기본값으로 남은 것
class ROCKS_PROPERTYBINDING_API PropertyBagOverrides {
public:
    // values에 ids가 가리킨 서술만 남긴다. values나 defaults에 없는 id와, 형식이 달라 defaults에
    // 넣을 수 없는 id는 skipped에 더한다. 그래서 values의 형식이 등록에서 빠졌어도 된다. 오류:
    // 할당 실패, 묶음 배치 만들기의 오류.
    static Result<void> Keep(TypeRegistry& types, PropertyBag& values, Span<const Guid> ids,
                             const PropertyBag& defaults, Array<Guid>& skipped,
                             Allocator& allocator) noexcept;

    // defaults의 사본에 values의 값을 같은 id로 얹는다. defaults에 없거나 형식이 맞지 않아 얹지
    // 못한 id는 skipped에 더한다. 오류: 할당 실패.
    static Result<PropertyBag> Merge(const PropertyBag& values, const PropertyBag& defaults,
                                     Array<Guid>& skipped, Allocator& allocator) noexcept;
};

} // namespace rocks
