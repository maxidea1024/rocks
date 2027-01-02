#pragma once

#include <Core/Memory/Allocator.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 재생 막대에 보이는 지금 자리와 길이다(예: "0.46 / 1.10 s"). 둘 다 초다.
Text AnimationPreviewPositionText(double position, double length, Allocator& allocator) noexcept;

} // namespace rocks::editor
