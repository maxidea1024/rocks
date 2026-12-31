#pragma once

#include "FontFacePreviewRows.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <TextLayout/TextBackend.h>
#include <UiCore/UiAssetKey.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class EditableTextBox;
class FontText;
class Grid;
class MenuAnchor;
class NumericEntryBox;
class TextComboBox;
class TextLabel;
class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class EditDocument;
class EditedFontFiles;
class EditedFontSource;
struct EditedFontFile;

// 미리보기의 재료다. 포인터는 모두 Release까지 산다. text만 null일 수 있다(셸 밖 — 안내 글을
// 보인다).
struct FontFacePreviewPanelArgs {
    EditDocument* document = nullptr;
    ObjectHandle face{};
    AssetId asset{};
    const EditorPackageSet* packages = nullptr;
    ui::FontText* text = nullptr;
    EditedFontSource* source = nullptr;
    EditedFontFiles* files = nullptr;
};

// 미리보기 글자 크기의 범위와 처음 값이다(UE FFontFaceEditor와 같다).
inline constexpr int32 MinFontFacePreviewSize = 4;
inline constexpr int32 MaxFontFacePreviewSize = 256;
inline constexpr int32 InitialFontFacePreviewSize = 24;

// FontFace 창의 Preview 탭이다(Docs/Design/Font 17.8절 — UE FFontFaceEditor의 미리보기). 저장하지
// 않은 face로 글을 그린다. 거리장을 켠 face는 비트맵과 거리장 방식·해상도마다 한 줄이라 품질을
// 견줄 수 있고, 아니면 한 줄이다. 그릴 수 없는 face면 줄 대신 그 까닭을 보인다.
//
// 문서가 바뀌면 표시만 하고, 다음 프레임의 갱신에서 글꼴과 줄을 다시 맞춘다. 화면에 없는 동안에는
// 아무것도 하지 않는다.
//
// 사용 예:
//   auto panel = SharedPtr<FontFacePreviewPanel>::TryMake(allocator, allocator, shaper, args);
//   if (auto ready = panel.Value()->Initialize(); !ready) { return ready; }
//   ...
//   panel.Value()->Release();                // 문서를 닫기 전
//
// 수명: 요소는 창이 더 쥘 수 있다(Release 뒤에는 아무 재료도 쓰지 않는다). 스레드: UI 스레드 전용.
class FontFacePreviewPanel final : public ui::StackPanel, private DocumentListener {
    ROCKS_UI_ELEMENT(FontFacePreviewPanel, StackPanel)

public:
    FontFacePreviewPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                         const FontFacePreviewPanelArgs& args) noexcept;
    ~FontFacePreviewPanel() noexcept override;

    // 요소를 만들고 문서를 듣기 시작한다. 오류: 두 번 AlreadyExists, 빠진 재료 InvalidArgument,
    // 요소와 글꼴 소스의 오류. 실패해도 Release를 부른다.
    Result<void> Initialize() noexcept;
    // 글자와 글꼴을 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

    // 지금 문서로 줄을 다시 맞춘다. 갱신 프레임이 부른다. 시험은 직접 부른다.
    void Refresh() noexcept;

    // 미리보기 글을 바꾼다(글 칸이 부른다).
    void SetPreviewText(StringView value) noexcept;
    // 글자 크기를 바꾼다. 범위로 자른다.
    void SetPreviewSize(int32 size) noexcept;
    // 줄을 고르거나 뺀다(눈 단추의 메뉴).
    void ToggleRow(FontFacePreviewRow row) noexcept;
    // 파일의 하위 face를 고른다. 없는 번호면 가장 가까운 것이다.
    void SelectSubFace(int32 index) noexcept;

    int32 PreviewSize() const noexcept {
        return size_;
    }

    int32 SubFace() const noexcept {
        return subFace_;
    }

    // 고른 줄과 지금 보이는 줄의 묶음이다. 그릴 수 없으면 보이는 줄은 0이다.
    uint32 ChosenRows() const noexcept {
        return chosen_;
    }

    uint32 ShownRows() const noexcept {
        return shown_;
    }

    // 줄을 고를 수 있는가다(눈 단추).
    bool CanChooseRows() const noexcept {
        return comparesModes_;
    }

    // face는 거리장을 켰는데 프로젝트가 꺼서 한 줄만 보인다.
    bool ShowsProjectNote() const noexcept {
        return showsNote_;
    }

    // 그릴 수 없는 까닭이다(그릴 수 있으면 빈 글).
    const Text& Problem() const noexcept {
        return problem_;
    }

    // 줄의 글꼴 키와 글자다(시험·self-test — 보인 적 없는 줄은 null).
    ui::UiAssetKey RowFont(FontFacePreviewRow row) const noexcept {
        return rows_[static_cast<usize>(row)].font;
    }

    const ui::TextLabel* RowSample(FontFacePreviewRow row) const noexcept {
        return rows_[static_cast<usize>(row)].sample.Get();
    }

    const ui::TextLabel* RowName(FontFacePreviewRow row) const noexcept {
        return rows_[static_cast<usize>(row)].name.Get();
    }

    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    struct Row {
        ui::UiAssetKey font{};
        SharedPtr<ui::TextLabel> name{};
        SharedPtr<ui::TextLabel> sample{};
    };

    // 지금 face에서 읽은 것이다.
    struct Subject {
        SharedPtr<const EditedFontFile> file{};
        text::FontFaceDesc desc{};
        FontFacePreviewConditions conditions{};
    };

    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;

    Result<void> BuildSamples() noexcept;
    Result<void> BuildControls() noexcept;
    Result<void> BuildRowsButton() noexcept;
    Result<SharedPtr<ui::Element>> MakeRowsMenu() noexcept;
    // 다음 프레임에 갱신한다. 화면에 붙지 않았으면 배치될 때 한다.
    void RequestRefresh() noexcept;
    void StartRefresh() noexcept;

    // face를 읽는다. 그릴 수 없으면 거짓이고 problem에 까닭을 둔다.
    bool ReadSubject(Subject& out, Text& problem) noexcept;
    void ShowSubject(const Subject& subject) noexcept;
    void ShowProblem(Text&& problem) noexcept;
    Result<void> UpdateFaces(const EditedFontFile& file) noexcept;
    Result<void> UpdateRow(FontFacePreviewRow row, const text::FontFaceDesc& desc,
                           bool showsName) noexcept;
    Result<void> BindSample(Row& row) noexcept;
    void RebindSamples() noexcept;
    // 같은 오류가 이어지면 한 번만 남긴다.
    void Report(ErrorCode error) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    FontFacePreviewPanelArgs args_;
    // 고치는 글꼴로 글자를 만드는 셰이퍼다(셸 밖이면 null).
    SharedPtr<ui::TextShaper> sampleShaper_{};
    SharedPtr<ui::Grid> grid_{};
    SharedPtr<ui::TextLabel> message_{};
    SharedPtr<ui::EditableTextBox> textBox_{};
    SharedPtr<ui::NumericEntryBox> sizeBox_{};
    SharedPtr<ui::TextComboBox> faceBox_{};
    SharedPtr<ui::MenuAnchor> rowsButton_{};
    SharedPtr<ui::UiTimer> timer_{};
    // 글꼴 자료를 쥐어, 갱신마다 파일을 다시 읽지 않게 한다.
    SharedPtr<const EditedFontFile> file_{};
    Row rows_[FontFacePreviewRowCount];
    String sampleText_;
    Text problem_{};
    int32 size_ = InitialFontFacePreviewSize;
    int32 subFace_ = 0;
    uint32 chosen_ = InitialFontFacePreviewRows;
    uint32 shown_ = 0;
    ErrorCode reported_ = ErrorCode::None;
    bool comparesModes_ = false;
    bool showsNote_ = false;
    bool dirty_ = true;
    bool listening_ = false;
    bool attached_ = false;
    bool initialized_ = false;
    bool released_ = false;
};

} // namespace rocks::editor
