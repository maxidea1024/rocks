#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontFaceDetailsLayout.h"

#include "EditedFontFiles.h"
#include "EditorFontLog.h"
#include "FontFaceEditorWindow.h"
#include "FontFaceSource.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Inspector/InspectorValueIconButton.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Docs/Design/Font 17.11절.
namespace rocks::editor {

namespace {

namespace font_face_details_layout_file {

constexpr StringView FontFaceCategory = "Font Face";
constexpr TextLiteral SourceFileText = Loc("FontFaceEditor.Details.SourceFile", "Source File");
constexpr TextLiteral NoSourceText = Loc("FontFaceEditor.Details.NoSource", "None");
constexpr TextLiteral NoSourceToolTipText =
    Loc("FontFaceEditor.Details.NoSourceToolTip", "This font face has no font file.");
constexpr TextLiteral UnknownSourceText = Loc("FontFaceEditor.Details.UnknownSource", "Unknown");
constexpr TextLiteral UnknownSourceToolTipText =
    Loc("FontFaceEditor.Details.UnknownSourceToolTip",
        "The font data is in this asset, but the file it came from was not recorded.");
constexpr TextLiteral MissingSourceToolTipText =
    Loc("FontFaceEditor.Details.MissingSourceToolTip", "{Path} (not found)");
constexpr TextLiteral BrowseToolTipText =
    Loc("FontFaceEditor.Details.BrowseToolTip", "Choose a font file to import into this asset.");
constexpr TextLiteral ExportToolTipText =
    Loc("FontFaceEditor.Details.ExportToolTip", "Export the font file in this asset to disk.");
constexpr TextLiteral FacesText = Loc("FontFaceEditor.Details.Faces", "Faces");
constexpr TextLiteral FaceNameText = Loc("FontFaceEditor.Details.FaceName", "Face {Index}");
constexpr TextLiteral FaceValueText =
    Loc("FontFaceEditor.Details.FaceValue",
        "{Family} {Style} ({Count, plural, one {# glyph} other {# glyphs}})");
constexpr TextLiteral BitmapOnlyText =
    Loc("FontFaceEditor.Details.BitmapOnly",
        "This font has only bitmap glyphs, so it cannot be drawn from distance fields.");

constexpr ui::VectorImageKey BrowseIcon = ui::VectorImageKey::FromPath("Common/FolderOpen");
constexpr ui::VectorImageKey ExportIcon =
    ui::VectorImageKey::FromPath("TextureGraphEditor/ExportTextures");

// 거리장을 만들 수 있는 face가 하나라도 있는지다.
bool HasScalableFace(const EditedFontFile& file) noexcept {
    for (const text::FontFaceInfo& face : file.faces) {
        if (face.scalable) {
            return true;
        }
    }

    return false;
}

} // namespace font_face_details_layout_file

} // namespace

using namespace font_face_details_layout_file;

FontFaceDetailsLayout::FontFaceDetailsLayout(Allocator& allocator) noexcept
    : allocator_(allocator), record_(allocator) {
}

void FontFaceDetailsLayout::Detach() noexcept {
    args_ = {};
    refresh_ = {};
}

InspectorInstanceLayout FontFaceDetailsLayout::MakeLayout() noexcept {
    return {.type = ObjectTypeIdOf<FontFace>(),
            .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                this, &FontFaceDetailsLayout::Customize)};
}

void FontFaceDetailsLayout::OnDocumentChanged() const noexcept {
    if (args_.document == nullptr) {
        return;
    }

    const auto source = ReadFontFaceSource(*args_.document, args_.face);
    const EditorPackageInfo* const info = args_.packages->Find(args_.asset);
    if (!source || !source.Value().SameContent(source_) ||
        (info != nullptr && !(info->importRecord == record_))) {
        refresh_.Request();
    }
}

