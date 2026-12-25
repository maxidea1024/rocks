#pragma once

#include "NameFindResult.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

// 맞은 이름을 한 줄로 잇는다(Docs/Design/MeshEditor 17.12절 MX9h2 4). 예: "Smile_L, Smile_R, Morph
// targets: Smile, Material parameters: SmileGlow". 오류: 이름과 할당의 오류.
Result<Text> MakeNameFindResultText(Allocator& allocator, NamePool& names,
                                    const NameFindResult& result) noexcept;

} // namespace rocks::editor
