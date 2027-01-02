#pragma once

#include <Localization/CultureTag.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ChordEditBox.h>
#include <ToolElements/Controls/ResetToDefaultButton.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::ui {

class HorizontalStack;
class SearchBox;
class StackPanel;
enum class CommandBindingRowKind : uint8;

// 단축키 표 값이다(Docs/Design/UiToolkit 34.7절 — UE InputBindingEditorModule 402–449행).
inline constexpr float BindingNameMinWidth = 500.0f;
inline constexpr TextLiteral BindingResetAllLabel =
    Loc("ToolElements.CommandBindingTable.ResetAll", "Reset All");
inline constexpr TextLiteral BindingResetAllQuestion =
    Loc("ToolElements.CommandBindingTable.ResetAllQuestion",
        "Reset all keyboard shortcuts to their defaults?");

// 명령 단축키 표다(Docs/Design/UiToolkit 34.7절 — UE 단축키 편집기 패널). 위에 검색 상자와 "Reset
// All", 아래 범주(명령 범주) 머리 행 · 묶음(bundle) 머리 행 · 명령 행이다. 모양은 UE Details
// 범주·그룹이다(34.7절 "행 모양"): 범주는 Header 띠, 묶음 없는 명령과 묶음 머리는 범주 이름 아래로
// 들여 쓰고, 묶음 안 명령은 깊이 띠 한 단계 더 들어간다(chord 열은 모든 행에서 같은 x). 범주와
// 묶음은 머리 행을 누르면 접고 펴며, 묶음은 처음에 접혀 있다(UE AddGroup — 검색 중에는 맞는 묶음을
// 펴 보인다). 명령 행은 [이름(최소 500 − 깊이 띠, 설명 + 기본값 툴팁)][주 chord][보조
// chord][기본값 되돌리기]이고 접근성은 ListItem(이름은 명령 이름)이다. 범주 안 정렬은 UE
// FChordSort다 — 묶음이 있으면 묶음 이름, 없으면 자기 이름을 비교하고 같으면 이름(ASCII 대소문자
// 무시). 이름·범주·묶음·설명은 그 창의 언어로 푼 글자로 정렬·검색하고, 언어가 바뀌면 다시 풀어
// 글자가 바뀌었을 때만 다시 정렬해 다음 프레임에 행을 다시 짓는다(Docs/Design/Localization 9.2c절
// LZ2c1b). 범주의 같음·접힘은 Text 같음(IsIdentical)이라 언어가 바뀌어도 접힌 범주는 접힌 채다.
// 검색(UE 232–399행): 낱말은 이름·설명·chord 글자 부분 일치(AND, ASCII 대소문자 무시),
// `keybind:"Ctrl+S"`(따옴표면 chord 정확 일치), `unbound`(바인딩 없음), `context:<범주>`(따옴표면
// 정확 일치). 거른 뒤 빈 범주·묶음은 숨긴다. "Reset All"은 확인 팝업 뒤 모든 덮어쓰기를 지운다(UE와
// 달리 재시작 없이 바로 — 바뀜 알림). 바인딩이 바뀌면(다른 칸의 Override 포함) 칸과 되돌리기를 다시
// 맞춘다. 저장은 앱이 BindingManager 바뀜 알림에서 한다(34.5절). 명령은 {셋, GUID}로 들고 쓸 때
// 셋에서 찾는다(표를 만든 뒤 셋에 Add가 있어도 안전하다 — 새 명령은 표를 다시 만들 때 보인다).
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
        // 행 요소다(ListItem).
        SharedPtr<Element> line;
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
    // 범주를 접거나 편다(머리 행 누름과 같다). category는 명령 정의의 범주 Text다(같음은
    // Text::IsIdentical — 빈 Text는 범주 없는 명령의 "General" 묶음).
    //
    // 사용 예:
    //   (void)table.SetCategoryExpanded(levelCategory, false);
    Result<void> SetCategoryExpanded(const Text& category, bool expanded) noexcept;
    // 범주 category 안 묶음 bundle을 접거나 편다(묶음 머리 누름과 같다 — 다음 프레임에 다시
    // 짓는다). 같음은 두 Text의 IsIdentical이다. 묶음은 처음에 접혀 있다(UE AddGroup). 검색 글자가
    // 있는 동안은 그 검색 안에서만 접힌다(검색 글자가 바뀌면 맞는 묶음은 다시 펴 보인다). 표를
    // 만들기 전이면 NotReady다.
    //
    // 사용 예:
    //   (void)table.SetBundleExpanded(levelCategory, fileBundle, true);
    Result<void> SetBundleExpanded(const Text& category, const Text& bundle,
                                   bool expanded) noexcept;
    // 지금 보이는 명령 행이다(거르기·접힘 뒤).
    Span<const CommandRow> VisibleRows() const noexcept;
    const CommandRow* FindRow(Guid command) const noexcept;
    // 모든 덮어쓰기를 지운다(확인 팝업의 OK와 같다).
    void ResetAll() noexcept;
    // "Reset All" 버튼과 확인 팝업의 OK 버튼이다(OK는 팝업이 열려 있을 때만 — 시험 접근자).
    MenuAnchor* ResetAllButton() const noexcept;
    Button* ResetAllConfirmButton() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    // 행·머리 여백, 묶음 들여쓰기, chord 칸 사이, 위 줄 간격을 테마 키("CommandBindingTable.*" —
    // Docs/Design/UiToolkit 42.7절 UWS3a2)로 받는다. 위 줄 간격은 바로 넣고, 행 값이 바뀌면 행을
    // 다음 프레임에 다시 짓는다(Application 트리 밖 host면 바로 — ScheduleRebuild). 확인 팝업은 열
    // 때 키를 읽는다.
    void ApplyStyles(const UiHostServices& host) noexcept override;
    // 명령 글자를 새 언어로 다시 풀고, 바뀐 글자가 있으면 다시 정렬해 행을 다시 짓는다(같으면
    // 그대로).
    void ApplyTextContext(const UiHostServices& host) noexcept override;

