#include <UiFramework/Effects/CachePanel.h>

namespace rocks::ui {

CachePanel::CachePanel(Allocator& allocator) noexcept : SizeBox(allocator), cache_(allocator) {
}

void CachePanel::SetCanCache(bool canCache) noexcept {
    if (canCache_ == canCache) {
        return;
    }

    canCache_ = canCache;
    // 끈 동안의 변경은 지역 기록에 반영되지 않는다. 옛 기록을 놓아 다시 켤 때 처음부터 그린다.
    cache_.Reset();
    InvalidatePaintPlan();
}

bool CachePanel::CanCache() const noexcept {
    return canCache_;
}

CacheRoot* CachePanel::LocalPaintCache() const noexcept {
    return canCache_ ? &cache_ : nullptr;
}

} // namespace rocks::ui
