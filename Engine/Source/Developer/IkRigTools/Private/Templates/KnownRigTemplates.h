#pragma once

#include "RigTemplate.h"

#include <Core/Containers/Span.h>

namespace rocks {

// 템플릿 하나를 주는 함수다.
using RigTemplateSource = const RigTemplate& (*)() noexcept;

// 알려진 뼈대 모두다. 맞는 본의 수가 같으면 앞의 것을 쓴다.
//
//   for (const RigTemplateSource source : KnownRigTemplates()) { const RigTemplate& table =
//   source(); }
ROCKS_IKRIGTOOLS_API Span<const RigTemplateSource> KnownRigTemplates() noexcept;

} // namespace rocks
