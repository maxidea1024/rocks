#pragma once

#include "PrefabMarkStep.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <EditorBackend/Transactions/TransactionClosingListener.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Object/EditObjects.h>

namespace rocks {

class PrefabWorld;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

} // namespace rocks::editor

namespace rocks::editor::detail {

class PrefabMarkStore;

// 사용자와 도구가 prefab 인스턴스의 값을 고치면 그 자리에 명시 override 표지를 더하고, 같은
// Transaction에 기록한다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절 "명시 표지(E9)"). 편집
// 앞뒤의 값을 저장 형식으로 견줘 실제로 바뀐 단위와 key만 더한다.
//
// 되돌리기(ResetToDefault)는 더하지 않는다. 되돌린 쪽이 Forget으로 뺀다. 끌기는 시작할 때의 값과
// 확정한 값을 견주므로, 끄는 도중이나 취소한 끌기는 표지를 남기지 않는다. 원형 노드만 본다.
// 인스턴스에 더한 노드는 저장이 통째로 적는다.
//
// 수명: 걸어 둔 관찰자 목록과 기록부보다 나중에 부순다. 떼지 않는다. 소유 스레드 전용이다.
class PrefabMarkRecorder final : public EditObserver,
                                 public TransactionClosingListener,
                                 public TransactionListener {
public:
    PrefabMarkRecorder(Allocator& allocator, PrefabWorld& prefabs, PrefabMarkStore& store,
                       TransactionHistory& history) noexcept;
    PrefabMarkRecorder(const PrefabMarkRecorder&) = delete;
    PrefabMarkRecorder& operator=(const PrefabMarkRecorder&) = delete;

    // observers와 기록부에 건다. 오류: 할당 실패(아무것도 걸려 있지 않다).
    Result<void> Start(EditObservers& observers) noexcept;

    // 원형 값으로 되돌린 object의 path와 그 아래 표지를 빼고 열린 Transaction에 함께 기록한다. 값
    // 쓰기가 없었어도 부른다. object는 원형 노드여야 한다. 오류: 원형 노드가 아님 NotFound, 표지를
    // 채우거나 사본을 두는 오류, 할당 실패(표지는 그대로다).
    Result<void> Forget(ObjectHandle object, PropertyPath path) noexcept;

    void OnBeforeEdit(const EditBatch& batch) noexcept override;
    void OnAfterEdit(const EditBatch& batch) noexcept override;
    void OnEditCancelled(const EditBatch& batch) noexcept override;
    void OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept override;
    void OnTransactionEvent(const TransactionEvent& event) noexcept override;

private:
    // 편집 중인 객체 하나의 편집 전 값이다.
    struct Edited {
        explicit Edited(Allocator& allocator) noexcept
            : address(allocator), fields(allocator), record(allocator), targets(allocator) {
        }

        // 편집 진입 하나의 번호와 그 안의 객체 색인이다(EditBatch::serial).
        uint64 serial = 0;
        uint32 objectIndex = 0;
        ObjectHandle object{};
        Guid instance;
        PrefabNodeAddress address;
        // 편집이 쓰는 최상위 필드다. record는 이 필드만 담는다.
        Array<Guid> fields;
        Array<uint8> record;
        // record 안의 참조 번호다(1부터). 편집 뒤의 값도 같은 번호로 적어 견준다.
        HashMap<ObjectHandle, uint32> targets;
    };

    // 열린 Transaction이 처음 바꾸기 전의 표지다.
    struct Touched {
        explicit Touched(Allocator& allocator) noexcept : address(allocator), before(allocator) {
        }

        Guid instance;
        ObjectHandle level{};
        PrefabNodeAddress address;
        ObjectHandle object{};
        PrefabExplicitNode before;
    };

    // object가 추적 인스턴스의 원형 노드면 그 자리를 out에 쓰고 참이다. 오류: 할당 실패.
    Result<bool> Locate(ObjectHandle object, Edited& out) const noexcept;
    // edited.object의 필드들을 edited의 번호로 적는다. 오류: EncodeObjectRecord의 오류.
    Result<Array<uint8>> Encode(Edited& edited) const noexcept;
    Result<void> Capture(const EditBatch& batch, uint32 objectIndex, Edited& out,
                         bool& tracked) noexcept;
    // 편집 뒤의 값을 견줘 표지를 더한다.
    Result<void> Mark(const EditBatch& batch, Edited& edited) noexcept;
    // 표지를 처음 바꾸기 전에 사본을 둔다. 오류: 할당 실패.
    Result<void> Touch(const Edited& edited, ObjectHandle level,
                       const PrefabExplicitOverrides& marks) noexcept;
    // 모은 차이를 열린 Transaction에 단계 하나로 더한다. 차이가 없으면 더하지 않는다.
    void Record() noexcept;
    // 취소한 Transaction의 표지를 되돌린다.
    void Restore() noexcept;
    // serial의 편집을 잊는다.
    void Drop(uint64 serial) noexcept;

    Allocator& allocator_;
    PrefabWorld& prefabs_;
    PrefabMarkStore& store_;
    TransactionHistory& history_;
    Array<Edited> edits_;
    Array<Touched> touched_;
    // 닫기 통지를 받은 Transaction이다. 그 뒤의 편집은 바로 기록한다.
    uint64 closing_ = 0;
};

} // namespace rocks::editor::detail
