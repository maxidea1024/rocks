#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Frame;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

struct ClassChoice;

// 줄 높이다(컴포넌트 더하기 목록과 같다).
inline constexpr float ClassPickerRowHeight = 22.0f;

// 클래스 고르기 목록의 줄이다(Docs/Design/RocksStrata 56.4절): [클래스 아이콘] [이름]. 목록이 줄을
// 다시 쓰므로 Bind가 클래스를 바꾼다. 고른 줄의 바탕은 목록이 칠한다. UI 스레드 전용이다.
class ClassPickerRow final : public ui::Element {
    ROCKS_UI_ELEMENT(ClassPickerRow, ui::Element)

public:
    ClassPickerRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ClassPickerRow() noexcept override;

    // 칸을 만든다. 오류: 두 번 부르면 AlreadyExists, 할당 실패.
    Result<void> Initialize() noexcept;
    // choice를 보인다. 오류: 초기화 전 NotReady, 글과 툴팁의 오류.
    Result<void> Bind(const ClassChoice& choice) noexcept;

    // 보이는 이름이다(시험).
    StringView ShownText() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> name_;
    uint32 hoverCount_ = 0;
};

} // namespace rocks::editor
