#pragma once

#include "NameFindResult.h"
#include "NameTextTable.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 맞은 이름을 한 줄로 잇는다(Docs/Design/MeshEditor 17.12절 MX9h2 4). 예: "Smile_L, Smile_R, Morph
// targets: Smile, Material parameters: SmileGlow". texts는 result를 찾은
// 쪽의 것이다. 오류: 할당 실패.
Result<Text> MakeNameFindResultText(Allocator& allocator, const NameTextTable& texts,
                                    const NameFindResult& result) noexcept;

} // namespace rocks::editor
