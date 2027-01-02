#pragma once

#include <Core/Containers/Array.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarComboOptions.h>
#include <ToolElements/ToolBars/ToolBarOverlay.h>

namespace rocks::ui {

// 툴바를 짓는다(Docs/Design/UiToolkit 32.4절 — UE FToolBarBuilder·FSlimHorizontalToolBarBuilder).
// 블록을 차례로 더하고 MakeToolBar로 툴바를 만든다. 첫 실패를 보존하고 그 뒤 호출은 아무것도 하지
// 않는다 — MakeToolBar가 그 오류를 돌려준다. 명령 목록은 툴바가 공유 소유한다(오래 사는 툴바 —
// MenuBuilder의 빌림과 다르다). 단 CommandList는 정의(CommandSet)·바인딩(BindingManager)을 빌리므로
// 그 둘은 툴바보다 오래 살아야 한다(독 트리처럼 툴바를 다른 곳이 쥐면 정의를 그보다 늦게 푼다).
// shaper는 글자·툴팁을 셰이핑한다. style을 주면 툴바가 그 스타일로 고정되고, 비우면 활성 집합의
// "ToolBar"·"SlimToolBar" 항목을 따른다(42.7절 UWS3c3b).
//
// 구분선(UE FToolBarBuilder와 같다): AddSeparator는 늘 넣는다(맨 앞·이어진 구분선도). BeginSection
// (separator = true)의 구분선은 그 묶음의 첫 블록이 들어올 때 앞 블록이 있으면 넣는다 — 빈 묶음은
// 아무것도 남기지 않는다(ApplySectionBeginning). 맨 끝 구분선은 지우지 않는다(MenuBuilder는
// 지운다). 라벨도 아이콘도 없는 버튼은 툴바에 둘 수 없어 원인 로그와 함께 뺀다(아이콘만 있는 버튼은
// 된다 — 넘침 메뉴에서는 라벨 없는 비명령 버튼을 로그와 함께 뺀다, UE CreateMenuEntry 97–126행).
//
// 사용 예:
//   ToolBarBuilder bar(allocator, shaper, commands, ToolBarKind::Normal);
//   bar.AddCommand(SaveId, MenuCheckKind::None, icons::Save);
//   bar.AddToggle(Loc("Level.Play", "Play"), icons::Play, isPlaying, onPlayChanged,
//                 Loc("Level.PlayToolTip", "Start or stop"));
//   bar.AddComboButton(Loc("Level.Options", "Options"), icons::Settings, fillOptions);
//   bar.AddSeparator();
//   auto toolbar = bar.MakeToolBar();
class ROCKS_TOOLELEMENTS_API ToolBarBuilder final {
public:
    ToolBarBuilder(Allocator& allocator, SharedPtr<TextShaper> shaper,
                   SharedPtr<const CommandList> commands, ToolBarKind kind,
                   Optional<ToolBarStyle> style = {}) noexcept;

