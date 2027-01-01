#pragma once

#include <Core/Error.h>
#include <WorldIntegration/Rendering/RenderMaterialHoldState.h>

namespace rocks {

// 미리 쥔 머티리얼의 상태와 까닭이다(RenderMaterialHold::State와 Error).
struct RenderMaterialHoldStatus {
    RenderMaterialHoldState state = RenderMaterialHoldState::Loading;
    // Failed의 까닭이다. Ready인데 읽지 못한 텍스처가 있으면 DependencyFailed다. 그 밖에는
    // None이다.
    ErrorCode error = ErrorCode::None;

    bool operator==(const RenderMaterialHoldStatus&) const noexcept = default;
};

} // namespace rocks
