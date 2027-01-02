#pragma once

#include <Core/Containers/Array.h>
#include <UiFramework/Assets/UiAssetResolver.h>

namespace rocks {

// 화면에 바로 그리는 텍스처와 머티리얼의 사용을 쥔다(Docs/Design/ScreenCanvas 5장). 처음 쓸 때
// 읽기를 시작하고, IdleFrames 동안 쓰지 않으면 놓는다.
class ROCKS_SCREENCANVAS_API ScreenCanvasImages {
public:
    static constexpr uint32 IdleFrames = 120;

    explicit ScreenCanvasImages(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // 프레임을 시작한다. 해석기가 바뀌었으면 모두 놓는다. 해석기가 없으면 null이다.
    void Begin(ui::UiAssetResolver* resolver) noexcept;
    // 키를 쓴다고 알리고 지금 상태를 돌려준다. 오류: 해석기 없음 NotReady, Acquire 오류.
    Result<ui::UiAssetState> Use(ui::UiAssetKey key) noexcept;
    void Clear() noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

private:
    struct Entry {
        ui::UiAssetLease lease;
        uint32 idle = 0;
    };

    Array<Entry> entries_;
    ui::UiAssetResolver* resolver_ = nullptr;
};

} // namespace rocks
