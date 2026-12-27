#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class Frame;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

inline constexpr float InputKeyPickerRowHeight = 20.0f;

// 키 고르개의 행이다(Docs/Design/InputActions 9.5절): 펼침 화살표, 분류 아이콘, 이름. 분류 행은
// 굵은 글자다. 바탕은 목록이 칠한다. 고르개가 행을 다시 쓰므로 Bind가 값을 바꾼다. 소유 스레드
// 전용이다.
class InputKeyPickerRow final : public ui::Element {
    ROCKS_UI_ELEMENT(InputKeyPickerRow, ui::Element)

public:
    struct Content {
        Text name{};
        // 빈 키면 아이콘 자리를 비우지 않고 이름을 당긴다.
        ui::VectorImageKey icon{};
        bool bold = false;
        // 이름에서 강조할 낱말이다. Bind 동안만 쓴다.
        Span<const String> words{};
    };

    explicit InputKeyPickerRow(Allocator& allocator) noexcept;
    ~InputKeyPickerRow() noexcept override;

    // 칸을 만든다. 오류: 두 번 AlreadyExists, 할당의 오류.
    Result<void> Initialize() noexcept;
    // 오류: Initialize 전 NotReady, 글자의 오류.
    Result<void> Bind(const ui::TableItem& item, const Content& content,
                      const SharedPtr<ui::TextShaper>& shaper) noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    ui::TextLabel* Name() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> name_;
    ui::TableItem item_{};
    bool hasIcon_ = false;
};

} // namespace rocks::editor
