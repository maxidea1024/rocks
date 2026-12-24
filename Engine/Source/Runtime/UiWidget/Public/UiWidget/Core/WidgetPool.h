#pragma once

#include <UiWidget/Core/UserWidget.h>

namespace rocks::ui {

struct WidgetPoolEntry {
    ObjectHandle widget;
    SharedPtr<Element> element;
};

// 같은 클래스의 UserWidget을 재사용한다(화면 컨테이너가 클래스로 연 화면). 풀과 대여한 Element는
// 객체 저장소보다 먼저 해제한다.
class ROCKS_UIWIDGET_API WidgetPool final {
public:
    // owningWidget은 풀을 가진 Widget이다(UE FUserWidgetPool의 OwningWidget, 없으면 빈 handle).
    // 엔트리를 그 아래(outer)에 만들어 글꼴·OS 서비스(WidgetTree::FindTextShaper·FindPlatform)를
    // 조상 트리에서 찾게 하고, 대여할 때 소유 플레이어가 없는 엔트리에 owningWidget의 가장 가까운
    // UserWidget 소유 플레이어를 준다. 빈 handle이면 엔트리는 outer가 없어 둘 다 받지 못한다.
    // 풀이 살아 있는 동안 엔트리는 GC root이고 outer인 owningWidget도 함께 살아 있다. 그래서 풀은
    // owningWidget의 Element 쪽이 가진다(owningWidget이 직접 가지면 스스로를 붙잡아 거두어지지
    // 않는다).
    WidgetPool(ObjectRegistry& objects, TypeId widgetClass,
               ObjectHandle owningWidget = {}) noexcept;
    // 남은 엔트리의 OnDestruct는 소멸자에서 돌지 않고 마지막으로 붙었던 앱의 다음 프레임에 돈다.
    // 바로 돌게 하려면 Reset을 먼저 부른다.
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
