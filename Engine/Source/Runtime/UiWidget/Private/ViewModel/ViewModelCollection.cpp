#include <UiWidget/ViewModel/ViewModelCollection.h>
#include <UiWidget/ViewModel/ViewModelCollection.generated.h>

namespace rocks::ui {

ViewModelCollection::ViewModelCollection(Allocator& allocator) noexcept
    : models_(allocator), types_(allocator), names_(allocator), changed_(allocator) {
}

Result<void> ViewModelCollection::Add(ObjectRegistry& objects, TypeId type, StringView name,
                                      ObjectHandle model) noexcept {
    if (name.IsEmpty() || model.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto access = objects.OwnerAccess();
    auto modelType = objects.AcquireType(access, model);
    if (!modelType) {
        return Result<void>::Failure(modelType.Error());
    }

    if (!modelType.Value().IsA(type)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (IndexOf(type, name) != IndexNone) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    String stored(names_.GetAllocator());
    Result<void> prepared = stored.TryAssign(name);
    if (prepared) {
        prepared = types_.TryReserve(types_.Size() + 1);
    }

    if (prepared) {
        prepared = names_.TryReserve(names_.Size() + 1);
    }

    if (prepared) {
        prepared = objects.AddReference(access, Handle(), models_, model);
    }

    if (!prepared) {
        return prepared;
    }

    // 예약했으므로 실패하지 않는다.
    (void)types_.TryPushBack(type);
    (void)names_.TryPushBack(Move(stored));
    changed_.Broadcast(type, name, model);
    return Result<void>::Success();
}

Result<void> ViewModelCollection::Remove(ObjectRegistry& objects, TypeId type,
                                         StringView name) noexcept {
    const usize index = IndexOf(type, name);
    if (index == IndexNone) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto removed = objects.RemoveReferenceAt(objects.OwnerAccess(), Handle(), models_, index);
    if (!removed) {
        return removed;
    }

    // 범위 안 index라 실패하지 않는다. 알림은 호출자의 name을 쓴다(지운 항목과 같은 값).
    (void)types_.TryRemoveAt(index);
    (void)names_.TryRemoveAt(index);
    changed_.Broadcast(type, name, ObjectHandle{});
    return Result<void>::Success();
}

ObjectHandle ViewModelCollection::Find(TypeId type, StringView name) const noexcept {
    const usize index = IndexOf(type, name);
    return index == IndexNone ? ObjectHandle{} : models_.View()[index];
}

usize ViewModelCollection::Count() const noexcept {
    return types_.Size();
}

MulticastDelegate<ViewModelCollection::ChangedSignature>&
ViewModelCollection::OnChanged() noexcept {
    return changed_;
}

usize ViewModelCollection::IndexOf(TypeId type, StringView name) const noexcept {
    for (usize index = 0; index < types_.Size(); ++index) {
        if (types_[index] == type && names_[index].View() == name) {
            return index;
        }
    }

    return IndexNone;
}

} // namespace rocks::ui
