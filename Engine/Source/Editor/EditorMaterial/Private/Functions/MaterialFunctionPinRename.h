#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::editor {

struct GraphNodePropertyChange;

// 이름을 고친 함수 입력이나 출력이 다른 것과 겹치면 겹치지 않는 이름으로 바꾼다
// (Docs/Design/MaterialEditor 15.6절 5). 빈 이름은 처음 이름("In"·"Result")이 된다. 이름을
// 고치지 않은 편집은 그대로다. UE는 겹친 이름을 물리고 대화상자를 띄운다.
//
// 오류: 할당 실패, 속성 Record 오류.
Result<void> KeepFunctionPinNamesUnique(Allocator& allocator,
                                        const material::MaterialNodeCatalog& catalog,
                                        GraphNodePropertyChange& change) noexcept;

} // namespace rocks::editor
