#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>

namespace rocks {

namespace asset_database_detail {

// 옵션 struct 값 하나다(타입 lease의 함수표로 만들고 소멸한다 — lease는 임포터 표가 쥔다).
class OptionsValue {
public:
    explicit OptionsValue(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    OptionsValue(const OptionsValue&) = delete;
    OptionsValue& operator=(const OptionsValue&) = delete;

    ~OptionsValue() {
        if (memory_ != nullptr) {
            lease_->StructOps().destroy(memory_);
            (void)allocator_->Deallocate(memory_);
        }
    }

    Result<void> Make(const TypeLease& lease) noexcept {
        const RuntimeStructOps& ops = lease.StructOps();
        auto memory = allocator_->Allocate(ops.size, ops.alignment);
        if (!memory) {
            return Result<void>::Failure(memory.Error());
        }

        if (auto made = ::rocks::detail::ConstructValue(ops, memory.Value(), *allocator_); !made) {
            static_cast<void>(allocator_->Deallocate(memory.Value()));
            return made;
        }

        lease_ = &lease;
        memory_ = memory.Value();
        return Result<void>::Success();
    }

    void* Get() const noexcept {
        return memory_;
    }

    const TypeLease& Lease() const noexcept {
        return *lease_;
    }

private:
    Allocator* allocator_;
    const TypeLease* lease_ = nullptr;
    void* memory_ = nullptr;
};

} // namespace asset_database_detail

} // namespace rocks
