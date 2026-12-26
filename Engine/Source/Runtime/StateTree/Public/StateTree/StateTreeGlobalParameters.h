#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/PropertyBag.h>

namespace rocks {

class StateTreeTemplate;
class TypeRegistry;

// templ을 돌릴 전역 매개변수를 만든다(UE FStateTreeReference::GetGlobalParameters — Docs/Design/
// StateTree 12.7절). 에셋의 기본값에 values 가운데 overrides가 가리킨 서술만 id로 얹는다. 결과는
// StateTreeStartParameters::globalParameters에 준다.
//
// 에셋에 없거나 형식이 맞지 않는 서술과, property ref인 서술은 Warning 뒤 기본값이다. 오류:
// values의 struct 형식이 types에 없으면 NotFound, 할당 실패 OutOfMemory.
//
// 사용 예:
//   auto made = MakeStateTreeGlobalParameters(types, templ, reference.parameters,
//                                             reference.parameterOverrides.View(), allocator);
//   if (!made) { return Result<void>::Failure(made.Error()); }
//   StateTreeStartParameters start;
//   start.globalParameters = &made.Value();
ROCKS_STATETREE_API Result<PropertyBag>
MakeStateTreeGlobalParameters(TypeRegistry& types, const StateTreeTemplate& templ,
                              const PropertyBag& values, Span<const Guid> overrides,
                              Allocator& allocator) noexcept;

} // namespace rocks
