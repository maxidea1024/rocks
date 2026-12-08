#pragma once

#include <Core/Containers/Array.h>
#include <EditorBackend/AssetEditing/AssetOperationRecord.h>

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

class EditorAssetSession;

// 에셋 조작 기록 상한이다(STD49 — 기록 수로 센다. 넘으면 가장 오래된 기록을 밀어내고 그 휴지통
// 파일을 지운다).
inline constexpr usize AssetOperationHistoryLimit = 100;

// 에셋 조작 되돌리기 기록부다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.5절 ST8a5a·STD49).
// 객체 Transaction 기록부와 따로 둔다(파일 조작은 문서 하나에 속하지 않는다). 세션이 조작 성공 뒤
// 기록하고(묶음이면 묶음 끝에 기록 하나), 되돌리기·다시 하기는 세션 `Undo`·`Redo`가 한다 — 이
// 객체는 기록과 조회만 준다.
//
// 대상 규칙: 되돌리기·다시 하기가 중간에 실패한 기록이 있으면 Undo·Redo 모두 그 기록부터 다룬다
// (undo는 redo 목록 맨 위의 applied > 0, redo는 undo 목록 맨 위의 applied < 단계 수 — 한 번에
// 하나뿐이다). 없으면 undo·redo 목록 맨 위다.
//
// 사용 예(화면 메뉴 문구):
//   const AssetOperationHistory& history = session.History();
//   if (const AssetOperationRecord* top = history.PeekUndo()) {
//       /* "Undo Rename" — top->steps[0].kind, top->steps.Size() */
//   }
//
// 수명: 세션이 가진다. 세션 Close가 비운다(휴지통 폴더는 세션이 지운다). 게임 스레드 전용이다.
class ROCKS_EDITORBACKEND_API AssetOperationHistory {
public:
    explicit AssetOperationHistory(Allocator& allocator) noexcept;
    AssetOperationHistory(const AssetOperationHistory&) = delete;
    AssetOperationHistory& operator=(const AssetOperationHistory&) = delete;

    bool CanUndo() const noexcept {
        return PeekUndo() != nullptr;
    }

    bool CanRedo() const noexcept {
        return PeekRedo() != nullptr;
    }

    // 목록의 기록 수다(중간 실패 기록은 그것이 있는 목록에서 센다).
    usize UndoCount() const noexcept {
        return undo_.Size();
    }

    usize RedoCount() const noexcept {
        return redo_.Size();
    }

    // 다음 Undo·Redo가 다룰 기록이다(대상 규칙 — 없으면 null). 포인터는 다음
    // 기록·되돌리기·Clear까지 유효하다.
    const AssetOperationRecord* PeekUndo() const noexcept;
    const AssetOperationRecord* PeekRedo() const noexcept;

private:
    friend class EditorAssetSession;

    // 휴지통 파일을 지울 파일 시스템이다(세션 Open이 건다 — null이면 지우지 않고 Warning).
    void SetFileSystem(platform::FileSystem* files) noexcept {
        files_ = files;
    }

    // 새 기록을 undo 맨 위에 둔다. 먼저 중간 실패 기록을 정리한다(redo 맨 위의 것은 적용된 앞쪽만
    // 남겨 undo로 옮기고, undo 맨 위의 것은 되돌린 뒤쪽 단계를 버린다 — 버린 단계의 휴지통 파일을
    // 지움). 다음 redo 목록을 비우고(되돌린 복제 단계의 휴지통 파일을 지움), 상한을 넘으면 가장
    // 오래된 기록을 밀어낸다(적용된 삭제 단계의 휴지통 파일을 지움). 오류: 할당 실패(기록부는
    // 그대로).
    Result<void> Push(AssetOperationRecord&& record) noexcept;
    // undo·redo 대상 기록이다(대상 규칙 — 없으면 null). inOpposite는 그 기록이 반대 목록(undo
    // 대상이면 redo 목록)에 있는지다.
    AssetOperationRecord* UndoTarget(bool& inOpposite) noexcept;
    AssetOperationRecord* RedoTarget(bool& inOpposite) noexcept;
    // 되돌리기·다시 하기를 시작하기 전에 반대 목록 자리를 하나 잡는다(끝난 뒤 옮기기가 실패하지
    // 않게). 오류: 할당 실패.
    Result<void> ReserveRedo() noexcept;
    Result<void> ReserveUndo() noexcept;
    // 모두 되돌린 undo 맨 위 기록을 redo 맨 위로, 모두 다시 한 redo 맨 위 기록을 undo 맨 위로
    // 옮긴다(자리는 Reserve가 잡았다).
    void MoveUndoTopToRedo() noexcept;
    void MoveRedoTopToUndo() noexcept;
    // record(undo_·redo_ 안의 기록)의 단계 index를 뺀다(그 단계의 휴지통 파일을 지우고, 적용된
    // 단계였으면 applied를 줄인다). 기록이 비어도 버리지 않는다(부르는 쪽이 Drop).
    void RemoveStep(AssetOperationRecord& record, usize index) noexcept;
    // record(undo_·redo_ 안의 기록)를 버린다(쥔 휴지통 파일을 지운다).
    void Drop(const AssetOperationRecord& record) noexcept;
    // 모든 기록을 버린다(휴지통 파일은 지우지 않는다 — 세션이 휴지통 폴더째 지운다).
    void Clear() noexcept;
    // record 단계 [from, to)가 쥔 휴지통 파일을 지운다.
    void RemoveTrashFiles(AssetOperationRecord& record, usize from, usize to) noexcept;
    // 중간 실패 기록을 정리한다(Push 설명). undo는 자리가 둘 더 있어야 한다.
    void SettlePartial() noexcept;

    Array<AssetOperationRecord> undo_;
    Array<AssetOperationRecord> redo_;
    platform::FileSystem* files_ = nullptr;
};

} // namespace rocks::editor
