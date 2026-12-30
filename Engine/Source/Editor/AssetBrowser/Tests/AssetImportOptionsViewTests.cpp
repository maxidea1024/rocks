#include "../Private/Views/AssetImportOptionsView.h"
#include "../Private/Views/AssetImportSourceRow.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 임포트 창 내용 시험이다(Docs/Design/RocksStrata 23.10절 9): 처음 값, 고르기, Reset to Default,
// 확인란의 경로와 머리 줄, 고른 데이터가 없으면 Import 꺼짐, 정보 표, 놓은 뒤에는 고르지 않음.
using namespace rocks;
using namespace rocks::editor;

namespace {

// 글자(코드 포인트) 하나를 폭 7인 cluster 하나로 놓는 시험 셰이퍼다(모양은 보지 않는다).
class ImportOptionsTestShaper final : public ui::TextShaper {
public:
    explicit ImportOptionsTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        SourceTextContextProvider source;
        auto shown = ResolveText(text, source.Acquire());
        return shown ? ShapePlain(label, shown.Value().value.View(), size)
                     : Result<void>::Failure(shown.Error());
    }

    Result<void> ShapeRuns(Allocator&, ui::TextLabel& label, StringView plain,
                           Span<const ui::TextShapeRun> runs,
                           const ui::ParagraphShapeOptions&) noexcept override {
        return ShapePlain(label, plain, runs.IsEmpty() ? ui::SmallFontSize : runs[0].font.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView plain, float size) noexcept {
        Array<text::TextCluster> clusters(allocator_);
        for (usize i = 0; i < plain.ByteCount(); ++i) {
            // 다음 byte가 같은 글자의 이어지는 byte면 아직 끝이 아니다(말줄임표는 3 byte다).
            if (i + 1 < plain.ByteCount() &&
                (static_cast<uint8>(plain.Data()[i + 1]) & 0xc0) == 0x80) {
                continue;
            }

            if (auto added = clusters.TryPushBack({.byteEnd = i + 1, .advance = 7.0f}); !added) {
                return added;
            }
        }

        return label.SetShapedText(plain, clusters.View(), {}, size + 4, false);
    }

    Allocator& allocator_;
};

constexpr usize FormatRow = 0;
constexpr usize SourceRow = 1;
constexpr usize DensityChoice = 1;

bool AddChoices(AssetImportOptionPreview& preview,
                std::initializer_list<StringView> values) noexcept {
    Allocator& allocator = preview.rows.GetAllocator();
    AssetImportChoiceList list(allocator);
    for (const StringView value : values) {
        AssetImportChoice choice(allocator);
        choice.label = Text::FromValue(value.IsEmpty() ? StringView("<None>") : value);
        if (!choice.value.TryAssign(value) || !list.choices.TryPushBack(Move(choice))) {
            return false;
        }
    }

    return preview.choiceLists.TryPushBack(Move(list)).IsOk();
}

// 묶음 하나(이름 없는 형식 칸과 데이터 칸)와 행 둘의 표다.
struct OptionsViewScene {
    OptionsViewScene() noexcept : preview(allocator) {
        AssetImportOptionGroup group;
        group.title = Text::FromValue("Attributes A");
        group.rowCount = 2;
        ready = AddChoices(preview, {"Float32", "Unorm8"}) &&
                AddChoices(preview, {"", "density", "heat"}) &&
                preview.AddRow("a.format", {}, 0, 1, false) &&
                preview.AddRow("a.x", Text::FromValue("R"), 1, DensityChoice, true) &&
                preview.groups.TryPushBack(Move(group));
        for (const StringView column : {StringView("Index"), StringView("Name")}) {
            ready = ready && preview.table.columns.TryPushBack(Text::FromValue(column));
        }

        for (const StringView cell :
             {StringView("0."), StringView("density"), StringView("1."), StringView("heat")}) {
            ready = ready && preview.table.cells.TryPushBack(Text::FromValue(cell));
        }

        auto shaper = SharedPtr<ImportOptionsTestShaper>::TryMake(allocator, allocator);
        ready = ready && shaper && preview.IsValid();
        if (!ready) {
            return;
        }

        auto made = SharedPtr<AssetImportOptionsView>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()));
        ready = static_cast<bool>(made);
        if (made) {
            view = made.Value();
        }
    }

    AssetBrowserImportOptionsQuestion Question(bool canSequence) noexcept {
        AssetBrowserImportOptionsQuestion question;
        question.options = &preview;
        question.singlePath = "/Game/Smoke_1";
        question.sequencePath = canSequence ? StringView("/Game/Smoke") : StringView();
        question.singleHeading = Text::FromValue("Import static");
        question.sequenceHeading = Text::FromValue("Import animation");
        question.fileCount = 3;
        question.canSequence = canSequence;
        question.sequence = canSequence;
        return question;
    }

    SystemAllocator allocator;
    AssetImportOptionPreview preview;
    SharedPtr<AssetImportOptionsView> view;
    bool ready = false;
};

} // namespace

