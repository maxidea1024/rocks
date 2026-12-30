#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class HeaderRow;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// Audio Inspector 테이블의 행 높이다(목록 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다).
inline constexpr float AudioInspectorRowHeight = 22.0f;

// Audio Inspector의 테이블이 모두 쓰는 행이다(Docs/Design/AudioSystem 3.61.5절). 칸은 헤더의 열을
// 따라 놓인다. 칸마다 지금 보이는 값을 기억해 바뀐 칸만 글자를 다시 만든다(초에 20번 고친다).
// 목록이 행을 다시 쓴다. UI 스레드 전용이다.
//
// 사용 예:
//   row.SetItem(item);
//   (void)row.SetText(NameColumn, playback.name.View());
//   if (!row.Shows(DistanceColumn, distance)) {
//       (void)row.SetValue(DistanceColumn, distance, MakeText(distance));
//   }
class AudioInspectorTableRow final : public ui::Element {
    ROCKS_UI_ELEMENT(AudioInspectorTableRow, ui::Element)

public:
    // 아이콘 칸을 눌렀다(행 키, 열).
    using IconHandler = Delegate<void(uint64, usize)>;

    // header는 행과 같은 테이블의 헤더이고 열을 모두 더한 뒤다.
    AudioInspectorTableRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                           SharedPtr<ui::HeaderRow> header) noexcept;
    ~AudioInspectorTableRow() noexcept override;

    // 열마다 칸을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize(IconHandler&& onIcon = {}) noexcept;

    void SetItem(ui::TableItem item) noexcept;

    uint64 Key() const noexcept {
        return item_.key;
    }

    // 사용자의 글자(에셋 이름 등)를 보인다. 같으면 할 일이 없다. 한 칸이 글자와 값을 번갈아 보여도
    // 된다. 오류: 셰이핑과 할당 오류.
    Result<void> SetText(usize column, StringView text) noexcept;
    // stamp가 가리키는 값을 이미 보이는지다. 빈 stamp는 빈 칸이다.
    bool Shows(usize column, Optional<int64> stamp) const noexcept;
    // stamp의 글자를 보인다. 오류는 SetText와 같다.
    Result<void> SetValue(usize column, int64 stamp, const Text& text) noexcept;
    Result<void> ClearValue(usize column) noexcept;
    // 아이콘 칸으로 쓴다. on이면 강조한다.
    void SetIcon(usize column, ui::VectorImageKey icon, bool on) noexcept;

    // 끝난 줄처럼 흐리게 보인다.
    void SetFaded(bool faded) noexcept;
    void SetSelected(bool selected) noexcept;

    // 칸의 상태다(시험).
    StringView CellText(usize column) const noexcept;
    bool IsIconOn(usize column) const noexcept;

    bool IsFaded() const noexcept {
        return faded_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    struct Cell {
        explicit Cell(Allocator& allocator) noexcept : text(allocator) {
        }

        SharedPtr<ui::TextLabel> label;
        // 보이는 사용자 글자다(SetText).
        String text;
        // 보이는 값이다(SetValue).
        Optional<int64> stamp;
        ui::VectorImageKey icon{};
        bool on = false;
    };

    Result<void> Show(Cell& cell, const Text& text) noexcept;
    ui::Geometry IconGeometry(usize column) const noexcept;
    // position이 든 아이콘 칸이다(없으면 빈 값).
    Optional<usize> IconAt(Vec2 position) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::HeaderRow> header_;
    Array<Cell> cells_;
    IconHandler onIcon_;
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool faded_ = false;
};

} // namespace rocks::editor
