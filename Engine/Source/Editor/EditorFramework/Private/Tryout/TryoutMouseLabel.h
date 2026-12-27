#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/ColorRef.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class CommandList;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

struct TryoutMouseLabelArgs {
    SharedPtr<ui::TextShaper> shaper{};
    // Mouse Control 명령의 지금 단축키를 읽는 목록이다(Strata.PlayWorld). 없으면 기본 단축키다.
    SharedPtr<const ui::CommandList> commands{};
    ui::ColorRef text{};
    ui::ThemeSlot icon = ui::ThemeSlot::White;
};

// 커서 아이콘과 마우스 안내 글 한 줄이다(Docs/Design/RocksStrata 53.5b절 — UE
// BuildMouseCaptureWidget). 게임이 마우스를 잡고 있지 않으면 누르라고, 잡고 있으면 어떤 키로
// 돌려받는지 알린다. 게임 화면 위의 안내(TryoutMouseHint)와 viewport 툴바가 함께 쓴다.
//
// 사용 예:
//   (void)label->Initialize({.shaper = shaper, .commands = commands, .text = color});
//   label->SetCaptured(input.IsMouseCaptured());
//
// 수명: allocator는 요소보다 오래 산다. UI 스레드 전용이다.
class TryoutMouseLabel final : public ui::Frame {
    ROCKS_UI_ELEMENT(TryoutMouseLabel, Frame)

public:
    explicit TryoutMouseLabel(Allocator& allocator) noexcept;

    // 아이콘과 글을 만든다. 한 번만 부른다. 오류: shaper 없음 InvalidArgument, 두 번째
    // AlreadyExists, 할당과 셰이핑의 오류.
    Result<void> Initialize(const TryoutMouseLabelArgs& args) noexcept;

    // 게임이 마우스를 잡았는지에 글을 맞춘다. 바뀌었으면 참이다.
    bool SetCaptured(bool captured) noexcept;

    bool IsCaptured() const noexcept {
        return captured_;
    }

    // 글이다(시험 — Initialize 전이면 null).
    const ui::TextLabel* Label() const noexcept {
        return label_.Get();
    }

private:
    Text CurrentText() const noexcept;

    Allocator& allocator_;
    TryoutMouseLabelArgs args_;
    SharedPtr<ui::TextLabel> label_;
    bool captured_ = false;
};

} // namespace rocks::editor
