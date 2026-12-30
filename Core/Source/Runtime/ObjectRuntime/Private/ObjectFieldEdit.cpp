#include <Object/ObjectFieldEdit.h>

#include <Object/FieldNotifications.h>
#include <Object/ObjectBatchPublish.h>
#include <Object/ObjectFieldShape.h>
#include <Object/ObjectRegistry.h>
#include <Object/RuntimeTypeOps.h>

// 객체 필드 통째 쓰기다(Docs/Design/StateTree 13.4절).
namespace rocks {

Result<void> ObjectFieldEdit::Open(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle object, TypeId classType, const Guid& field,
                                   const ObjectFieldShape* expected) noexcept {
    box_.Reset();
    registry_ = nullptr;
    // getter·host는 실행 문맥을 본다.
    ObjectAccessScope scope(access);
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!type.Value().IsA(classType)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const usize index = type.Value().FieldIndex(field);
    if (index == TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (expected != nullptr && !ObjectFieldShape::Of(type.Value(), index).Matches(*expected)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 사본을 뜨는 동안의 변경도 Commit이 알아챈다.
    auto stamp = registry.MutationStamp(access, object);
    if (!stamp) {
        return Result<void>::Failure(stamp.Error());
    }

    const PathStep step{field};
    if (auto detached = PathDetach(registry, access, PathTarget(object),
                                   PropertyPath{Span<const PathStep>(&step, 1)}, box_);
        !detached) {
        return detached;
    }

    const RuntimeFieldOps* const ops = type.Value().FieldOps(index);
    registry_ = &registry;
    access_ = access;
    object_ = object;
    field_ = field;
    stamp_ = stamp.Value();
    setter_ = ops != nullptr && ops->setter != nullptr;
    return Result<void>::Success();
}

Result<void> ObjectFieldEdit::Commit() noexcept {
    if (registry_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const PathStep step{field_};
    Result<void> committed = Publish(PropertyPath{Span<const PathStep>(&step, 1)});
    registry_ = nullptr;
    // 넣었으면 앞의 값이다.
    box_.Reset();
    return committed;
}

Result<void> ObjectFieldEdit::Publish(PropertyPath path) noexcept {
    ObjectAccessScope scope(access_);
    // setter가 부르는 통지와 아래 통지를 하나로 묶고, 빌림을 놓은 뒤에 낸다.
    auto group = registry_->BeginNotifyGroup(access_);
    if (!group) {
        return Result<void>::Failure(group.Error());
    }

    if (setter_) {
        return PathCommitThroughSetter(*registry_, access_, object_, box_, stamp_);
    }

    {
        PreparedAttach prepared;
        if (auto located =
                PathPrepareAttach(*registry_, access_, PathTarget(object_), path, box_, prepared);
            !located) {
            return located;
        }

        auto owner = registry_->Resolve(access_, object_);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        auto batch = registry_->BeginBatchPublish(access_, object_, stamp_, {}, {});
        if (!batch) {
            return Result<void>::Failure(batch.Error());
        }

        prepared.Publish(batch.Value());
        batch.Value().End();
    }

    // 값은 이미 들어갔다.
    static_cast<void>(registry_->NotifyIfTarget(access_, object_, field_));
    return Result<void>::Success();
}

} // namespace rocks
