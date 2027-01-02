#pragma once

#include <Core/Result.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks {

class ScreenCanvasComponent;

// ScreenCanvasComponent가 render target에 그리는 길이다(Docs/Design/ScreenCanvas 12.4절).
// ScreenCanvas 모듈이 구현해 ScreenCanvasComponentList에 건다. 서버에는 없다. 스레드: World의 게임
// 스레드.
class ScreenTargetPainter {
public:
    // component.DrawTarget을 그 자리에서 한 번 부르고, 그동안 그린 것을 뒤의 프레임에 target에
    // 남긴다. 오류: DrawTarget의 오류, 짝이 맞지 않은 PushClip과 Pop은 InvalidArgument, 그 밖은
    // ScreenCanvasSubsystem::DrawToRenderTarget과 같다.
    virtual Result<void> PaintTarget(ScreenCanvasComponent& component,
                                     const RenderTargetRef& target) noexcept = 0;

protected:
    ~ScreenTargetPainter() = default;
};

} // namespace rocks
