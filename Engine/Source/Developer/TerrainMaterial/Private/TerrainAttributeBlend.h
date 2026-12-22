#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialAttributeEntry.h>

namespace rocks::terrain_material {

// entries에 id인 칸이 있는가다.
bool HasAttribute(Span<const material::MaterialAttributeEntry> entries, Guid id) noexcept;

// entries의 속성 id 가운데 out에 없는 것을 뒤에 더한다. 섞을 속성의 목록을 만들 때 입력마다 부른다.
Result<void> CollectAttributes(Span<const material::MaterialAttributeEntry> entries,
                               Array<Guid>& out) noexcept;

} // namespace rocks::terrain_material
