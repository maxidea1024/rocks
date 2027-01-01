#pragma once

#include "ColorPickerPopup.h"
#include "CompositeFontView.h"
#include "FontEditorPreferences.h"
#include "FrameUpdate.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <UiCore/UiAssetKey.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class CheckBox;
class EditableTextBox;
class FontText;
class Grid;
class NumericEntryBox;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditDocument;
class EditedFontFiles;
class EditedFontSource;
class FontMetricLabel;
class FontPageTextures;
class FontPreviewSurface;
class PrebakedTextSample;
struct EditedFontFile;

// 미리보기의 재료다. 포인터는 모두 Release까지 산다. text만 null일 수 있다(셸 밖 — 안내 글을
// 보인다).
struct FontPreviewPanelArgs {
    EditDocument* document = nullptr;
    // 문서의 Font 객체다.
    ObjectHandle font{};
    EditorPackageSet* packages = nullptr;
    ui::FontText* text = nullptr;
    EditedFontSource* source = nullptr;
    EditedFontFiles* files = nullptr;
    // 올려 둔 페이지 텍스처다(Prebaked). 렌더러가 없으면 null이고 안내 글을 보인다.
    FontPageTextures* pages = nullptr;
    // 문서의 글꼴이 Prebaked인지다. 열려 있는 동안 종류가 바뀌면 창이 내용을 다시 만든다.
    bool isPrebaked = false;
    // 배경색과 글자색이 있는 사용자 설정이다. 모든 Font 창이 함께 쓴다.
    FontEditorPreferences* preferences = nullptr;
};

// 글자 크기에 곱하는 배율의 범위다(UE FFontEditor와 같다).
inline constexpr float MinFontPreviewScale = 1.0f;
inline constexpr float MaxFontPreviewScale = 10.0f;

// Font 창의 Preview 탭이다(Docs/Design/Font 17.8절 — UE FFontEditor의 Font Preview). 기본
// typeface의 entry마다 한 줄로 같은 글을 그린다. 저장하지 않은 편집도 보인다. 줄은 그 entry의 face
// 하나로만 그리므로 그 face에 없는 글자는 빠진 글자로 보인다. 그릴 수 없는 줄은 까닭을 보인다.
// Prebaked 글꼴이면 구운 페이지로 한 줄을 그린다.
//
// 문서나 글꼴이 쓰는 FontFace가 바뀌면 부르는 쪽이 Invalidate를 부른다. 다음 프레임에 맞춘다.
//
// 사용 예:
//   auto panel = SharedPtr<FontPreviewPanel>::TryMake(allocator, allocator, shaper);
//   if (auto ready = panel.Value()->Initialize(Move(args)); !ready) { return ready; }
//   ...
//   panel.Value()->Invalidate();
//   panel.Value()->Release();                // 문서를 닫기 전
//
// 수명: 요소는 창이 더 쥘 수 있다(Release 뒤에는 아무 재료도 쓰지 않는다). 스레드: UI 스레드 전용.
class FontPreviewPanel final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(FontPreviewPanel, ui::StackPanel)