TEST(AssetImportOptionsView_ShowsAndChanges) {
    OptionsViewScene scene;
    REQUIRE(scene.ready);
    AssetImportOptionsView& view = *scene.view;
    REQUIRE(view.Initialize(scene.Question(true)));
    CHECK(view.Initialize(scene.Question(true)).Error() == ErrorCode::AlreadyExists);
    uint32 changes = 0;
    bool canImport = true;
    view.SetOnChanged(Delegate<void(bool)>::CreateLambda([&changes, &canImport](bool can) noexcept {
        ++changes;
        canImport = can;
    }));

    CHECK(view.HeadingShown() == "Import animation" && view.PathShown() == "/Game/Smoke" &&
          view.IsSequence() && view.CanImport());
    REQUIRE(view.SequenceCheck() != nullptr);
    CHECK(view.SequenceCheck()->GetState() == ui::CheckState::Checked);
    REQUIRE(view.ComboAt(FormatRow) != nullptr && view.ComboAt(SourceRow) != nullptr &&
            view.ComboAt(2) == nullptr);
    CHECK(view.ComboAt(FormatRow)->SelectedText() == "Unorm8" &&
          view.ComboAt(SourceRow)->SelectedText() == "density");
    REQUIRE(view.SourceRowCount() == 2);
    CHECK(view.SourceRowAt(1)->CellShown(0) == "1." && view.SourceRowAt(1)->CellShown(1) == "heat");

    // 데이터 칸이 모두 비면 가져올 수 없다. 형식 칸은 상관없다.
    REQUIRE(view.Choose(SourceRow, 0));
    CHECK(scene.preview.rows[SourceRow].selected == 0 && changes == 1 && !canImport &&
          !view.CanImport());
    REQUIRE(view.Choose(FormatRow, 0));
    CHECK(scene.preview.rows[FormatRow].selected == 0 && !canImport);
    CHECK(view.Choose(SourceRow, 3).Error() == ErrorCode::InvalidArgument &&
          view.Choose(2, 0).Error() == ErrorCode::InvalidArgument);

    REQUIRE(view.SetSequence(false));
    CHECK(!view.IsSequence() && view.HeadingShown() == "Import static" &&
          view.PathShown() == "/Game/Smoke_1" &&
          view.SequenceCheck()->GetState() == ui::CheckState::Unchecked);

    REQUIRE(view.ResetToDefault());
    CHECK(view.IsSequence() && view.PathShown() == "/Game/Smoke" && canImport &&
          view.SequenceCheck()->GetState() == ui::CheckState::Checked);
    CHECK(scene.preview.rows[FormatRow].selected == 1 &&
          scene.preview.rows[SourceRow].selected == DensityChoice &&
          view.ComboAt(SourceRow)->SelectedText() == "density");

    // 놓은 뒤에는 고른 것이 바뀌지 않고 알리지 않는다.
    const uint32 seen = changes;
    view.Detach();
    (void)view.Choose(SourceRow, 0);
    CHECK(scene.preview.rows[SourceRow].selected == DensityChoice && changes == seen &&
          view.ResetToDefault().Error() == ErrorCode::NotReady && !view.CanImport());
}

// 짝 임포터가 없으면 확인란이 없다. 긴 경로는 창 폭을 넓히지 않는다.
TEST(AssetImportOptionsView_WithoutSequence) {
    OptionsViewScene scene;
    REQUIRE(scene.ready);
    AssetImportOptionsView& view = *scene.view;
    CHECK(view.Initialize({}).Error() == ErrorCode::InvalidArgument);
    AssetBrowserImportOptionsQuestion question = scene.Question(false);
    question.singlePath =
        "/Game/Effects/Volumes/Smoke/Explosion/Large/Variation/Smoke_Explosion_Large_Variation_A";
    REQUIRE(view.Initialize(question));
    CHECK(view.SequenceCheck() == nullptr && !view.IsSequence() &&
          view.SetSequence(true).Error() == ErrorCode::InvalidArgument);
    CHECK(view.HeadingShown() == "Import static" && view.PathShown() == question.singlePath);
    CHECK(view.ComputeDesiredSize(1).x == ImportOptionsWidth);
}

// 안내가 있는 칸만 콤보 아래에 안내가 있고, 긴 안내는 창 폭을 넓히지 않고 아래로 늘어난다.
TEST(AssetImportOptionsView_Notes) {
    OptionsViewScene plain;
    OptionsViewScene noted;
    REQUIRE(plain.ready && noted.ready);
    constexpr StringView Note =
        "Only new font faces get a Font asset. Overwriting keeps the Font assets that already use "
        "the face, so nothing else changes.";
    noted.preview.rows[SourceRow].note = Text::FromValue(Note);
    REQUIRE(plain.view->Initialize(plain.Question(false)) &&
            noted.view->Initialize(noted.Question(false)));
    CHECK(noted.view->NoteShown(SourceRow) == Note && noted.view->NoteShown(FormatRow).IsEmpty() &&
          noted.view->NoteShown(2).IsEmpty() && plain.view->NoteShown(SourceRow).IsEmpty());
    // 높이는 자식을 잰 뒤에 정해진다.
    REQUIRE(plain.view->Prepass(1) && noted.view->Prepass(1));
    const Vec2 before = plain.view->ComputeDesiredSize(1);
    const Vec2 after = noted.view->ComputeDesiredSize(1);
    CHECK(after.x == ImportOptionsWidth && after.y > before.y);
}