void FontFaceDetailsLayout::ReadSourceTexts() noexcept {
    String file(allocator_);
    bool exists = false;
    const AssetWindowReimport* const reimport =
        args_.window != nullptr ? args_.window->Reimport() : nullptr;
    const auto read = reimport != nullptr ? reimport->SourceFile(file, exists)
                                          : Result<void>::Failure(ErrorCode::NotReady);
    if (!read || file.IsEmpty()) {
        const bool isEmpty = source_.IsEmpty();
        sourceText_ = Text(isEmpty ? NoSourceText : UnknownSourceText);
        sourceToolTip_ = Text(isEmpty ? NoSourceToolTipText : UnknownSourceToolTipText);
        return;
    }

    const auto name = Path::FileName(file.View());
    sourceText_ = Text::FromValue(name ? name.Value() : file.View());
    sourceToolTip_ =
        exists ? Text::FromValue(file.View())
               : Text::Format(MissingSourceToolTipText, {{"Path", Text::FromValue(file.View())}});
}

Result<void> FontFaceDetailsLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    rowUi_ = layout.RowUi();
    refresh_ = layout.RefreshRequest();
    faceRows_ = 0;
    if (args_.document == nullptr) {
        return Result<void>::Success();
    }

    const auto source = ReadFontFaceSource(*args_.document, args_.face);
    source_ = source ? source.Value() : BulkDataRef{};
    record_.Clear();
    if (const EditorPackageInfo* info = args_.packages->Find(args_.asset)) {
        if (auto kept = record_.TryAppend(info->importRecord.View()); !kept) {
            return kept;
        }
    }

    ReadSourceTexts();
    Result<void> ready =
        layout.EditCategory(FontFaceCategory, InspectorCategoryPriority::Important);
    if (ready) {
        ready = AddSourceRow(layout);
    }

    // face의 수는 목록이 보인다.
    if (ready) {
        ready = layout.HideField("subFaceCount");
    }

    if (!ready || source_.IsEmpty()) {
        return ready;
    }

    // 읽지 못한 까닭은 미리보기가 보인다.
    const auto file = args_.files->Open(*args_.packages, args_.asset, source_);
    return file ? AddFaceRows(layout, *file.Value()) : Result<void>::Success();
}

Result<void> FontFaceDetailsLayout::AddSourceRow(InspectorLayoutBuilder& layout) noexcept {
    InspectorCustomRow row;
    row.tag = "SourceFile";
    row.name = Text(SourceFileText);
    row.filterText = Text(SourceFileText);
    row.makeValue = InspectorRowFactory::CreateRaw(this, &FontFaceDetailsLayout::MakeSourceValue);
    return layout.AddCustomRow(FontFaceCategory, Move(row));
}

Result<void> FontFaceDetailsLayout::AddFaceRows(InspectorLayoutBuilder& layout,
                                                const EditedFontFile& file) noexcept {
    Array<InspectorCustomRow> rows(allocator_);
    Array<String> tags(allocator_);
    if (auto reserved = tags.TryReserve(file.faces.Size()); !reserved) {
        return reserved;
    }

    const FontFaceDetailsLayout* self = this;
    for (usize index = 0; index < file.faces.Size(); ++index) {
        const text::FontFaceInfo& face = file.faces[index];
        auto tag = TryFormat(allocator_, "Face{}", index);
        if (!tag) {
            return Result<void>::Failure(tag.Error());
        }

        if (auto kept = tags.TryPushBack(Move(tag.Value())); !kept) {
            return kept;
        }

        InspectorCustomRow row;
        row.tag = tags[index].View();
        row.name =
            Text::Format(FaceNameText, {{"Index", Text::Integer(static_cast<uint32>(index))}});
        row.filterText = Text(FacesText);
        Text value = Text::Format(FaceValueText, {{"Family", Text::FromValue(face.family.View())},
                                                  {"Style", Text::FromValue(face.style.View())},
                                                  {"Count", Text::Integer(face.glyphCount)}});
        row.makeValue = InspectorRowFactory::CreateLambda(
            [self,
             value = Move(value)](Allocator& allocator) noexcept -> Result<SharedPtr<ui::Element>> {
                using Made = Result<SharedPtr<ui::Element>>;
                auto label = ui::MakePlainLabel(allocator, self->rowUi_.shaper, value,
                                                self->rowUi_.fontSize);
                if (!label) {
                    return Made::Failure(label.Error());
                }

                auto ready = ui::EnableEllipsis(*label.Value(), allocator, self->rowUi_.shaper,
                                                self->rowUi_.fontSize);
                return ready ? Made::Success(SharedPtr<ui::Element>(label.Value()))
                             : Made::Failure(ready.Error());
            });
        if (auto added = rows.TryPushBack(Move(row)); !added) {
            return added;
        }
    }

    InspectorCustomGroup group;
    group.tag = "Faces";
    group.name = Text(FacesText);
    group.filterText = Text(FacesText);
    group.rows = rows.View();
    if (auto added = layout.AddCustomGroup(FontFaceCategory, Move(group)); !added) {
        return added;
    }

    faceRows_ = file.faces.Size();
    if (HasScalableFace(file)) {
        return Result<void>::Success();
    }

    InspectorFieldEdit edit;
    edit.nameWarning = Text(BitmapOnlyText);
    return layout.EditField("distanceField.enabled", Move(edit));
}

