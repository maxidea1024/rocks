#include <Core/Move.h>
#include <Object/RuntimeTypeOps.h>
#include <Platform/Fatal.h>
#include <StateTree/StateTreeInstanceValue.h>

namespace rocks {

namespace {

// instance 값 블록 할당 tag다('STIV').
constexpr uint32 StateTreeInstanceValueTag = 0x53544956u;

} // namespace

StateTreeInstanceValue::StateTreeInstanceValue(StateTreeInstanceValue&& other) noexcept
    : type_(Move(other.type_)), value_(other.value_), allocator_(other.allocator_) {
    other.value_ = nullptr;
    other.allocator_ = nullptr;
}

StateTreeInstanceValue& StateTreeInstanceValue::operator=(StateTreeInstanceValue&& other) noexcept {
    if (this != &other) {
        Reset();
        type_ = Move(other.type_);
        value_ = other.value_;
        allocator_ = other.allocator_;
        other.value_ = nullptr;
        other.allocator_ = nullptr;
    }

    return *this;
}

Result<StateTreeInstanceValue>
StateTreeInstanceValue::TryMakeDefault(TypeLease type, Allocator& allocator) noexcept {
    using Made = Result<StateTreeInstanceValue>;
    if (!type.IsValid() || type.Kind() != TypeKind::Struct) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    const RuntimeStructOps& ops = type.StructOps();
    auto memory = allocator.Allocate(ops.size, ops.alignment, StateTreeInstanceValueTag);
    if (!memory) {
        return Made::Failure(memory.Error());
    }

    if (auto constructed = detail::ConstructValue(ops, memory.Value(), allocator); !constructed) {
        static_cast<void>(allocator.Deallocate(memory.Value()));
        return Made::Failure(constructed.Error());
    }

    StateTreeInstanceValue made;
    made.type_ = Move(type);
    made.value_ = memory.Value();
    made.allocator_ = &allocator;
    return Made::Success(Move(made));
}

Result<StateTreeInstanceValue> StateTreeInstanceValue::TryMakeCopy(TypeLease type,
                                                                   const void* source,
                                                                   Allocator& allocator) noexcept {
    using Made = Result<StateTreeInstanceValue>;
    if (!type.IsValid() || type.Kind() != TypeKind::Struct || source == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    const auto copy = type.StructOps().copy;
    if (copy == nullptr) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    auto made = TryMakeDefault(Move(type), allocator);
    if (!made) {
        return made;
    }

    // 실패하면 made가 소멸하며 기본 값을 소멸·반환한다.
    if (auto copied = copy(made.Value().value_, source, allocator); !copied) {
        return Made::Failure(copied.Error());
    }

    return made;
}

Result<StateTreeInstanceValue>
StateTreeInstanceValue::TryClone(Allocator& allocator) const noexcept {
    using Made = Result<StateTreeInstanceValue>;
    if (value_ == nullptr) {
        return Made::Success(StateTreeInstanceValue());
    }

    auto lease = type_.Clone();
    if (!lease) {
        return Made::Failure(lease.Error());
    }

    return TryMakeCopy(Move(lease.Value()), value_, allocator);
}

void StateTreeInstanceValue::Reset() noexcept {
    if (value_ != nullptr) {
        type_.StructOps().destroy(value_);
        if (!allocator_->Deallocate(value_)) {
            platform::Fatal("StateTreeInstanceValue block ownership mismatch");
        }

        value_ = nullptr;
        allocator_ = nullptr;
    }

    type_.Reset();
}

} // namespace rocks
