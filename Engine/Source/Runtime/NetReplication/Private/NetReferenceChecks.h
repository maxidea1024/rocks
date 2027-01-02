#pragma once

#include <NetReplication/NetServerReplication.h>
#include <Object/ClassRef.h>
#include <Object/ObjectRegistry.h>

// 받은 참조를 필드나 매개변수가 담을 수 있는지다. 상태와 RPC가 함께 쓴다.
namespace rocks::net {

// 다음에 다시 하면 될 수 있는 오류다. 받은 값을 버리지 않는다.
constexpr bool IsTransient(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::Busy;
}

// type의 객체를 expected의 자리에 담을 수 있는지다. expected가 비면 아무 객체나 담는다. 오류: 담을
// 수 없으면 TypeMismatch, 지금 알 수 없으면 IsTransient인 것.
inline Result<void> CheckObjectTarget(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      const TypeLease& type, TypeId expected) noexcept {
    if (expected == TypeId{}) {
        return Result<void>::Success();
    }

    const auto target = registry.AcquireReferenceTargetType(access, expected);
    if (target && type.SatisfiesReference(target.Value())) {
        return Result<void>::Success();
    }

    return Result<void>::Failure(!target && IsTransient(target.Error()) ? target.Error()
                                                                        : ErrorCode::TypeMismatch);
}

// type을 base의 클래스 참조에 담을 수 있는지다. 폐기된 클래스도 받는다. 오류: 지금 알 수 없으면
// IsTransient인 것, 그 밖은 담을 수 없다는 뜻이다.
inline Result<void> CheckClassTarget(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     TypeId type, TypeId base) noexcept {
    const auto checked = rocks::detail::CheckClassReferenceLease(
        registry.AcquireRegisteredType(access, type), base, nullptr);
    return checked ? Result<void>::Success() : Result<void>::Failure(checked.Error());
}

// connection이 아는 객체의 부분인지다. 모르는 것을 가리키게 두면 보이지 않는 객체를 알아낼 수 있다.
inline bool KnowsReference(const NetServerReplication& replication, uint32 connection,
                           const NetObjectReference& reference) noexcept {
    switch (replication.RpcPeerOf(connection, reference.object).state) {
    case NetRecordState::Creating:
    case NetRecordState::Present:
    case NetRecordState::Paused:
    case NetRecordState::Binding: // 그 레벨을 이미 올렸다
        return replication.HasPart(reference);
    case NetRecordState::None:
    case NetRecordState::Destroying:
        break;
    }

    return false;
}

} // namespace rocks::net
