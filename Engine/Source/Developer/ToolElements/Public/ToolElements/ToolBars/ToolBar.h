#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <ToolElements/ToolBars/ToolBarKind.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/ClippingRow.h>

namespace rocks::ui {

class Frame;
class TextLabel;
class TextShaper;

// 툴바다(Docs/Design/UiToolkit 32.4절 — UE SMultiBoxWidget 툴바 형식). ToolBarBuilder가 만든다.
// 바탕 (스타일 background, 여백 backgroundPadding) 안에 블록을 넘침 줄(ClippingRow)로 늘어놓고,
// 들어가지 않는 블록은 잘라 넘침 버튼(펼침 아이콘, "More")의 메뉴로 보낸다 — 명령·버튼 → 항목, 토글
// → 체크 항목, 콤보 → 하위 메뉴, 구분선 → 구분선, 위젯 → 위젯 항목(factory의 메뉴용 인스턴스). 블록
// 칸 여백: 버튼·토글은 buttonPadding 좌우, 콤보는 comboButtonPadding 네 변, 위젯은
// blockPadding(들여 쓰면 indentedBlockPadding). 키보드: ←·→는 일반 방향 이동, ↑·↓는 이전·다음
// 블록(UE OnKeyDown — 잘린·숨은·비활성 블록은 건너뛴다). 초점이 버튼·콤보 블록 자신에 있을 때만
// 받고(위젯 칸 안 입력은 위젯이 받는다), 끝 블록에서는 받지 않아 일반 방향 이동으로 툴바 밖으로
// 나간다 (UE ToNextFocusedPath). 접근성 역할은 Toolbar다.
//
// 스타일(Docs/Design/UiToolkit 42.7절 UWS3c3b — UE FToolBarBuilder 기본 FCoreStyle "ToolBar"·
// "SlimToolBar"): 명시 스타일이 없으면 활성 집합의 종류 항목을 따른다. 항목이 바뀌면 다음 프레임
// 시작에(배치 중에는 메뉴·초점·자식을 바꾸지 않는다) 열린 메뉴를 닫고, 버튼·토글·콤보·구분선
// 블록과 넘침 버튼을 새 스타일로 다시 짓는다(같은 자리 바꿈 — 초점은 같은 자리의 새 요소로
// 옮긴다). 위젯 칸은 factory를 다시 부르지 않고 그 자리에서 칸 여백·라벨 여백·라벨 글자를 고친다
// (위젯 상태를 지킨다). 블록 하나를 다시 짓지 못하면 그 블록은 옛 요소로 남고 번호와 원인을 경고
// 로그로 남긴다(다음 스타일 바뀜까지 다시 시도하지 않는다).
class ROCKS_TOOLELEMENTS_API ToolBar final : public Element {
    ROCKS_UI_ELEMENT(ToolBar, Element)

public:
    struct InitArgs {
        ToolBarKind kind = ToolBarKind::Normal;
        // 명시 스타일이다(비우면 활성 "ToolBar"·"SlimToolBar" 항목 — 종류별, 없으면 기본 단계
        // 값).
        Optional<ToolBarStyle> style{};
        // 글자 보이기 덮어쓰기다(비우면 스타일 showLabels).
        Optional<bool> labelVisibility{};
        SharedPtr<const CommandList> commands{};
        Array<SharedPtr<ToolBarBlock>>* blocks = nullptr;
        // Widget 블록 번호별 들여쓰기 없음 표지다(blocks와 같은 길이이거나 비어 있다).
        Array<bool>* noIndent = nullptr;
        // 블록 번호별 칸 스타일 이름이다(blocks와 같은 길이이거나 비어 있다 — 빈 이름은 툴바
        // 스타일, Docs/Design/RocksStrata 44.4.1 1 — UE FMultiBlock::StyleNameOverride). 내용은
        // 툴바로 옮겨진다.
        Array<String>* styleNames = nullptr;
        // 툴바가 따를 활성 항목 이름이다(비면 종류 이름 — UE FMultiBoxBuilder::SetStyle). style이
        // 있으면 쓰지 않는다.
        StringView styleName{};
    };