Result<SharedPtr<ui::Element>>
FontFaceDetailsLayout::MakeSourceValue(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    const WeakPtr<FontFaceEditorWindow> window =
        args_.window != nullptr ? args_.window->WeakFromThis() : WeakPtr<FontFaceEditorWindow>{};
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, sourceText_, rowUi_.fontSize);
    auto browse = MakeValueIconButton(allocator, rowUi_.shaper, BrowseIcon, Text(BrowseToolTipText),
                                      Delegate<void()>::CreateLambda([window]() noexcept {
                                          if (const auto live = window.Lock()) {
                                              live->RequestReimport(AssetReimportMode::NewFile);
                                          }
                                      }));
    auto save = MakeValueIconButton(allocator, rowUi_.shaper, ExportIcon, Text(ExportToolTipText),
                                    Delegate<void()>::CreateLambda([window]() noexcept {
                                        if (const auto live = window.Lock()) {
                                            live->RequestExport();
                                        }
                                    }));
    if (!row || !label || !browse || !save) {
        return Made::Failure(!row      ? row.Error()
                             : !label  ? label.Error()
                             : !browse ? browse.Error()
                                       : save.Error());
    }

    // 도는 중의 재임포트는 곧 끝난다. 그동안 꺼진 채로 지으면 다시 켤 계기가 없다.
    const AssetWindowReimport* const reimport =
        args_.window != nullptr ? args_.window->Reimport() : nullptr;
    browse.Value()->SetEnabled(reimport != nullptr &&
                               (reimport->CanReimport() || reimport->IsBusy()));
    save.Value()->SetEnabled(!source_.IsEmpty());

    // 줄여 보일 때도 도움말은 이름이 아니라 전체 경로다.
    Result<void> ready =
        ui::EnableEllipsis(*label.Value(), allocator, rowUi_.shaper, rowUi_.fontSize);
    if (ready) {
        ready = label.Value()->SetFullTextToolTip(false);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*label.Value(), allocator, rowUi_.shaper, sourceToolTip_);
    }

    if (ready) {
        ready = row.Value()->SetSpacing(ui::DefaultStyleMetrics().spacing.xxSmall);
    }

    const ui::StackSlot centered{.alignment = ui::StackAlignment::Center};
    if (ready) {
        ready = row.Value()->TryAddSlot(
            SharedPtr<ui::Element>(label.Value()),
            {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(SharedPtr<ui::Element>(browse.Value()), centered);
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(SharedPtr<ui::Element>(save.Value()), centered);
    }

    return ready ? Made::Success(SharedPtr<ui::Element>(row.Value()))
                 : Made::Failure(ready.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
