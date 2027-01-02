#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {

class InlineEditableText;
class ListView;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

// 목록 행의 이름 칸을 여는 일이다(Docs/Design/MeshEditor 16.5절 10). 막 만든 행은 다음 배치 때
// 생기므로 프레임마다 행을 찾아 열고, 몇 프레임이 지나도 없으면 Warning을 남기고 그만둔다. 열기
// 전에 초점을 목록으로 옮긴다: 이름 칸은 끝날 때 초점을 앞 요소로 돌려주므로 F2·Delete가 그 항목에
// 이어진다. 두 번 누르기로 부르면 단추가 아직 눌려 있고, 그동안에는 이름 칸을 열 수 없다. 단추를
// 놓을 때까지 기다리고 끌기가 되면 그만둔다. 목록 요소가 값으로 갖는다. UI 스레드 전용이다.
//
// 사용 예:
//   rename_(PendingRowRename::FindEditor::CreateLambda([this](uint32 row) noexcept {
//       return EditorOf(row);
//   }))
//   ...
//   rename_.Begin(list_, row, user);
class ROCKS_EDITORFRAMEWORK_API PendingRowRename final {
public:
    // 행의 이름 칸이다. 아직 배치되지 않았으면 null이다.
    using FindEditor = Delegate<ui::InlineEditableText*(uint32 row)>;

    explicit PendingRowRename(FindEditor&& find) noexcept;
    ~PendingRowRename() noexcept;

    PendingRowRename(const PendingRowRename&) = delete;
    PendingRowRename& operator=(const PendingRowRename&) = delete;

    // row의 이름 칸을 user가 고치게 연다. 앞에 기다리던 것은 버린다. 화면에 없는 목록이면 Warning을
    // 남긴다.
    void Begin(const SharedPtr<ui::ListView>& list, uint32 row, uint32 user) noexcept;
    // 기다리던 것을 버린다. 행 번호의 뜻이 바뀌면 부른다.
    void Cancel() noexcept;

    bool IsPending() const noexcept {
        return static_cast<bool>(timer_);
    }

private:
    void Run() noexcept;

    FindEditor find_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::UiTimer> timer_;
    uint32 row_ = 0;
    uint32 user_ = 0;
    uint32 frames_ = 0;
};

} // namespace rocks::editor
