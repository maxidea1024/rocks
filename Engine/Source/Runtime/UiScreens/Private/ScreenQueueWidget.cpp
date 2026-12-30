#include <UiScreens/ScreenQueueWidget.h>

namespace rocks::ui {

Result<SharedPtr<Element>> ScreenQueueWidget::CreateContainer(ObjectRegistry& objects,
                                                              uint32 user) noexcept {
    auto view = SharedPtr<ScreenQueue>::TryMake(objects.ObjectAllocator(), objects, user, Handle());
    return view ? Result<SharedPtr<Element>>::Success(Move(view.Value()))
                : Result<SharedPtr<Element>>::Failure(view.Error());
}
} // namespace rocks::ui
