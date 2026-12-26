#pragma once

#include "ClothPaintTool.h"

#include <Core/Delegate.h>
#include <Core/Move.h>

namespace rocks::editor {

// 스킨 메시 창 하나의 천 칠하기 상태다(Docs/Design/MeshEditor 14.6절): 켜짐과 고른 도구. Clothing
// 탭이 쥔다. 저장하지 않으므로 창마다 꺼진 채 Brush로 시작한다. 소유 스레드 전용이다.
class ClothPaintMode final {
public:
    ClothPaintMode() noexcept = default;

    ClothPaintMode(const ClothPaintMode&) = delete;
    ClothPaintMode& operator=(const ClothPaintMode&) = delete;

    bool IsActive() const noexcept {
        return active_;
    }

    ClothPaintTool Tool() const noexcept {
        return tool_;
    }

    void SetActive(bool active) noexcept {
        if (active_ != active) {
            active_ = active;
            changed_.ExecuteIfBound();
            activeChanged_.ExecuteIfBound();
        }
    }

    void SetTool(ClothPaintTool tool) noexcept {
        if (tool_ != tool) {
            tool_ = tool;
            changed_.ExecuteIfBound();
        }
    }

    // 켜짐이나 도구가 바뀔 때마다 부른다(하나만 — 탭 내용). 부르는 동안 다시 걸 수 없다.
    void SetOnChanged(Delegate<void()>&& changed) noexcept {
        changed_ = Move(changed);
    }

    // 켜짐이 바뀔 때마다 부른다(하나만 — viewport 도구). SetOnChanged 뒤에 부르고, 부르는 동안 다시
    // 걸 수 없다.
    void SetOnActiveChanged(Delegate<void()>&& changed) noexcept {
        activeChanged_ = Move(changed);
    }

private:
    bool active_ = false;
    ClothPaintTool tool_ = ClothPaintTool::Brush;
    Delegate<void()> changed_;
    Delegate<void()> activeChanged_;
};

} // namespace rocks::editor
