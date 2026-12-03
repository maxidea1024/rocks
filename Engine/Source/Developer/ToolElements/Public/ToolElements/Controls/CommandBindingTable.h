#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <ToolElements/Controls/ChordEditBox.h>
#include <ToolElements/Controls/ResetToDefaultButton.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::ui {

class SearchBox;
class StackPanel;

// 단축키 표 값이다(Docs/Design/UiToolkit 34.7절 — UE InputBindingEditorModule 402–449행).
inline constexpr float BindingNameMinWidth = 500.0f;
// 주·보조 chord 칸 사이 여백(왼 1, 오른 9 — UE (1, 0, 9, 0))이다.
inline constexpr Vec4 BindingChordGap{1.0f, 0.0f, 9.0f, 0.0f};
inline constexpr StringView BindingResetAllLabel = "Reset All";
inline constexpr StringView BindingResetAllQuestion =
    "Reset all keyboard shortcuts to their defaults?";

// 명령 단축키 표다(Docs/Design/UiToolkit 34.7절 — UE 단축키 편집기 패널). 위에 검색 상자와 "Reset
// All", 아래 범주(명령 범주) 머리 행 · 묶음(bundle) 머리 행 · 명령 행이다. 명령 행은 [이름(최소
// 500, 설명 + 기본값 툴팁)][주 chord][보조 chord][기본값 되돌리기]이고 묶음 → 이름 순서다. 검색(UE
// 232–399행): 낱말은 이름·설명·chord 글자 부분 일치(AND, 대소문자 무시),
// `keybind:"Ctrl+S"`(따옴표면 chord 정확 일치), `unbound`(바인딩 없음), `context:<범주>`. 거른 뒤
// 빈 범주·묶음은 숨긴다. "Reset All"은 확인 팝업 뒤 모든 덮어쓰기를 지운다(UE와 달리 재시작 없이
// 바로 — 바뀜 알림). 바인딩이 바뀌면(다른 칸의 Override 포함) 칸과 되돌리기를 다시 맞춘다. 저장은
// 앱이 BindingManager 바뀜 알림에서 한다(34.5절).
//
// 사용 예:
//   auto table = SharedPtr<CommandBindingTable>::TryMake(allocator, allocator, shaper, platform);
//   const CommandSet* sets[] = {&levelCommands};
//   (void)table.Value()->Initialize(fontSize, bindings, sets);
class ROCKS_TOOLELEMENTS_API CommandBindingTable final : public Element {
    ROCKS_UI_ELEMENT(CommandBindingTable, Element)

public:
    // 명령 행 부품이다(시험·접근자).
    struct CommandRow {
        const CommandSet* set = nullptr;
        Guid command{};
        SharedPtr<ChordEditBox> primary;
        SharedPtr<ChordEditBox> secondary;
        SharedPtr<ResetToDefaultButton> reset;
    };

    CommandBindingTable(Allocator& allocator, SharedPtr<TextShaper> shaper,
                        Platform platform) noexcept;
    ~CommandBindingTable() noexcept override;

    // 한 번만 부른다(두 번째는 AlreadyExists). 셋이 없거나 글꼴 크기가 잘못되면 InvalidArgument다.
    // bindings·셋은 표보다 오래 살아야 한다(셋은 bindings에 등록돼 있어야 충돌 범위에 든다).
    // nameMinWidth는 이름 칸 최소 폭이다(기본 UE 500 — 좁은 견본·패널은 줄인다).
    Result<void> Initialize(float fontSize, BindingManager& bindings,
                            Span<const CommandSet* const> sets,
                            float nameMinWidth = BindingNameMinWidth) noexcept;

    // 검색 글자를 준다(상자 글자도 바꾼다 — 거르기를 바로 다시 한다).
    Result<void> SetSearchText(StringView text) noexcept;
    // 범주를 접거나 편다(머리 행 누름과 같다).
    Result<void> SetCategoryExpanded(StringView category, bool expanded) noexcept;
    // 지금 보이는 명령 행이다(거르기·접힘 뒤).
    Span<const CommandRow> VisibleRows() const noexcept;
    const CommandRow* FindRow(Guid command) const noexcept;
    // 모든 덮어쓰기를 지운다(확인 팝업의 OK와 같다).
    void ResetAll() noexcept;

    AccessibleRole GetAccessibleRole() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    struct CommandRef {
        const CommandSet* set = nullptr;
        const CommandInfo* info = nullptr;
    };

    bool Matches(const CommandRef& command) const noexcept;
    bool IsCollapsed(StringView category) const noexcept;
    Result<void> Rebuild() noexcept;
    // 다음 프레임에 다시 짓는다(범주 머리 누름 — 누른 버튼을 그 콜백 안에서 지우지 않는다). 트리에
    // 붙지 않았으면 바로 짓는다.
    Result<void> ScheduleRebuild() noexcept;
    Result<void> AddCategoryRow(StringView category) noexcept;
    Result<void> AddBundleRow(StringView bundle) noexcept;
    Result<void> AddCommandRow(const CommandRef& command) noexcept;
    void RefreshRows() noexcept;
    Result<SharedPtr<Element>> MakeConfirmPanel() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    float fontSize_ = 0;
    float nameMinWidth_ = BindingNameMinWidth;
    BindingManager* bindings_ = nullptr;
    uint64 changedHandle_ = 0;
    Array<CommandRef> commands_;
    Array<CommandRow> rows_;
    Array<String> collapsed_;
    String query_;
    SharedPtr<Element> column_;
    SharedPtr<SearchBox> search_;
    SharedPtr<MenuAnchor> resetAll_;
    SharedPtr<StackPanel> list_;
    SharedPtr<UiTimer> rebuildTimer_;
};

} // namespace rocks::ui
