#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialAttributeEntry.h>

namespace rocks::terrain_material {

// entries의 속성 id 가운데 out에 없는 것을 뒤에 더한다. 섞을 속성의 목록을 만들 때 입력마다 부른다.
Result<void> CollectAttributes(Span<const material::MaterialAttributeEntry> entries,
                               Array<Guid>& out) noexcept;

// 상수 하나로 채울 수 있는 엔진 속성의 id 가운데 out에 없는 것을 뒤에 더한다. shading model과
// 표면, 속성 집합 자신은 상수로 채울 수 없다. custom 출력을 내는 속성은 어느 입력이 설정했을 때만
// 섞는다(UE도 입력 사슬에 그 속성을 설정한 노드가 있을 때만 그 출력을 만든다).
Result<void> CollectConstantAttributes(Array<Guid>& out) noexcept;

} // namespace rocks::terrain_material
