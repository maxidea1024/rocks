#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VirtualTextureStatusIssue.h"

#include <Core/Containers/Span.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 상태 행의 글이다(Docs/Design/VirtualTexture 9.1.3절). 문제마다 한 줄이고, issues가 비었으면
// 무효다.
Text VirtualTextureStatusText(Span<const VirtualTextureStatusIssue> issues) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
