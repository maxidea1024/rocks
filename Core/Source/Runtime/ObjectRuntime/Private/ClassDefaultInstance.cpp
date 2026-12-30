#include <Base/PlacementNew.h>
#include <Object/ClassDefaultInstance.h>
#include <Object/ObjectRefs.h>
#include <Object/RuntimeTypeOps.h>
#include <Platform/Fatal.h>

namespace rocks {

// 저장소는 Registry 생성과 같은 배치다(native 크기 뒤 런타임 참조 칸 —
// Docs/Design/ExternalFieldStorage.ko.md XF-D33). 기반 위치는 기록하지 않는다. 타입 레코드의 첫
// 기록은 Registry 첫 생성이 GC 참조 위치 테이블을 다시 정하는 신호이기 때문이다. 이미 기록된 위치와
// 다르면 함수표 오류다(Registry 생성과 같은 Fatal).
Result<void> ClassDefaultInstance::Create(Allocator& allocator, const TypeLease& lease) noexcept {
    Reset();
    const RuntimeTypeOps& ops = lease.Ops();
    if (ops.construct == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto memory =
        allocator.Allocate(detail::ObjectStorageSize(ops), detail::ObjectStorageAlignment(ops));
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    Object* const object = ops.construct(memory.Value(), allocator);
    if (object == nullptr) {
        platform::Fatal("A noexcept object constructor must return its object");
    }

    const uptr base = reinterpret_cast<uptr>(object);
    const uptr start = reinterpret_cast<uptr>(memory.Value());
    const usize recorded = lease.ObjectOffset();
    if (base < start || base - start >= ops.size ||
        (recorded != TypeLease::NoObjectOffset && recorded != base - start)) {
        platform::Fatal("Object base offset differs between objects of one type");
    }

    if (ops.referenceSlotCount != 0) {
        auto* const slots =
            static_cast<unsigned char*>(memory.Value()) + detail::ReferenceSlotStart(ops);
        for (uint32 slot = 0; slot < ops.referenceSlotCount; ++slot) {
            ::new (slots + usize(slot) * detail::ReferenceSlotSize) ObjectRef<Object>();
        }
    }

    allocator_ = &allocator;
    lease_ = &lease;
    memory_ = memory.Value();
    object_ = object;
    return Result<void>::Success();
}

void ClassDefaultInstance::Reset() noexcept {
    if (object_ == nullptr) {
        return;
    }

    lease_->Ops().destroy(object_);
    if (!allocator_->Deallocate(memory_)) {
        platform::Fatal("Class defaults instance storage ownership mismatch");
    }

    object_ = nullptr;
    memory_ = nullptr;
    lease_ = nullptr;
    allocator_ = nullptr;
}

const Object& ClassDefaultInstance::Get() const noexcept {
    if (object_ == nullptr) {
        platform::Fatal("ClassDefaultInstance is empty");
    }

    return *object_;
}

Object& ClassDefaultInstance::GetMutable() noexcept {
    return const_cast<Object&>(Get());
}

} // namespace rocks