    ToolBar(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;

    // 블록 요소와 넘침 버튼을 만든다. 한 번만 부른다(두 번째는 AlreadyExists). blocks가 없으면
    // InvalidArgument다. blocks의 내용은 툴바로 옮겨진다.
    Result<void> Initialize(InitArgs&& args) noexcept;

    ToolBarKind Kind() const noexcept;
    const ToolBarStyle& Style() const noexcept;
    usize BlockCount() const noexcept;
    const ToolBarBlock* BlockAt(usize index) const noexcept;
    Element* BlockElement(usize index) const noexcept;
    // index 블록의 칸 스타일 이름과 지금 쓰는 스타일이다(44.4.1 1 — 이름이 비었거나 못 찾으면
    // 툴바 스타일, 범위 밖이면 빈 이름·툴바 스타일).
    StringView BlockStyleName(usize index) const noexcept;
    const ToolBarStyle& BlockStyle(usize index) const noexcept;
    // index 블록이 넘쳐 잘렸는지다.
    bool IsBlockClipped(usize index) const noexcept;
    bool IsOverflowing() const noexcept;
    ToolBarComboButton* OverflowButton() const noexcept;
    // 넘침 메뉴를 채운다(잘린 블록마다 — 32.4절 규칙).
    Result<void> FillOverflowMenu(MenuBuilder& menu) const noexcept;

    AccessibleRole GetAccessibleRole() const noexcept override;
    // ↑·↓를 미리보기에서 받는다(버튼의 기본 처리가 방향키를 방향 이동으로 바꾸기 전에).
    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           KeyChord chord) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    // 명시 스타일이 없으면 활성 종류 항목을 따른다(바뀌었을 때만 블록을 다시 짓는다).
    void ApplyStyles(const UiHostServices& host) noexcept override;

protected:
    // 다른 앱으로 옮겨지면 옛 앱에 건 예약을 버린다(그 타이머는 다시 돌지 않는다 — 새 앱의 첫
    // 측정이 다시 판정한다). 처음 붙을 때는 활성 항목을 바로 받아 첫 프레임부터 제 모양이다.
    void OnUiHostServicesChanged() noexcept override;

private:
    // 블록 칸 정보다(위젯 칸을 그 자리에서 다시 꾸밀 때 쓴다).
    struct BlockCell {
        bool noIndent = false;
        // 칸 스타일 이름으로 찾은 스타일이다(비면 툴바 스타일 — 이름이 없거나 못 찾음).
        Optional<ToolBarStyle> style{};
        // 다음 프레임에 받을 칸 스타일이다(pendingCellStyle이 참일 때만 뜻이 있다).
        Optional<ToolBarStyle> pendingStyle{};
        bool pendingCellStyle = false;
        // 못 찾은 이름을 이미 경고했는가다(찾을 때까지 다시 남기지 않는다).
        bool reportedMissing = false;
        // 위젯 칸 라벨의 여백 Frame과 라벨이다(라벨 없는 위젯·다른 블록은 null).
        SharedPtr<Frame> labelFrame{};
        SharedPtr<TextLabel> label{};
    };

    // 블록 요소를 짓는다. 위젯 칸 라벨 부품은 cell에 적는다. joinsNext면 다음 블록이 이 단추의
    // 선택지 콤보다(ToolBarBlock::settings).
    Result<SharedPtr<Element>> MakeBlockElement(const SharedPtr<ToolBarBlock>& block,
                                                bool joinsNext, BlockCell& cell) noexcept;
    // 넘침 버튼을 짓고 줄에 둔다(옛 버튼이 있으면 바꾼다 — 실패하면 옛 버튼을 둔다).
    Result<void> MakeOverflowButton() noexcept;
    // 지금 style_로 블록 요소와 넘침 버튼을 다시 짓는다(실패한 블록은 경고 로그를 남기고 계속).
    void RestyleBlocks() noexcept;
    // 활성 집합에서 스타일을 찾아 받을 값에 적는다. 지금과 다른 것이 있으면 참이다.
    bool FindStyles(const UiHostServices& host) noexcept;
    // 다음 프레임 시작에 RunRestyle을 예약한다(이미 예약됐으면 그대로).
    void ScheduleRestyle() noexcept;
    // 예약된 스타일(pendingStyle_)을 받아 블록을 다시 짓는다.
    void RunRestyle() noexcept;
    // 칸이 쓰는 스타일이다(칸 스타일이 있으면 그것, 아니면 툴바 스타일).
    const ToolBarStyle& CellStyle(const BlockCell& cell) const noexcept;
    // index 위젯 칸의 칸 여백·라벨 여백·라벨 색·글자 크기를 칸 스타일로 고친다.
    Result<void> RestyleWidgetCell(usize index) noexcept;
    // ClippingRow 정리 콜백이다(다음 프레임): 잘린 콤보 블록의 열린 메뉴와, 사라진 넘침 버튼
    // (IndexNone)의 열린 넘침 메뉴를 닫는다(32.3절 — 메뉴 막대와 같은 규칙).
    void CloseClipped(usize index) noexcept;
    // from 블록에서 step 방향으로 초점을 받을 수 있는 다음 블록이다(없으면 IndexNone).
    usize NextFocusableBlock(usize from, int32 step) const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    ToolBarKind kind_ = ToolBarKind::Normal;
    ToolBarStyle style_{};
    // 명시 스타일을 받았는지다(받았으면 활성 항목을 따르지 않는다).
    bool explicitStyle_ = false;
    // 따를 활성 항목 이름이다(비면 종류 이름).
    String styleName_;
    // 그 이름이 활성 집합에 없다고 이미 알렸는지다.
    bool reportedMissingStyle_ = false;
    // 앱 트리에 한 번이라도 붙어 활성 항목을 찾았는지다.
    bool foundStyles_ = false;
    // 다음 프레임에 받을 활성 항목이다(배치 중에 읽고 다음 프레임 시작에 적용한다).
    Optional<ToolBarStyle> pendingStyle_{};
    SharedPtr<UiTimer> restyle_;
    Optional<bool> labelVisibility_{};
    SharedPtr<const CommandList> commands_;
    Array<SharedPtr<ToolBarBlock>> blocks_;
    // 블록마다 하나다(blocks_와 같은 길이).
    Array<BlockCell> cells_;
    // 블록마다 칸 스타일 이름이다(blocks_와 같은 길이 — 빈 이름은 툴바 스타일).
    Array<String> styleNames_;
    SharedPtr<ClippingRow> row_;
    SharedPtr<ToolBarComboButton> overflow_;
    // 넘침 칸(구분선 + 넘침 버튼 — wrapButton.includeSeparator면 묶음, 아니면 버튼 자체)이다.
    SharedPtr<Element> overflowSlot_;
};

} // namespace rocks::ui
