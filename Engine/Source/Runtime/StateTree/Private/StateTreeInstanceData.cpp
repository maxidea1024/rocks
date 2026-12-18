#include <Core/Move.h>
#include <StateTree/StateTreeInstanceData.h>

namespace rocks {

StateTreeInstanceData::StateTreeInstanceData(Allocator& allocator) noexcept
    : allocator_(allocator), globals_(allocator) {
}

StateTreeInstanceData::~StateTreeInstanceData() noexcept {
    Reset();
}

Result<void> StateTreeInstanceData::Initialize(SharedPtr<const StateTreeTemplate> templ) noexcept {
    Reset();
    if (templ.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 전역 자리 기본값은 기본값 표의 앞 GlobalInstanceDataNum개다(UE DefaultInstanceData 앞
    // NumGlobalInstanceData — 3.8절).
    const Span<const StateTreeInstanceValue> defaults = templ->InstanceTemplates();
    const usize count = templ->GlobalInstanceDataNum();
    if (count > defaults.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = globals_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        auto copy = defaults[index].TryClone(allocator_);
        if (!copy) {
            globals_.Empty();
            return Result<void>::Failure(copy.Error());
        }

        if (auto pushed = globals_.TryPushBack(Move(copy.Value())); !pushed) {
            globals_.Empty();
            return pushed;
        }
    }

    template_ = Move(templ);
    return Result<void>::Success();
}

void StateTreeInstanceData::Reset() noexcept {
    // 자리를 만든 역순으로 소멸하고 저장소도 놓는다(Array::Empty).
    globals_.Empty();
    template_.Reset();
}

const StateTreeInstanceValue*
StateTreeInstanceData::Slot(StateTreeDataHandle handle) const noexcept {
    if (handle.source != StateTreeDataSourceType::GlobalInstanceData ||
        handle.index >= globals_.Size()) {
        return nullptr;
    }

    return &globals_[handle.index];
}

void* StateTreeInstanceData::GetMutable(StateTreeDataHandle handle) noexcept {
    const StateTreeInstanceValue* slot = Slot(handle);
    return slot != nullptr ? const_cast<void*>(slot->Data()) : nullptr;
}

TypeId StateTreeInstanceData::TypeOf(StateTreeDataHandle handle) const noexcept {
    const StateTreeInstanceValue* slot = Slot(handle);
    return slot != nullptr && slot->Type().IsValid() ? slot->Type().Id() : TypeId{};
}

} // namespace rocks