    // 글자·툴팁 문구는 블록이 복제해 쥐고 칸·넘침 메뉴가 묶는다(언어 전환을 따른다 — Docs/Design/
    // Localization 9.2c절 LZ2c1a). 빈 문구는 Text::IsEmpty로 본다.
    //
    // 명령 버튼이다. 체크 질의가 묶인 명령(IsCheckable)은 토글로 보인다(check가 None이면 Check).
    // 라벨은 labelOverride가 있으면 그것, 아니면 명령 이름이다. 툴팁은 명령 설명 + 단축키다. 명령
    // 목록이 없거나 id가 정의에 없으면 빌더 상태가 NotFound다.
    void AddCommand(Guid id, MenuCheckKind check = MenuCheckKind::None, VectorImageKey icon = {},
                    const Text& labelOverride = {}) noexcept;
    // commands 목록의 명령 버튼이다(UE ToolMenus가 항목마다 문맥에서 찾은 목록을
    // PushCommandList로 쓰는 것과 같다 — 메뉴 등록부가 채우기 문맥의 여러 목록에서 찾은 것을
    // 넘긴다). commands는 만든 툴바보다 오래 산다. 나머지는 위 AddCommand와 같다.
    void AddCommand(Guid id, const CommandList& commands, MenuCheckKind check = MenuCheckKind::None,
                    VectorImageKey icon = {}, const Text& labelOverride = {}) noexcept;
    // 아이콘만 있는 commands 목록의 명령 버튼이다(UE LabelOverride 빈 글 — 새 viewport 툴바
    // Transform 묶음처럼 글 없이 아이콘·툴팁만 둔다). 넘침 메뉴에서는 명령 이름이 보인다. 나머지는
    // 위 AddCommand와 같다. toolTip을 주면 명령 설명 대신 보인다(단축키는 그대로 붙는다 — 지금
    // 값을 함께 알리는 순환 단추).
    void AddIconCommand(Guid id, const CommandList& commands, MenuCheckKind check,
                        VectorImageKey icon, const Text& toolTip = {}) noexcept;
    // 동작 버튼이다(action의 execute·canExecute·isChecked·check를 쓴다 — check가 None이 아니면
    // 토글). toolTip이 비면 action의 툴팁 문구를 쓴다.
    void AddButton(const Text& label, VectorImageKey icon, MenuAction action,
                   const Text& toolTip = {}) noexcept;
    // 토글이다. isChecked가 상태를 정하고 누르면 onChanged(새 값)를 부른다. isVisible이 묶였으면
    // 거짓인 동안 칸이 없고 넘침 메뉴에도 없다(다른 토글이나 고름에 딸린 선택지).
    void AddToggle(const Text& label, VectorImageKey icon, Delegate<bool()> isChecked,
                   Delegate<void(bool)> onChanged, const Text& toolTip = {},
                   Delegate<bool()> isVisible = {}) noexcept;
    // 콤보 버튼이다(누르면 fill로 메뉴를 짓는다). 아이콘만 두려면 AddIconComboButton을 쓴다(label이
    // 비면 넘침 메뉴에 이름 없는 줄이 생긴다). canExecute가 묶였으면 그 값이 켜짐이다(UE 콤보
    // 블록의 FUIAction CanExecute — 넘침 메뉴의 하위 메뉴 항목도 같다).
    void AddComboButton(const Text& label, VectorImageKey icon, MenuFill fill,
                        const Text& toolTip = {}, Delegate<bool()> canExecute = {}) noexcept;
    // 툴바에는 아이콘만 두는 콤보다. menuLabel은 넘침 메뉴의 하위 메뉴 이름이다. menuLabel이 비면
    // 원인 로그와 함께 뺀다. 나머지는 AddComboButton과 같다.
    //
    // 사용 예:
    //   bar.AddIconComboButton(Loc("View.Show", "Show"), icons::Eye, fillShow, showToolTip);
    void AddIconComboButton(const Text& menuLabel, VectorImageKey icon, MenuFill fill,
                            const Text& toolTip = {}, Delegate<bool()> canExecute = {}) noexcept;
    // 글·아이콘·보이기가 상태를 따라 바뀌는 콤보다. options의 label과 liveLabel이 모두 비면
    // 아이콘만 둔다. 넘침 메뉴에서 보일 이름(menuLabel, 비면 label)이 없으면 원인 로그와 함께
    // 뺀다.
    //
    // 사용 예(툴바를 다시 짓지 않고 지금 속도를 보이는 콤보):
    //   bar.AddComboButton({.menuLabel = Loc("View.Speed", "Camera Speed"),
    //                       .icon = speedIcon,
    //                       .liveLabel = Move(speedText)}, fillSpeed);
    void AddComboButton(ToolBarComboOptions options, MenuFill fill) noexcept;
    // 분할 콤보다: 왼쪽 단추는 commands의 명령을 부르고, 오른쪽 콤보는 그 선택지를 연다(UE
    // SToolBarComboButtonBlock의 split button). 둘은 한 칸이라 함께 잘리고 함께 숨는다. 글자는
    // 오른쪽에 있고 비면 화살표만 남는다. check가 None이면 누르기만 하는 단추이고 오른쪽은
    // settingsComboButton 모양이다. options의 빈 값은 명령의 것을 쓴다(menuLabel·툴팁·켜짐·
    // 보이기). Slim 툴바 전용이다. 다른 툴바면 원인 로그와 함께 빼고, id가 정의에 없으면 빌더
    // 상태가 NotFound다. commands는 만든 툴바보다 오래 산다.
    //
    // 사용 예(격자 맞춤을 켜고 끄고, 옆에서 격자 크기를 고른다):
    //   bar.AddSplitComboButton(GridSnapId, commands, MenuCheckKind::Check,
    //                           {.icon = gridIcon, .liveLabel = Move(gridText)}, fillSizes);
    void AddSplitComboButton(Guid id, const CommandList& commands, MenuCheckKind check,
                             ToolBarComboOptions options, MenuFill fill) noexcept;
    // 바로 앞 단추의 선택지를 여는 좁은 콤보다(UE split button의 오른쪽 — settingsComboButton).
    // 툴바에서는 앞 단추에 맞닿은 세로 말줄임만 보이고, label은 접근 이름과 넘침 메뉴의 하위 메뉴
    // 이름이다. Slim 툴바 전용이다. label이 비었거나 다른 툴바면 원인 로그와 함께 뺀다.
    // canExecute가 묶였으면 그 값이 켜짐이다(AddComboButton과 같다).
    //
    // 사용 예(누르면 순환, 옆을 누르면 고르기):
    //   bar.AddIconCommand(CycleId, commands, MenuCheckKind::None, icon);
    //   bar.AddSettingsComboButton(Loc("View.Space", "Coordinate System"), fillSpaces);
    void AddSettingsComboButton(const Text& label, MenuFill fill, const Text& toolTip = {},
                                Delegate<bool()> canExecute = {}) noexcept;
    // 위젯 칸이다(factory는 툴바용·넘침 메뉴용으로 부른다). noIndent면 blockPadding, 아니면
    // indentedBlockPadding이다(UE AddWidget bNoIndent).
    void AddWidget(const Text& label, ToolBarWidgetFactory factory, bool noIndent = false) noexcept;
    void AddSeparator() noexcept;
    // 메뉴에서 꺼내 펼친 단추 묶음 뒤의 빈칸이다(폭은 칸 스타일 raisedChildrenRightPadding — UE
    // RaisedChildrenRightPadding). 늘 넘침 메뉴에 나오지 않는다. 펼친 단추가 모두 숨을 수 있으면
    // isVisible을 묶어 빈칸도 함께 숨긴다.
    void AddRaisedSpacer(Delegate<bool()> isVisible = {}) noexcept;
    // 남는 폭을 받는 칸이다. 뒤 블록이 오른쪽 끝에 붙는다. 잘리지 않고 넘침 메뉴에도 나오지
    // 않는다(UE FToolMenuEntryStyleData FillSize 1).
    void AddStretch() noexcept;
    // 뒤에 더하는 블록들이 좁은 툴바에서 잘리는 차례다(UE FMenuEntryResizeParams — 우선순위가
    // 높을수록 오래 남는다). BeginSection이 기본값으로 되돌린다. stretch는 쓰지 않는다(AddStretch).
    //
    // 사용 예(메뉴에도 있는 펼친 단추 — 먼저 잘리고 넘침 메뉴에는 나오지 않는다):
    //   bar.SetBlockResize({.priority = 900});
    //   bar.AddComboButton(...);
    //   bar.SetBlockResize({.appearsInOverflow = false});
    //   bar.AddIconCommand(...);
    void SetBlockResize(const ClippingRowRule& rule) noexcept;
    // 묶음을 시작한다(UE BeginSection — name은 확장 지점 이름, 지금은 쓰지 않는다).
    void BeginSection(StringView name = {}, bool separator = true) noexcept;
    // 글자 보이기 덮어쓰기다(비우면 스타일 showLabels).
    void SetLabelVisibility(Optional<bool> visible) noexcept;
    // 툴바가 종류 이름 대신 따를 활성 항목 이름이다(UE FMultiBoxBuilder::SetStyle — 상태 표시줄
    // 툴바의 StatusBarToolBarStyleName). 테마·밀도가 바뀌면 다시 찾는다. 활성 집합에 없으면 Warning
    // 뒤 종류 항목이다. 생성자에 style을 주었으면 쓰지 않는다. 할당 오류는 빌더 상태에 남는다.
    void SetStyleName(StringView name) noexcept;
    // 다음에 더하는 블록 하나(버튼·토글·콤보·위젯)의 칸 스타일 이름이다(Docs/Design/RocksStrata
    // 44.4.1 1 — UE StyleNameOverride). 구분선은 받지 않고 이름을 다음 블록에 넘긴다. 빈 이름은
    // 툴바 스타일이다. 툴바가 활성 스타일 집합에서 그 이름의 ToolBarStyle을 찾는다(없으면 Warning
    // 뒤 툴바 스타일).
    void SetNextBlockStyle(StringView name) noexcept;
    // 다음에 더하는 블록 하나의 겹침 아이콘이다(UE FSlateIcon overlay — 44.4.1 5). 아이콘 위에 같은
    // 크기로 color 색을 겹쳐 그린다. 빈 키면 겹침이 없다.
    void SetNextBlockOverlay(VectorImageKey icon, ColorRef color) noexcept;
    // 다음에 더하는 단추 하나의 겹침 그림이 상태에 따라 바뀔 때 준다(SetNextBlockOverlay보다
    // 먼저다). 툴바를 다시 짓지 않고 배지를 바꾼다. 콤보와 위젯은 무시한다.
    // 겹칠 자리가 아이콘이므로 아이콘이 없는 단추도 무시한다.
    //
    // 사용 예:
    //   bar.SetNextBlockLiveOverlay(Delegate<ToolBarOverlay()>::CreateLambda(
    //       [jobs]() noexcept {
    //           return jobs->IsRunning() ? ToolBarOverlay{.icon = RunningBadge} : ToolBarOverlay{};
    //       }));
    //   bar.AddButton(jobsText, jobsIcon, showJobs);
    void SetNextBlockLiveOverlay(Delegate<ToolBarOverlay()>&& overlay) noexcept;
    // 다음에 더하는 블록 하나의 글자 보이기다(SetLabelVisibility보다 먼저다 — UE 콤보 블록
    // SetLabelVisibility). 비우면 툴바의 값을 따른다. 아이콘만 보이는 툴바에서 지금 고른 이름을
    // 보이는 콤보 하나에 쓴다.
    //
    // 사용 예:
    //   bar.SetLabelVisibility(false);
    //   bar.SetNextBlockLabelVisibility(true);
    //   bar.AddComboButton(modeName, modeIcon, fillModes);
    void SetNextBlockLabelVisibility(Optional<bool> visible) noexcept;
    // 다음에 더하는 블록 하나의 보이기다(블록이 가진 보이기 대신이다). 거짓인 동안 칸이 없고 넘침
    // 메뉴에도 없다. 툴바를 다시 짓지 않고 경고 단추를 냈다 거둘 때 쓴다. 구분선은 받지 않고 다음
    // 블록에 넘긴다.
    //
    // 사용 예:
    //   bar.SetNextBlockVisibility(Delegate<bool()>::CreateLambda(
    //       [view]() noexcept { return !view->IsRealtime(); }));
    //   bar.AddButton(Text(), warningIcon, turnOn, toolTip);
    void SetNextBlockVisibility(Delegate<bool()>&& isVisible) noexcept;
    // 다음에 더하는 콤보 하나가 아래 화살표를 보이는가다(처음 보인다). 톱니처럼 그림만으로 메뉴임을
    // 아는 단추가 끈다(Docs/Design/RocksStrata 44.4.5절). 콤보가 아닌 블록은 무시한다.
    void SetNextBlockDownArrow(bool shown) noexcept;
    // 생성자에 준 명령 목록이다(없으면 null). AddCommand는 이 목록에서 찾으므로, 메뉴 등록부처럼
    // 명령 항목을 넣기 전에 정의가 있는지 미리 볼 때 쓴다(없는 id는 빌더 상태를 NotFound로 둔다).
    const CommandList* Commands() const noexcept {
        return commands_.Get();
    }

