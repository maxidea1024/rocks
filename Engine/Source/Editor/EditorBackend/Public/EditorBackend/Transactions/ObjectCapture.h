#pragma once

#include <Base/Guid.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Transactions/Transaction.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 객체 하나의 저장되는 필드를 떠 둔 사본이다(TransactionHistory::CaptureObject가 만들고
// RestoreObject가 쓴다 — Docs/Design/RocksStrata/15-Transactions.ko.md 15.14절). 뜬 때의 패키지
// 저장 상태도 함께 적는다. 참조하던 객체는 사본이 있는 동안 회수되지 않는다.
//
// 수명: 값 상자가 Registry의 allocator와 형 lease를 쥐므로 Registry보다 먼저 부순다. 소유 스레드
// 전용이다.
//
// 사용 예(적용하지 않은 변경을 버리는 편집기):
//   ObjectCapture applied;
//   if (auto captured = history.CaptureObject(material, applied); !captured) { ... }
//   ... 사용자가 고친다 ...
//   auto restored = history.RestoreObject(applied, title);   // undo 단계 하나, 사본은 빈다
class ROCKS_EDITORBACKEND_API ObjectCapture {
public:
    ObjectCapture() noexcept = default;
    ObjectCapture(ObjectCapture&&) noexcept = default;
    ObjectCapture& operator=(ObjectCapture&&) noexcept = default;
    ObjectCapture(const ObjectCapture&) = delete;
    ObjectCapture& operator=(const ObjectCapture&) = delete;

    // 뜬 것이 없다(처음, 또는 되돌리는 데 썼다).
    bool IsEmpty() const noexcept {
        return target_.Get() == nullptr;
    }

    // 뜬 객체다(비었으면 null handle).
    ObjectHandle Object() const noexcept {
        return IsEmpty() ? ObjectHandle{} : target_->object;
    }

    // 뜬 때 그 객체의 패키지를 고칠 수 없었는지다(PackageDirtyState::readOnly — 패키지를 모르면
    // 거짓이다).
    bool IsReadOnly() const noexcept {
        return readOnly_;
    }

    // 뜬 필드 field를 버린다(없으면 아무것도 하지 않는다). 남은 필드가 없으면 빈다. 바뀐 필드만
    // 기록하려는 쪽(TransactionHistory::RecordCaptured)이 부른다.
    void DropField(const Guid& field) noexcept;

private:
    friend class TransactionHistory;

    UniquePtr<TransactionTarget> target_;
    // 뜬 때의 패키지 저장 상태다. 패키지를 모르면(추적기 없음·패키지 없는 객체) 거짓이다.
    TransactionPackage package_{};
    bool hasPackage_ = false;
    bool readOnly_ = false;
};

} // namespace rocks::editor
