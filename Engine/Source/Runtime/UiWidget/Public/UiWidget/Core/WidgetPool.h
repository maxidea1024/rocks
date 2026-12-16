#pragma once

#include <UiWidget/Core/UserWidget.h>

namespace rocks::ui {

struct WidgetPoolEntry {
    ObjectHandle widget;
    SharedPtr<Element> element;
};

// 같은 클래스의 목록 엔트리를 재사용한다. 풀과 대여한 Element는 객체 저장소보다 먼저 해제한다.
class ROCKS_UIWIDGET_API WidgetPool final {
public:
    // owningWidget은 목록을 가진 Widget이다(없으면 빈 handle). 대여할 때 소유 플레이어가 없는
    // 엔트리에 owningWidget의 가장 가까운 UserWidget 소유 플레이어를 준다(UE FUserWidgetPool의
    // OwningWidget). 엔트리는 outer가 없어 스스로 조상을 찾지 못하기 때문이다.
    WidgetPool(ObjectRegistry& objects, TypeId widgetClass,
               ObjectHandle owningWidget = {}) noexcept;
    ~WidgetPool() noexcept;
    WidgetPool(const WidgetPool&) = delete;
    WidgetPool& operator=(const WidgetPool&) = delete;

    Result<WidgetPoolEntry> Acquire() noexcept;
    // 화면에서 분리한 뒤 반납한다. Element까지 보관하면 다음 대여에서 구성 알림을 생략한다.
    Result<void> Release(ObjectHandle widget, bool cacheElement) noexcept;
    Result<void> Reset() noexcept;
    usize ActiveCount() const noexcept;
    usize InactiveCount() const noexcept;

private:
    struct Entry {
        RootRef<UserWidget> widget;
        SharedPtr<Element> element;
    };

    ObjectRegistry& objects_;
    TypeId widgetClass_;
    ObjectHandle owningWidget_;
    Array<Entry> entries_;
    usize activeCount_ = 0;
    bool updating_ = false;
};

} // namespace rocks::ui
