#include <UiWidget/ViewModel/ViewModelResolver.h>
#include <UiWidget/ViewModel/ViewModelResolver.generated.h>

namespace rocks::ui {

ViewModelResolver::ViewModelResolver(Allocator&) noexcept {
}

Result<ObjectHandle> ViewModelResolver::Resolve(ObjectRegistry&, ObjectHandle, TypeId) noexcept {
    return Result<ObjectHandle>::Failure(ErrorCode::Unsupported);
}

void ViewModelResolver::Release(ObjectRegistry&, ObjectHandle, ObjectHandle) noexcept {
}

} // namespace rocks::ui
