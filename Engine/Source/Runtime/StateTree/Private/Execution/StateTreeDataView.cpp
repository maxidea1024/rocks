#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeDataView.h>

// 문맥·외부 data view다(Docs/Design/StateTree 6.5절).

namespace rocks {

StateTreeDataView StateTreeDataView::Struct(const TypeLease& type, void* memory) noexcept {
    if (type.Kind() != TypeKind::Struct || memory == nullptr) {
        platform::Fatal("StateTreeDataView::Struct needs a struct type and a value");
    }

    StateTreeDataView view;
    view.type_ = &type;
    view.memory_ = memory;
    return view;
}

StateTreeDataView StateTreeDataView::Object(const TypeLease& type, ObjectHandle object) noexcept {
    if (type.Kind() != TypeKind::Class || object.IsNull()) {
        platform::Fatal("StateTreeDataView::Object needs a class type and an object");
    }

    StateTreeDataView view;
    view.type_ = &type;
    view.object_ = object;
    return view;
}

bool StateTreeDataView::IsCompatibleWith(const StateTreeDataDesc& desc) const noexcept {
    if (type_ == nullptr) {
        return false;
    }

    // IsA는 같은 종류 계층만 따라가므로 struct view가 클래스 서술에 맞는 일은 없다.
    if (type_->IsA(desc.type)) {
        return true;
    }

    return IsObject() && type_->Implements(desc.type);
}

} // namespace rocks