private:
    // 표가 든 명령이다. 글자는 그 창의 언어로 푼 정렬·검색용 사본이다(행 글자는 Text를 묶는다).
    struct CommandRef {
        const CommandSet* set = nullptr;
        Guid id{};
        // 등록 순서다(정렬 값이 같으면 이 순서 — 언어가 바뀌어 다시 정렬해도 같다).
        usize order = 0;
        // 범주 그룹 순번이다(같은 범주 Text는 같은 순번 — 글자가 같은 다른 범주와 섞이지 않게).
        usize categoryGroup = 0;
        String label;
        String description;
        String category;
        String bundle;
    };

    // commands_의 글자를 지금 문맥으로 다시 풀고 바뀐 것이 있으면 changed를 참으로 한다(해석
    // 실패는 Error 로그와 원문 패턴 — 할당 실패만 오류).
    Result<void> ResolveCommands(bool& changed) noexcept;
    // commands_를 범주 → 묶음 또는 이름 → 이름 순서로 둔다(같으면 등록 순서 — 안정).
    // 오류: 할당 실패(순서는 그대로).
    Result<void> SortCommands() noexcept;
    // commands_를 정렬한 언어다.
    CultureTag sortedCulture_;
    // 범주·묶음 쌍이다(같음은 둘 다 Text 같음).
    struct BundleKey {
        Text category;
        Text bundle;
    };

    bool Matches(const CommandRef& command, const CommandInfo& info) const noexcept;
    bool IsCollapsed(const Text& category) const noexcept;
    // 지금 보이는 펼침이다(검색 중이면 검색 안에서 접은 것만 접힘, 아니면 편 것만 펼침).
    bool IsBundleExpanded(const Text& category, const Text& bundle) const noexcept;
    // 검색 글자를 기억한다(바뀌면 검색 안에서 접은 묶음을 잊는다).
    Result<void> StoreQuery(StringView text) noexcept;
    Result<void> Rebuild() noexcept;
    // 다음 프레임에 다시 짓는다(범주 머리 누름 — 누른 버튼을 그 콜백 안에서 지우지 않는다). 트리에
    // 붙지 않았으면 바로 짓는다.
    Result<void> ScheduleRebuild() noexcept;
    // 행 앞 [깊이 띠][펼침 칸]을 line에 넣는다(arrow면 펼침 화살표, 아니면 빈 칸 — UE Hidden).
    Result<void> AddLead(HorizontalStack& line, uint32 depth, bool arrow, bool expanded) noexcept;
    // 묶음과 명령 이름 앞 여백이다.
    float NameLead() const noexcept;
    // 범주·묶음 머리 행(누르면 onClicked — 접고 펴기)이다.
    Result<void> AddHeaderRow(CommandBindingRowKind kind, const Text& shown, uint32 depth,
                              bool expanded, Delegate<void()>&& onClicked) noexcept;
    Result<void> AddCategoryRow(const Text& category) noexcept;
    Result<void> AddBundleRow(const Text& category, const Text& bundle, bool expanded) noexcept;
    Result<void> AddCommandRow(const CommandSet& set, const CommandInfo& info,
                               uint32 depth) noexcept;
    void RefreshRows() noexcept;
    Result<SharedPtr<Element>> MakeConfirmPanel() noexcept;
    // host가 없으면 붙은 집합에서 찾는다(붙기 전이면 기본 단계 값). row·header는 행 안 여백,
    // bundleIndent는 깊이 띠 한 단계 폭, expanderPadding·namePadding·categoryNamePadding은 디테일
    // 격자 키다(Inspector와 같은 x — 34.7절 "행 모양").
    struct Spacing {
        Vec4 row{};
        Vec4 header{};
        Vec4 chordGap{};
        float bundleIndent = 0;
        float topGap = 0;
        float expanderPadding = 0;
        float namePadding = 0;
        float categoryNamePadding = 0;
        bool operator==(const Spacing&) const noexcept = default;
    };
    Spacing ResolveSpacing(const UiHostServices* host) const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    float fontSize_ = 0;
    float nameMinWidth_ = BindingNameMinWidth;
    BindingManager* bindings_ = nullptr;
    DelegateHandle changedHandle_{};
    Array<CommandRef> commands_;
    Array<CommandRow> rows_;
    // 접은 범주다(명령 정의 범주 Text의 사본 — 같음은 IsIdentical).
    Array<Text> collapsed_;
    // 편 묶음(검색 밖)과 검색 안에서 접은 묶음이다.
    Array<BundleKey> expandedBundles_;
    Array<BundleKey> searchCollapsedBundles_;
    String query_;
    SharedPtr<Element> column_;
    SharedPtr<SearchBox> search_;
    SharedPtr<MenuAnchor> resetAll_;
    SharedPtr<Button> resetAllOk_;
    SharedPtr<StackPanel> list_;
    // 위 줄(검색·Reset All)과 스크롤 칸이다(자식이 쥔다 — 위 줄 간격을 다시 넣는다).
    StackPanel* top_ = nullptr;
    Element* scroll_ = nullptr;
    Spacing spacing_{};
    SharedPtr<UiTimer> rebuildTimer_;
};

} // namespace rocks::ui