    Result<SharedPtr<ToolBar>> MakeToolBar() noexcept;

private:
    // commands(null이면 NotFound) 목록의 명령 버튼이다(iconOnly면 글이 없다).
    void AddCommandFrom(Guid id, const CommandList* commands, MenuCheckKind check, bool iconOnly,
                        VectorImageKey icon, const Text& labelOverride,
                        const Text& toolTip) noexcept;
    // 콤보 블록을 만들어 넣는다(settings면 선택지 콤보).
    void AddComboBlock(const Text& label, VectorImageKey icon, MenuFill fill, const Text& toolTip,
                       Delegate<bool()> canExecute, bool settings,
                       const Text& menuLabel = {}) noexcept;
    // options와 fill을 콤보 블록에 옮기고 넣는다(block이 null이면 아무것도 하지 않는다).
    void PushCombo(SharedPtr<ToolBarBlock> block, ToolBarComboOptions options,
                   MenuFill fill) noexcept;
    // 새 블록을 만든다(실패하면 상태에 남기고 null).
    SharedPtr<ToolBarBlock> NewBlock(ToolBarBlockKind kind, const Text& label, VectorImageKey icon,
                                     const Text& toolTip) noexcept;
    void Push(SharedPtr<ToolBarBlock> block, bool noIndent = false) noexcept;
    // 뺀 블록의 칸 스타일·겹침·글자 보이기를 버린다(다음 블록에 넘어가지 않게).
    void DropNextBlockLook() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<const CommandList> commands_;
    ToolBarKind kind_;
    // 명시 스타일이다(비우면 툴바가 활성 항목을 따른다).
    Optional<ToolBarStyle> style_;
    Optional<bool> labelVisibility_{};
    // 따를 활성 항목 이름이다(비면 종류 이름).
    String styleName_;
    Array<SharedPtr<ToolBarBlock>> blocks_;
    Array<bool> noIndent_;
    // 블록마다 칸 스타일 이름이다(blocks_와 같은 길이).
    Array<String> styleNames_;
    // 다음 블록에 줄 칸 스타일 이름·겹침 아이콘이다.
    String nextStyle_;
    VectorImageKey nextOverlay_{};
    ColorRef nextOverlayColor_{ColorSource::Foreground};
    Delegate<ToolBarOverlay()> nextLiveOverlay_{};
    Optional<bool> nextLabelVisibility_{};
    bool nextDownArrow_ = true;
    Delegate<bool()> nextVisibility_{};
    ClippingRowRule resize_{};
    // BeginSection 뒤 첫 블록 앞에 구분선을 넣을지다(UE bSectionNeedsToBeApplied).
    bool sectionPending_ = false;
    bool sectionSeparator_ = false;
    Result<void> status_ = Result<void>::Success();
};

} // namespace rocks::ui
