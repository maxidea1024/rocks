#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CompositeFontPanel.h"

#include "EditedFontFiles.h"
#include "EditorFontLog.h"
#include "EntryFontFile.h"
#include "FontFamilySection.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Font/FontFaceIssue.h>
#include <Font/FontValidation.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Docs/Design/Font 17.5절.
namespace rocks::editor {

namespace {

namespace composite_font_panel_file {

constexpr TextLiteral AddFamilyText = Loc("FontEditor.AddFamily", "Add Sub-Font Family");
constexpr TextLiteral AddFamilyToolTipText =
    Loc("FontEditor.AddFamilyToolTip", "Add a sub-font family to this composite font");
constexpr TextLiteral DefaultStyleNoteText =
    Loc("FontEditor.DefaultStyleNote",
        "This font uses the default font of the engine. The fonts below are ignored.");

} // namespace composite_font_panel_file

} // namespace

using namespace composite_font_panel_file;

CompositeFontPanel::CompositeFontPanel(Allocator& allocator) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator),
      update_(*this, Delegate<void()>::CreateRaw(this, &CompositeFontPanel::Refresh)),
      blocks_(allocator), sections_(allocator), issues_(allocator) {
}

CompositeFontPanel::~CompositeFontPanel() noexcept {
    Release();
}

Result<void> CompositeFontPanel::Initialize(CompositeFontPanelArgs&& args) noexcept {
    if (context_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.document == nullptr || args.commands == nullptr || args.packages == nullptr ||
        args.files == nullptr || args.font.IsNull() || !args.ui.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> built = BuildContext(Move(args));
    if (built) {
        built = BuildContent();
    }

    return built ? SyncSections() : Move(built);
}

Result<void> CompositeFontPanel::BuildContext(CompositeFontPanelArgs&& args) noexcept {
    if (auto listed = blocks_.Build(); !listed) {
        return listed;
    }

    auto edits =
        UniquePtr<CompositeFontEdits>::TryMake(allocator_, allocator_,
                                               CompositeFontEditArgs{.document = args.document,
                                                                     .commands = args.commands,
                                                                     .packages = args.packages,
                                                                     .font = args.font});
    auto context = SharedPtr<CompositeFontPanelContext>::TryMake(allocator_, allocator_);
    if (!edits || !context) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    args_ = Move(args);
    edits_ = Move(edits.Value());
    context_ = Move(context.Value());
    context_->ui = args_.ui;
    context_->edits = edits_.Get();
    context_->names = args_.packages->Registry().Names();
    context_->blocks = &blocks_;
    context_->requestSync = Delegate<void()>::CreateRaw(this, &CompositeFontPanel::Invalidate);
    context_->renameEntry = Delegate<void(const FontFamilyRef&, uint32)>::CreateLambda(
        [this](const FontFamilyRef& family, uint32 entry) noexcept {
            rename_ = {.family = family, .entry = entry, .isWanted = true};
        });
    context_->chooseFile = Move(args_.chooseFile);
    context_->hasFaceErrors =
        Delegate<bool(ObjectHandle)>::CreateRaw(this, &CompositeFontPanel::HasFaceErrors);
    context_->openFace = Delegate<Result<SharedPtr<const EditedFontFile>>(ObjectHandle)>::CreateRaw(
        this, &CompositeFontPanel::OpenFace);
    return Result<void>::Success();
}

Result<void> CompositeFontPanel::BuildContent() noexcept {
    const SharedPtr<ui::TextShaper>& shaper = context_->ui.shaper;
    auto scroll =
        SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto families =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto note =
        ui::MakePlainLabel(allocator_, shaper, Text(DefaultStyleNoteText), context_->ui.fontSize);
    auto add = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper);
    if (!scroll || !column || !families || !note || !add) {
        return Result<void>::Failure(!note ? note.Error() : ErrorCode::OutOfMemory);
    }

    const ui::StyleSpacing spacing = ui::DefaultStyleMetrics().spacing;
    note.Value()->SetVisibility(ui::Visibility::Collapsed);
    Result<void> built = note.Value()->SetLayoutOptions(0.0f, text::TextAlignment::Left, true);
    if (built) {
        built = add.Value()->Initialize(
            {.text = Text(AddFamilyText),
             .icon = ui::icons::PlusCircle,
             .onClicked = Delegate<void()>::CreateRaw(this, &CompositeFontPanel::AddFamily),
             .fontSize = context_->ui.fontSize});
    }

    if (built) {
        built = ui::SetTextToolTip(*add.Value(), allocator_, shaper, Text(AddFamilyToolTipText));
    }

    if (built) {
        built = column.Value()->SetSpacing(spacing.medium);
    }

    if (built) {
        built = families.Value()->SetSpacing(spacing.medium);
    }

    if (built) {
        built = column.Value()->TryAddSlot(SharedPtr<ui::Element>(note.Value()), ui::Auto);
    }

    if (built) {
        built = column.Value()->TryAddSlot(SharedPtr<ui::Element>(families.Value()), ui::Auto);
    }

    if (built) {
        built = column.Value()->TryAddSlot(SharedPtr<ui::Element>(add.Value()),
                                           {.alignment = ui::StackAlignment::Start});
    }

    if (built) {
        built = scroll.Value()->TryAddChild(SharedPtr<ui::Element>(column.Value()));
    }

    if (built) {
        built = TryAddSlot(SharedPtr<ui::Element>(scroll.Value()), ui::Fill(1.0f));
    }

    if (built) {
        scroll_ = Move(scroll.Value());
        column_ = Move(column.Value());
        families_ = Move(families.Value());
        note_ = Move(note.Value());
        addFamily_ = Move(add.Value());
    }

    return built;
}

