#pragma once

#include <UiCore/CacheRoot.h>
#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

// 내용 하나의 그리기 기록을 보존하는 컨테이너다(UE SInvalidationPanel·UInvalidationBox —
// Docs/Design/UiToolkit 53.10.2절). 창은 배치나 트리가 바뀌면 기록을 처음부터 다시 만드는데, 이 판
// 아래가 그대로면 OnPaint를 부르지 않고 앞 기록을 옮겨 쓴다. 자주 바뀌는 화면 옆의 잘 바뀌지 않는
// 큰 가지를 감싼다. 창 cache를 쓰지 않는 기록(Application::BuildPaintList)에서도 내용을 재사용한다.
//
// 아래 어느 것이든 바뀌면 그 프레임에는 다시 그린다: 자리·크기·layer, 물려받은 불투명도·전경색·
// 비활성·픽셀 맞춤·clip, 내용의 배치나 그림. 매 프레임 그리는 요소(SetVolatile)나 지연 그리기
// 요소가 안에 있으면 재사용하지 않는다.
//
// 사용 예:
//   auto panel = SharedPtr<CachePanel>::TryMake(allocator, allocator);
//   panel.Value()->TryAddChild(statusBars);
class ROCKS_UIFRAMEWORK_API CachePanel final : public SizeBox {
    ROCKS_UI_ELEMENT(CachePanel, SizeBox)

public:
    explicit CachePanel(Allocator& allocator) noexcept;

    // 재사용 여부다(UE bCanCache). 기본은 참이다. 끄면 내용을 늘 새로 그리는 보통 컨테이너다.
    // 결과 화면은 같다 — 재사용이 의심스러울 때 견주거나, 내용이 매번 바뀌는 동안 끈다.
    void SetCanCache(bool canCache) noexcept;
    bool CanCache() const noexcept;

protected:
    CacheRoot* LocalPaintCache() const noexcept override;

private:
    mutable CacheRoot cache_;
    bool canCache_ = true;
};

} // namespace rocks::ui
