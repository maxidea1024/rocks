#include <EnginePlume/CollisionQueryPort.h>

#include "CollisionQueryPortRuntime.h"
#include "EnginePlumeAllocator.h"

#include <Core/Move.h>

// CollisionQueryPort다(Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md 9.22.1절
// — UE UNiagaraDataInterfaceCollisionQuery: 칸이 없어 Equals는 class만, CopyToInternal은 아무것도
// 하지 않는다).
namespace rocks {

CollisionQueryPort::CollisionQueryPort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
}

bool CollisionQueryPort::Equals(const PlumeDataPort& other) const noexcept {
    // 등록이 같은 class끼리만 부른다(PlumeDataPort::Equals 계약).
    (void)other;
    return true;
}

Result<void> CollisionQueryPort::CopyToInternal(const PlumePortCopyTarget& target,
                                                PlumeDataPort& destination) const noexcept {
    (void)target;
    (void)destination;
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
CollisionQueryPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    Allocator& allocator = detail::EnginePlumeAllocator();
    auto made = UniquePtr<CollisionQueryPortRuntime>::TryMake(allocator, allocator);
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

} // namespace rocks