void CompositeFontPanel::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    update_.Stop();
    if (context_) {
        // 칸은 더 살 수 있으므로 재료를 먼저 비운다.
        context_->edits = nullptr;
        context_->names = nullptr;
        context_->blocks = nullptr;
        context_->requestSync = {};
        context_->renameEntry = {};
        context_->chooseFile = {};
        context_->hasFaceErrors = {};
        context_->openFace = {};
    }

    sections_.Clear();
    if (scroll_) {
        (void)RemoveChild(*scroll_);
    }

    if (edits_) {
        edits_->CancelScaling();
        edits_ = {};
    }

    args_ = {};
}

Result<void> CompositeFontPanel::Arrange(const ui::Geometry& geometry) noexcept {
    update_.OnArranged();
    return StackPanel::Arrange(geometry);
}

void CompositeFontPanel::Invalidate() noexcept {
    update_.Request();
}

void CompositeFontPanel::Refresh() noexcept {
    if (released_ || !scroll_) {
        return;
    }

    if (auto synced = SyncSections(); !synced) {
        Log::Warning(LogEditorFont, "The composite font panel could not be updated ({Error})",
                     ErrorCodeName(synced.Error()));
        return;
    }

    StartPendingRename();
}

Result<void> CompositeFontPanel::SyncSections() noexcept {
    const TransactionHistory& history = args_.document->History();
    if (auto read = ReadCompositeFont(history, args_.font, context_->view); !read) {
        return read;
    }

    issues_.Clear();
    if (auto checked = ValidateFont(history.Registry(), history.Access(), args_.font, issues_);
        !checked) {
        return checked;
    }

    const Array<FontFamilyView>& families = context_->view.families;
    note_->SetVisibility(context_->view.usesDefaultStyle ? ui::Visibility::Visible
                                                         : ui::Visibility::Collapsed);
    addFamily_->SetVisibility(edits_->CanEdit() ? ui::Visibility::Visible
                                                : ui::Visibility::Collapsed);

    // 앞에서부터 짝이 맞는 구역은 그대로 두고, 어긋난 자리부터 없어진 구역을 빼고 새 구역을 넣는다.
    for (usize index = 0; index < families.Size(); ++index) {
        const FontFamilyRef& wanted = families[index].ref;
        while (index < sections_.Size() && !sections_[index]->Family().IsSame(wanted)) {
            (void)families_->RemoveChild(*sections_[index]);
            (void)sections_.TryRemoveAt(index);
        }

        if (index == sections_.Size()) {
            auto section = SharedPtr<FontFamilySection>::TryMake(allocator_, allocator_, context_,
                                                                 wanted.kind);
            Result<void> added =
                section ? section.Value()->Initialize() : Result<void>::Failure(section.Error());
            if (added) {
                added = families_->TryAddSlot(SharedPtr<ui::Element>(section.Value()), ui::Auto);
            }

            if (added) {
                added = sections_.TryPushBack(section.Value());
                if (!added) {
                    (void)families_->RemoveChild(*section.Value());
                }
            }

            if (!added) {
                return added;
            }
        }

        if (auto synced = sections_[index]->Sync(families[index], issues_.View()); !synced) {
            return synced;
        }
    }

    while (sections_.Size() > families.Size()) {
        (void)families_->RemoveChild(*sections_[sections_.Size() - 1]);
        (void)sections_.TryRemoveAt(sections_.Size() - 1);
    }

    return Result<void>::Success();
}

void CompositeFontPanel::StartPendingRename() noexcept {
    if (!rename_.isWanted) {
        return;
    }

    const PendingRename wanted = rename_;
    rename_ = {};
    for (const SharedPtr<FontFamilySection>& section : sections_) {
        if (!section->Family().IsSame(wanted.family)) {
            continue;
        }

        if (wanted.isFamily) {
            scroll_->RequestScrollIntoView(SharedPtr<ui::Element>(section),
                                           ui::ScrollIntoViewAlignment::Nearest);
            section->BeginRenameFamily();
        } else {
            if (wanted.entry < section->EntryCount()) {
                scroll_->RequestScrollIntoView(section->EntryElement(wanted.entry),
                                               ui::ScrollIntoViewAlignment::Nearest);
            }

            section->BeginRenameEntry(wanted.entry);
        }

        return;
    }
}

void CompositeFontPanel::AddFamily() noexcept {
    if (released_ || !edits_->CanEdit()) {
        return;
    }

    const auto added = edits_->AddSubFamily();
    if (context_->Accept(added ? Result<void>::Success() : Result<void>::Failure(added.Error()))) {
        rename_ = {.family = {.kind = FontFamilyKind::Sub, .sub = added.Value()},
                   .isFamily = true,
                   .isWanted = true};
    }
}

Result<void> CompositeFontPanel::AssignFace(const TypefaceEntryRef& entry,
                                            ObjectHandle face) noexcept {
    if (released_ || !edits_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!edits_->CanEdit()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    Result<void> assigned = edits_->SetEntryFace(entry, face);
    (void)context_->Accept(assigned);
    return assigned;
}

bool CompositeFontPanel::HasFaceErrors(ObjectHandle face) noexcept {
    const TransactionHistory& history = args_.document->History();
    Array<FontFaceIssue> issues(allocator_);
    // 읽지 못하는 face는 Font의 검사(UnreadableFace)가 알린다.
    const auto checked = ValidateFontFace(history.Registry(), history.Access(), face, issues);
    return checked && !issues.IsEmpty();
}

Result<SharedPtr<const EditedFontFile>> CompositeFontPanel::OpenFace(ObjectHandle face) noexcept {
    return OpenFontFaceFile(*args_.packages, *args_.files, face);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
