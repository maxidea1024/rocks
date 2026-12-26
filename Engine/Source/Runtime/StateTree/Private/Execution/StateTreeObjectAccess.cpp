#include "../StateTreeLog.h"

#include <AssetRuntime/OutermostPackage.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <StateTree/Execution/StateTreeObjectAccess.h>

// 객체 condition의 확인(Docs/Design/StateTree 11.11절)과 객체 멤버 binding의 접근이다(12.10절).
namespace rocks {

namespace {

// 객체가 없는 것은 오류가 아니다. 그 밖의 거부는 쓰는 쪽의 잘못이라 알린다.
StateTreeObjectState FailedState(ErrorCode code) noexcept {
    if (code == ErrorCode::StaleHandle || code == ErrorCode::Destroyed) {
        return StateTreeObjectState::Missing;
    }

    Log::Error(LogStateTree, "State Tree object access failed ({Code})", ErrorCodeName(code));
    return StateTreeObjectState::Denied;
}

} // namespace

StateTreeObjectState StateTreeObjectAccess::Inspect(ObjectHandle object) const noexcept {
    if (object.IsNull()) {
        return StateTreeObjectState::Missing;
    }

    const StateTreeObjectHome home = HomeOf(object);
    const auto lifecycle = home.registry->InspectLifecycle(home.access, object);
    if (!lifecycle) {
        return FailedState(lifecycle.Error());
    }

    return lifecycle.Value() == ObjectLifecycle::Alive ? StateTreeObjectState::Alive
                                                       : StateTreeObjectState::Missing;
}

bool StateTreeObjectAccess::IsA(ObjectHandle object, TypeId classType) const noexcept {
    if (!IsValid(object)) {
        return false;
    }

    const StateTreeObjectHome home = HomeOf(object);
    const auto type = home.registry->AcquireType(home.access, object);
    if (!type) {
        static_cast<void>(FailedState(type.Error()));
        return false;
    }

    return type.Value().IsA(classType);
}

bool StateTreeObjectAccess::AreSame(ObjectHandle left, ObjectHandle right) const noexcept {
    return left == right || (Inspect(left) == StateTreeObjectState::Missing &&
                             Inspect(right) == StateTreeObjectState::Missing);
}

Result<void> StateTreeObjectAccess::MakeSoftReference(ObjectHandle object,
                                                      SoftObjectRef<Object>& out) const noexcept {
    if (object.IsNull()) {
        return out.TryAssign(AssetId{}, StringView());
    }

    const StateTreeObjectHome home = HomeOf(object);
    // 패키지를 빌려 읽는다. 부른 쪽의 실행 문맥은 다른 registry의 것일 수 있다.
    ObjectAccessScope scope(home.access);
    const auto package = OutermostPackageId(*home.registry, home.access, object);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    if (package.Value().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    String path(out.objectPath.GetAllocator());
    if (auto named = home.registry->GetObjectPath(home.access, object, path); !named) {
        return named;
    }

    return out.TryAssign(package.Value(), path.View());
}

Result<void> StateTreeObjectAccess::OpenField(ObjectFieldView& view, ObjectHandle object,
                                              TypeId classType, const Guid& field,
                                              const ObjectFieldShape* expected) const noexcept {
    const StateTreeObjectHome home = HomeOf(object);
    return view.Open(*home.registry, home.access, object, classType, field, expected);
}

} // namespace rocks
