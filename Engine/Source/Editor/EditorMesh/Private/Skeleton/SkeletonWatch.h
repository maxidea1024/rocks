#pragma once

#include <Object/AssetId.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Object/EditObjects.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class RegistryEditing;

// 에셋 객체 하나의 값이 바뀔 때 부른다(Docs/Design/MeshEditor 17.3절 4). 메시 문서의 revision은
// 다른 패키지에 있는 스켈레톤의 편집에 오르지 않으므로 편집 관찰자와 기록부를 직접 듣는다. 소유
// 스레드 전용이다.
//
// 사용 예:
//   watch.Start(document.Editing(), Delegate<void()>::CreateRaw(this, &State::Read));
//   watch.SetTarget(mesh.skeleton.Handle());
class SkeletonWatch final : private EditObserver, private TransactionListener {
public:
    SkeletonWatch() noexcept = default;
    ~SkeletonWatch() noexcept;

    SkeletonWatch(const SkeletonWatch&) = delete;
    SkeletonWatch& operator=(const SkeletonWatch&) = delete;

    // 듣기 시작한다. editing은 Stop까지 산다. changed 안에서 SetTarget은 불러도 되고 Stop은 안
    // 된다. 오류: 두 번 AlreadyExists, 구독의 오류(아무것도 걸지 않는다).
    Result<void> Start(RegistryEditing& editing, Delegate<void()>&& changed) noexcept;
    void Stop() noexcept;

    // 지켜볼 객체다. null이거나 패키지를 찾지 못하면 아무것도 알리지 않는다.
    void SetTarget(ObjectHandle object) noexcept;

private:
    void OnBeforeEdit(const EditBatch& batch) noexcept override;
    void OnAfterEdit(const EditBatch& batch) noexcept override;
    void OnEditCancelled(const EditBatch& batch) noexcept override;
    void OnUndoApplied(const EditBatch& batch) noexcept override;
    void OnTransactionEvent(const TransactionEvent& event) noexcept override;
    bool Concerns(const TransactionEvent& event) const noexcept;

    RegistryEditing* editing_ = nullptr;
    Delegate<void()> changed_;
    ObjectHandle object_{};
    AssetId package_{};
    // 객체 교체 구간에서 미룬 알림이다. 구간이 닫힌 뒤의 첫 통지에서 부른다.
    bool deferred_ = false;
};

} // namespace rocks::editor
