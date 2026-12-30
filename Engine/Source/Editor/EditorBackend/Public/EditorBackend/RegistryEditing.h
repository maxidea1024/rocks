#pragma once

#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/EditObjects.h>

namespace rocks::editor {

// Registry 하나의 편집 기반이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.2절 "관찰자 목록
// 소유"). ObjectRegistry::SetEditObservers는 목록 포인터 하나를 바꾸므로 Registry마다 편집 관찰자
// 목록을 하나 소유해 걸고, Transaction 기록부와 다른 관찰자(dirty 표시·Inspector 갱신)는 그 목록에
// 더하기만 한다. 해제 순서: 기록부를 목록에서 떼고 해제 → 목록을 Registry에서 떼기 → 목록 해제.
// Registry보다 먼저 부순다. 소유 스레드에서만 쓴다.
//
// 사용 예:
//   RegistryEditing editing(allocator, registry, registry.OwnerAccess());
//   if (auto started = editing.Start(); !started) { return started; }
//   (void)editing.Observers().Add(dirtyMarker);
//   TransactionScope scope(editing.History(), "Set Level");
class ROCKS_EDITORBACKEND_API RegistryEditing {
public:
    RegistryEditing(Allocator& allocator, ObjectRegistry& registry,
                    const ObjectAccessContext& access, TransactionLimits limits = {}) noexcept;
    ~RegistryEditing() noexcept;

    RegistryEditing(const RegistryEditing&) = delete;
    RegistryEditing& operator=(const RegistryEditing&) = delete;

    // 목록을 Registry에 걸고 기록부를 시작한다. 오류: 다른 목록이 이미 걸려 있으면 Busy, 기록부
    // 시작 오류(OutOfMemory). 실패하면 아무것도 걸지 않는다.
    Result<void> Start() noexcept;

    // Start가 성공했는지다.
    bool IsStarted() const noexcept {
        return attached_;
    }

    EditObservers& Observers() noexcept {
        return observers_;
    }

    TransactionHistory& History() noexcept {
        return *history_;
    }

    const TransactionHistory& History() const noexcept {
        return *history_;
    }

private:
    ObjectRegistry& registry_;
    EditObservers observers_;
    UniquePtr<TransactionHistory> history_;
    bool attached_ = false;
};

} // namespace rocks::editor
