#pragma once

#include <Core/Containers/Array.h>
#include <ToolElements/ToolBars/ToolBar.h>

namespace rocks::ui {

// 툴바를 짓는다(Docs/Design/UiToolkit 32.4절 — UE FToolBarBuilder·FSlimHorizontalToolBarBuilder).
// 블록을 차례로 더하고 MakeToolBar로 툴바를 만든다. 첫 실패를 보존하고 그 뒤 호출은 아무것도 하지
// 않는다 — MakeToolBar가 그 오류를 돌려준다. 명령 목록은 툴바가 공유 소유한다(오래 사는 툴바 —
// MenuBuilder의 빌림과 다르다). shaper는 글자·툴팁을 셰이핑한다.
//
// 구분선: 이어진 구분선은 하나로 합치고 맨 앞 구분선은 넣지 않는다. 맨 끝 구분선은 지우지 않는다
// (UE와 같다 — MenuBuilder는 지운다). BeginSection(separator = true)은 앞 블록이 있으면 구분선을
// 둔다. 명령도 라벨도 아이콘도 없는 버튼은 원인 로그와 함께 뺀다(UE는 조용히 빠뜨림 — 97–126행).
//
// 사용 예:
//   ToolBarBuilder bar(allocator, shaper, commands, ToolBarKind::Normal);
//   bar.AddCommand(SaveId, MenuCheckKind::None, icons::Save);
//   bar.AddToggle("Play", icons::Play, isPlaying, onPlayChanged, "Start or stop");
//   bar.AddComboButton("Options", icons::Settings, fillOptions, "Toolbar options");
//   bar.AddSeparator();
//   auto toolbar = bar.MakeToolBar();
class ROCKS_TOOLELEMENTS_API ToolBarBuilder final {
public:
    ToolBarBuilder(Allocator& allocator, SharedPtr<TextShaper> shaper,
                   SharedPtr<const CommandList> commands, ToolBarKind kind,
                   Optional<ToolBarStyle> style = {}) noexcept;

    // 명령 버튼이다. 체크 질의가 묶인 명령(IsCheckable)은 토글로 보인다(check가 None이면 Check).
    // 라벨은 labelOverride가 있으면 그것, 아니면 명령 이름이다. 툴팁은 명령 설명 + 단축키다. 명령
    // 목록이 없거나 id가 정의에 없으면 빌더 상태가 NotFound다.
    void AddCommand(Guid id, MenuCheckKind check = MenuCheckKind::None, VectorImageKey icon = {},
                    StringView labelOverride = {}) noexcept;
    // 동작 버튼이다(action의 execute·canExecute·isChecked·check를 쓴다 — check가 None이 아니면
    // 토글).
    void AddButton(StringView label, VectorImageKey icon, MenuAction action,
                   StringView toolTip = {}) noexcept;
    // 토글이다. isChecked가 상태를 정하고 누르면 onChanged(새 값)를 부른다.
    void AddToggle(StringView label, VectorImageKey icon, Delegate<bool()> isChecked,
                   Delegate<void(bool)> onChanged, StringView toolTip = {}) noexcept;
    // 콤보 버튼이다(누르면 fill로 메뉴를 짓는다).
    void AddComboButton(StringView label, VectorImageKey icon, MenuFill fill,
                        StringView toolTip = {}) noexcept;
    // 위젯 칸이다(factory는 툴바용·넘침 메뉴용으로 부른다). noIndent면 blockPadding, 아니면
    // indentedBlockPadding이다(UE AddWidget bNoIndent).
    void AddWidget(StringView label, ToolBarWidgetFactory factory, bool noIndent = false) noexcept;
    void AddSeparator() noexcept;
    // 묶음을 시작한다(UE BeginSection — name은 확장 지점 이름, 지금은 쓰지 않는다).
    void BeginSection(StringView name = {}, bool separator = true) noexcept;
    // 글자 보이기 덮어쓰기다(비우면 스타일 showLabels).
    void SetLabelVisibility(Optional<bool> visible) noexcept;

    Result<SharedPtr<ToolBar>> MakeToolBar() noexcept;

private:
    // 새 블록을 만든다(실패하면 상태에 남기고 null).
    SharedPtr<ToolBarBlock> NewBlock(ToolBarBlockKind kind, StringView label, VectorImageKey icon,
                                     StringView toolTip) noexcept;
    void Push(SharedPtr<ToolBarBlock> block, bool noIndent = false) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<const CommandList> commands_;
    ToolBarKind kind_;
    ToolBarStyle style_;
    Optional<bool> labelVisibility_{};
    Array<SharedPtr<ToolBarBlock>> blocks_;
    Array<bool> noIndent_;
    Result<void> status_ = Result<void>::Success();
};

} // namespace rocks::ui