public:
    FontPreviewPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~FontPreviewPanel() noexcept override;

    // 요소를 만든다. 오류: 두 번 AlreadyExists, 빠진 재료 InvalidArgument, 요소와 글꼴 소스의 오류.
    // 실패해도 Release를 부른다.
    Result<void> Initialize(FontPreviewPanelArgs&& args) noexcept;
    // 글자와 글꼴을 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

    // 다음 프레임에 다시 맞춘다.
    void Invalidate() noexcept;
    // 지금 다시 맞춘다. 갱신 프레임이 부른다. 시험은 직접 부른다.
    void Refresh() noexcept;

    // 미리보기 글을 바꾼다(글 칸이 부른다).
    void SetPreviewText(StringView value) noexcept;
    // 배율을 바꾼다. 범위로 자른다.
    void SetPreviewScale(float scale) noexcept;
    void SetDrawsMetrics(bool draws) noexcept;
    // 색 고르기 팝업을 미리보기 위에 연다. 다음 갱신에 열므로 이제 막 보인 탭에서도 된다. 고른 색은
    // 바로 설정에 저장된다.
    void OpenColorPicker(FontPreviewColor which) noexcept;

    float PreviewScale() const noexcept {
        return scale_;
    }

    bool DrawsMetrics() const noexcept {
        return drawsMetrics_;
    }

    // 지금 보이는 줄의 수다.
    usize RowCount() const noexcept {
        return shownRows_;
    }

    // 줄의 이름, 글자, 그릴 수 없는 까닭이다(시험·self-test). 까닭이 비면 글자를 그린다.
    const ui::TextLabel* RowName(usize row) const noexcept {
        return rows_[row].name.Get();
    }

    const FontMetricLabel* RowSample(usize row) const noexcept {
        return rows_[row].sample.Get();
    }

    const Text& RowProblem(usize row) const noexcept {
        return rows_[row].problem;
    }

    // 구운 페이지로 그리는 줄이다. On Demand면 null이다(시험·self-test).
    const PrebakedTextSample* PrebakedSample() const noexcept {
        return prebaked_.Get();
    }

    // 줄이 하나도 없는 까닭이다(줄이 있으면 빈 글).
    const Text& Problem() const noexcept {
        return problem_;
    }

    // 배경과 색 설명, 조작 칸이다(시험).
    const FontPreviewSurface* Surface() const noexcept {
        return surface_.Get();
    }

    const ui::Element* MetricKey() const noexcept {
        return key_.Get();
    }

    const ColorPickerPopup& ColorPopup() const noexcept {
        return colorPopup_;
    }

    ui::EditableTextBox* TextBox() const noexcept {
        return textBox_.Get();
    }

    ui::NumericEntryBox* ScaleBox() const noexcept {
        return scaleBox_.Get();
    }

    ui::CheckBox* MetricsBox() const noexcept {
        return metricsBox_.Get();
    }

    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 한 줄이다. 글자와 까닭은 같은 칸에 있고 하나만 보인다.
    struct Row {
        ui::UiAssetKey font{};
        SharedPtr<ui::TextLabel> name{};
        SharedPtr<FontMetricLabel> sample{};
        SharedPtr<ui::TextLabel> reason{};
        // 글꼴 자료를 쥐어, 갱신마다 파일을 다시 읽지 않게 한다.
        SharedPtr<const EditedFontFile> file{};
        Text problem{};
    };

    Result<void> BuildSamples() noexcept;
    Result<void> BuildPrebakedSample() noexcept;
    Result<void> BuildControls() noexcept;
    Result<void> AddRow() noexcept;
    void RemoveLastRow() noexcept;

    Result<void> RefreshRows() noexcept;
    Result<void> RefreshPrebaked() noexcept;
    // 문자 표로 놓은 글을 그린다. 그릴 수 없으면 까닭을 problem에 준다.
    Result<void> SyncPrebaked(Text& problem) noexcept;
    Result<void> SyncRows(const CompositeFontView& view) noexcept;
    Result<void> SyncRow(Row& row, const TypefaceEntryView& entry, bool useLineOverrides) noexcept;
    // 줄에 글자 대신 까닭을 보인다.
    Result<void> ShowRowProblem(Row& row, Text&& problem) noexcept;
    Result<void> BindSample(Row& row) noexcept;
    void RebindSamples() noexcept;
    // 줄 대신 까닭 하나를 보인다. 빈 글이면 숨긴다.
    Result<void> ShowProblem(Text&& problem) noexcept;
    void ShowColorPicker(FontPreviewColor which) noexcept;
    // 같은 오류가 이어지면 한 번만 남긴다.
    void Report(ErrorCode error) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    FrameUpdate update_;
    FontPreviewPanelArgs args_{};
    // 고치는 글꼴로 글자를 만드는 셰이퍼다(셸 밖이면 null).
    SharedPtr<ui::TextShaper> sampleShaper_{};
    SharedPtr<FontPreviewSurface> surface_{};
    SharedPtr<ui::Grid> grid_{};
    SharedPtr<ui::TextLabel> message_{};
    SharedPtr<ui::Element> key_{};
    SharedPtr<PrebakedTextSample> prebaked_{};
    ColorPickerPopup colorPopup_;
    // 다음 갱신에 고르기를 열 색이다.
    Optional<FontPreviewColor> wantedPicker_{};
    SharedPtr<ui::EditableTextBox> textBox_{};
    SharedPtr<ui::NumericEntryBox> scaleBox_{};
    SharedPtr<ui::CheckBox> metricsBox_{};
    Array<Row> rows_;
    usize shownRows_ = 0;
    String sampleText_;
    Text problem_{};
    // 배율을 곱하기 전의 크기다(Font의 defaultSize).
    float baseSize_ = 1.0f;
    float scale_ = MinFontPreviewScale;
    ErrorCode reported_ = ErrorCode::None;
    bool drawsMetrics_ = false;
    bool attached_ = false;
    bool initialized_ = false;
    bool released_ = false;
};

} // namespace rocks::editor
