#pragma once

#include "../Actions/AssetBrowserImportOptionsQuestion.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/MetricStyles.h>

namespace rocks::ui {

class Button;
class CheckBox;
class HeaderRow;
class StackPanel;
class TextComboBox;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AssetImportSourceRow;

// 임포트 창 내용의 폭과, 이보다 길면 스크롤하는 높이다(UE SOpenVDBImportWindow — InspectorBox 폭
// 400과 창 여백, MaxDesiredHeight 650).
inline constexpr float ImportOptionsWidth = 440.0f;
inline constexpr float ImportOptionsMaxHeight = 650.0f;

// 임포트 창의 내용이다(Docs/Design/RocksStrata 23.10절 4 — UE SOpenVDBImportWindow): 무엇을
// 가져오는지 한 줄과 Reset to Default, 만들 에셋의 경로, Import Sequence 확인란과 찾은 파일 수(짝
// 임포터가 있을 때), 묶음마다 제목과 콤보들, 원본 정보 표다. 임포터가 답한 칸
// (AssetImportOptionPreview)을 그대로 그리고 고른 후보(selected)만 바꾼다. 원본 형식은 모른다.
//
// 사용 예(prompter):
//   auto view = SharedPtr<AssetImportOptionsView>::TryMake(allocator, allocator, shaper);
//   (void)view.Value()->Initialize(question);
//   view.Value()->SetOnChanged(...);   // dialog->SetButtonEnabled(0, canImport)
//   // CustomDialog content = view — 답할 때 IsSequence()를 읽는다.
//
// 수명: question.options는 답할 때까지 산다(동작이 쥔다). 답하기 전에 Detach를 부른다(닫은 창은
// 다음 프레임에 빠져 이 객체가 더 오래 산다). 나머지 값은 복사한다.
// UI 스레드 전용이다.
class AssetImportOptionsView final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetImportOptionsView, ui::Element)

public:
    AssetImportOptionsView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AssetImportOptionsView() noexcept override;

    // 부품을 만들고 처음 값을 보인다. 오류: options가 없거나 셰이퍼가 없음 InvalidArgument, 두 번
    // 부르면 AlreadyExists, 할당·셰이핑 실패.
    Result<void> Initialize(const AssetBrowserImportOptionsQuestion& question) noexcept;
    // 고른 것이 바뀌면 부른다(인자는 지금 고른 것으로 가져올 수 있는지다 — Import 단추).
    void SetOnChanged(Delegate<void(bool)>&& callback) noexcept;
    // question.options를 놓고 입력을 끈다(창을 닫은 뒤 — 더는 고르지 못한다).
    void Detach() noexcept;

    bool CanImport() const noexcept;
    bool IsSequence() const noexcept {
        return sequence_;
    }

    // 시퀀스 확인란을 바꾼다(머리 줄과 경로가 따라온다). 짝 임포터가 없으면 InvalidArgument다.
    Result<void> SetSequence(bool sequence) noexcept;
    // row 칸에서 choice 후보를 고른다(사람이 고른 것과 같다). 범위 밖은 InvalidArgument다.
    Result<void> Choose(usize row, usize choice) noexcept;
    // 모든 칸과 시퀀스 확인란을 처음 값으로 되돌린다(Reset to Default 단추).
    Result<void> ResetToDefault() noexcept;

    // 지금 보이는 것이다(시험·self-check). 없는 부품은 빈 글이나 nullptr이다.
    StringView HeadingShown() const noexcept;
    StringView PathShown() const noexcept;
    ui::CheckBox* SequenceCheck() const noexcept;
    ui::Button* ResetButton() const noexcept;
    ui::TextComboBox* ComboAt(usize row) const noexcept;
    // row 칸 아래의 안내다.
    StringView NoteShown(usize row) const noexcept;
    usize SourceRowCount() const noexcept;
    AssetImportSourceRow* SourceRowAt(usize index) const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

protected:
    // 간격을 테마 값으로 다시 넣는다.
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;

private:
    // 자식 사이 간격이 테마 단계를 따르는 쌓기다.
    struct SpacedStack {
        SharedPtr<ui::StackPanel> stack;
        const ui::MetricKey<float>* spacing = nullptr;
    };

    Result<SharedPtr<ui::StackPanel>> MakeStack(bool vertical,
                                                const ui::MetricKey<float>& spacing) noexcept;
    // 좁으면 말줄임표를 보이는 글자다(toolTip이 비면 툴팁이 없다).
    Result<SharedPtr<ui::TextLabel>> MakeLabel(const Text& text, const Text& toolTip) noexcept;
    Result<void> BuildHeading() noexcept;
    Result<void> BuildPath() noexcept;
    Result<void> BuildSequence(usize fileCount) noexcept;
    Result<void> BuildGroups() noexcept;
    Result<void> BuildGroup(usize group) noexcept;
    Result<SharedPtr<ui::TextComboBox>> MakeCombo(usize row) noexcept;
    // row 칸의 안내를 stack 끝에 폭에 맞춰 줄을 나누어 넣는다(안내가 없으면 넣지 않는다).
    Result<void> AddNote(ui::StackPanel& stack, usize row) noexcept;
    // 후보 목록 list의 choice 문구다(options를 놓았으면 빈 글).
    Text ChoiceLabel(usize list, usize choice) const noexcept;
    Result<void> BuildTable() noexcept;
    // 머리 줄과 경로를 시퀀스 확인란에 맞춘다.
    Result<void> ShowTarget() noexcept;
    void NotifyChanged() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    AssetImportOptionPreview* options_ = nullptr;
    String singlePath_;
    String sequencePath_;
    Text singleHeading_;
    Text sequenceHeading_;
    bool canSequence_ = false;
    bool defaultSequence_ = false;
    bool sequence_ = false;
    bool initialized_ = false;
    Array<SpacedStack> stacks_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::TextLabel> ellipsis_;
    SharedPtr<ui::TextLabel> heading_;
    SharedPtr<ui::TextLabel> path_;
    SharedPtr<ui::Button> reset_;
    SharedPtr<ui::CheckBox> sequenceCheck_;
    // 칸 번호 순서다(options_->rows와 같다).
    Array<SharedPtr<ui::TextComboBox>> combos_;
    // 칸 번호 순서다(안내가 없는 칸은 null).
    Array<SharedPtr<ui::TextLabel>> notes_;
    SharedPtr<ui::HeaderRow> header_;
    Array<SharedPtr<AssetImportSourceRow>> sourceRows_;
    Delegate<void(bool)> onChanged_;
};

} // namespace rocks::editor
