#include <EditorBackend/RegistryEditing.h>

#include <Object/ObjectRegistry.h>

namespace rocks::editor {

RegistryEditing::RegistryEditing(Allocator& allocator, ObjectRegistry& registry,
                                 const ObjectAccessContext& access,
                                 TransactionLimits limits) noexcept
    : registry_(registry), observers_(allocator) {
    auto made = UniquePtr<TransactionHistory>::TryMake(allocator, allocator, registry, access,
                                                       observers_, limits);
    if (made) {
        history_ = Move(made.Value());
    }
}

RegistryEditing::~RegistryEditing() noexcept {
    // 기록부를 목록에서 떼고 해제(상자가 ObjectAllocator·type lease를 쥔다) → 목록 떼기 → 목록
    // 해제(멤버 소멸) 순서다(15.2절).
    history_.Reset();
    if (attached_ && registry_.GetEditObservers() == &observers_) {
        registry_.SetEditObservers(nullptr);
    }
}

Result<void> RegistryEditing::Start() noexcept {
    if (!history_) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    EditObservers* current = registry_.GetEditObservers();
    if (current != nullptr && current != &observers_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto started = history_->Start(); !started) {
        return started;
    }

    registry_.SetEditObservers(&observers_);
    attached_ = true;
    return Result<void>::Success();
}

} // namespace rocks::editor
