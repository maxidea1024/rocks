#pragma once

#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>
#include <ScreenCanvas/ScreenCanvasSource.h>

namespace rocks {

class World;

// ScreenCanvasComponent 하나를 부르는 소스다(Docs/Design/ScreenCanvas 12.2절).
// ScreenCanvasSubsystem이 갖는다. 핸들만 쥐고 부를 때마다 컴포넌트가 아직 그릴 수 있는지를 다시
// 본다.
class ScreenCanvasComponentSource final : public ScreenCanvasSource {
public:
    ScreenCanvasComponentSource(World& world, ObjectHandle component,
                                Allocator& allocator) noexcept;

    ObjectHandle Component() const noexcept {
        return component_;
    }

    int32 Priority() const noexcept {
        return priority_;
    }

    // 컴포넌트의 priority를 다시 읽는다. 바뀌었으면 참이다.
    bool RefreshPriority() noexcept;

    void DrawScreen(ScreenCanvas& canvas) noexcept override;
    void OnHitArea(const ScreenHitEvent& event) noexcept override;

private:
    World& world_;
    Allocator& allocator_;
    ObjectHandle component_;
    int32 priority_ = 0;
    // 컴포넌트마다 한 번만 알린다.
    bool warnedFailure_ = false;
    bool warnedScopes_ = false;
};

} // namespace rocks
