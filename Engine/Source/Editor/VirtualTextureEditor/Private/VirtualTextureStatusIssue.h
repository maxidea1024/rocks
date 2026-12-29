#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VirtualTextureStatusProblem.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks::editor {

// 상태 행의 한 줄이다(Docs/Design/VirtualTexture 9.1.3절).
struct VirtualTextureStatusIssue {
    static constexpr uint32 NoElement = NumericLimits<uint32>::Max();

    VirtualTextureStatusProblem problem = VirtualTextureStatusProblem::VolumeHasNoTexture;
    // 가상 텍스처 목록의 칸이다. 칸의 문제가 아니면 NoElement다.
    uint32 element = NoElement;

    bool operator==(const VirtualTextureStatusIssue&) const noexcept = default;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
