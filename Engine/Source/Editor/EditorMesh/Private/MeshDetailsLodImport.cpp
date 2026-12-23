#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorMeshLog.h"
#include "MeshDetailsLayout.h"
#include "MeshLodImport.h"

#include <Inspector/InspectorLayoutBuilder.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// LOD를 파일에서 가져오는 행이다(Docs/Design/MeshEditor 10.14절 6 — UE
// FLevelOfDetailSettingsLayout·FPersonaMeshDetails의 LOD Import, FMeshSectionSettingsLayout의
// Source Import Filename, FPersonaMeshDetails::OnGenerateLodComboBoxForLodPicker의 LOD 단추).
// 가져오기 자체는 창의 MeshLodImport가 한다.
namespace rocks::editor {

namespace {

constexpr StringView LodSettingsCategory = "LOD Settings";
constexpr TextLiteral LodSettingsCategoryText =
    Loc("MeshEditor.Details.LodSettings.Category", "LOD Settings");
constexpr TextLiteral LodImportText = Loc("MeshEditor.Details.LodImport.Name", "LOD Import");
constexpr TextLiteral StaticBaseText = Loc("MeshEditor.Details.LodImport.StaticBase", "LOD 0");
constexpr TextLiteral SkeletalBaseText =
    Loc("MeshEditor.Details.LodImport.SkeletalBase", "Base LOD");
constexpr TextLiteral ReimportLevelText =
    Loc("MeshEditor.Details.LodImport.Reimport", "Reimport LOD Level {Lod}");
constexpr TextLiteral ImportLevelText =
    Loc("MeshEditor.Details.LodImport.Import", "Import LOD Level {Lod}");
constexpr TextLiteral SourceFileText =
    Loc("MeshEditor.Details.LodImport.SourceFile", "Source Import Filename");
constexpr TextLiteral BrowseText = Loc("MeshEditor.Details.LodImport.Browse", "...");
constexpr TextLiteral BrowseToolTipText =
    Loc("MeshEditor.Details.LodImport.BrowseToolTip", "Choose a source import file");
constexpr TextLiteral LodButtonsText = Loc("MeshEditor.Details.LodImport.Buttons", "Reimport LOD");
constexpr TextLiteral ReimportText = Loc("MeshEditor.Details.LodImport.ReimportButton", "Reimport");
constexpr TextLiteral ReimportToolTipText =
    Loc("MeshEditor.Details.LodImport.ReimportToolTip",
        "Re-import LOD {Lod} using the current source file ({File})");
constexpr TextLiteral NoSourceFileToolTipText =
    Loc("MeshEditor.Details.LodImport.NoSourceFile", "No source file available for reimport");
constexpr TextLiteral ReimportNewText =
    Loc("MeshEditor.Details.LodImport.ReimportNewButton", "Reimport (New File)");
constexpr TextLiteral ReimportNewToolTipText =
    Loc("MeshEditor.Details.LodImport.ReimportNewToolTip",
        "Choose a new file to reimport over LOD {Lod}");

// 파일 이름 칸의 최소 폭과 단추 사이 간격이다.
constexpr float SourceFileMinWidth = 80.0f;
constexpr float LodButtonGap = 4.0f;

} // namespace

bool MeshDetailsLayout::CanImportLods() const noexcept {
    return started_ && lodImport_ != nullptr && lodImport_->CanImport();
}

void MeshDetailsLayout::ImportLod(uint32 generation, uint32 lod, MeshLodImportMode mode) noexcept {
    // 메뉴나 단추를 만든 뒤 행 구성이 바뀌었으면 같은 번호가 다른 LOD일 수 있다.
    if (!started_ || generation != rowGeneration_ || lodImport_ == nullptr) {
        return;
    }

    if (auto started = lodImport_->Import(lod, mode); !started) {
        Warn("import the LOD", started.Error());
    }
}

// ---- LOD Import 콤보 ----

InspectorCustomRow MeshDetailsLayout::MakeLodImportRow() noexcept {
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    InspectorCustomRow row;
    row.tag = "LODImport";
    row.name = Text(LodImportText);
    row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && layout->CanImportLods();
    });
    row.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout ? layout->MakeLodImportCombo(allocator)
                      : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    return row;
}

Result<void> MeshDetailsLayout::AddSkeletalLodImport(InspectorLayoutBuilder& layout,
                                                     usize& rowsLeft) noexcept {
    if (rowsLeft == 0) {
        Log::Warning(LogEditorMesh, "The mesh details cannot show LOD Import: the panel is full");
        return Result<void>::Success();
    }

    --rowsLeft;
    if (auto edited = layout.EditCategory(LodSettingsCategory, InspectorCategoryPriority::Default,
                                          Text(LodSettingsCategoryText));
        !edited) {
        return edited;
    }

    return layout.AddCustomRow(LodSettingsCategory, MakeLodImportRow());
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeLodImportCombo(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    // 고른 뒤에도 늘 첫 항목을 보인다(UE — 콤보는 값이 아니라 명령 목록이다).
    auto label = ui::MakePlainLabel(
        allocator, rowUi_.shaper,
        Text(kind_ == MeshEditorKind::Skeletal ? SkeletalBaseText : StaticBaseText),
        rowUi_.fontSize);
    auto made = SharedPtr<ui::ComboButton>::TryMake(allocator, allocator);
    if (!label || !made) {
        return ElementResult::Failure(!label ? label.Error() : made.Error());
    }

    // 메뉴 함수는 콤보가 쥐므로 콤보 주소는 늘 살아 있다.
    ui::ComboButton* combo = made.Value().Get();
    auto built = combo->Construct(
        {.content = label.Value(),
         .makeMenu =
             ui::MenuAnchor::MenuFactory::CreateLambda([weak = WeakFromThis(), combo]() noexcept {
                 const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                 return layout ? layout->MakeLodImportMenu(*combo)
                               : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
             })});
    return built ? ElementResult::Success(made.Value()) : ElementResult::Failure(built.Error());
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeLodImportMenu(ui::ComboButton& combo) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_ || lodImport_ == nullptr) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, combo, rowUi_.shaper, combo);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    // 첫 항목은 자리만 있다(고르면 메뉴만 닫힌다).
    ui::MenuBuilder menu(context.Value(), &combo);
    menu.AddEntry(Text(kind_ == MeshEditorKind::Skeletal ? SkeletalBaseText : StaticBaseText),
                  {.execute = Delegate<void()>::CreateLambda([]() noexcept {})});

    // LOD가 없는 메시에는 넣을 자리가 없다(기본 메시가 먼저다).
    const uint32 count = LodCount();
    const uint32 shown = count > 0 && count < lodImport_->MaxLods() ? count + 1 : count;
    for (uint32 lod = 1; lod < shown; ++lod) {
        menu.AddEntry((lod < count ? ReimportLevelText : ImportLevelText).Format({{"Lod", lod}}),
                      {.execute = Delegate<void()>::CreateLambda(
                           [weak = WeakFromThis(), lod, generation = rowGeneration_]() noexcept {
                               if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                                   layout->ImportLod(generation, lod, MeshLodImportMode::Recorded);
                               }
                           })});
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

// ---- 파일 이름 칸(정적 메시) ----

InspectorCustomRow MeshDetailsLayout::MakeSourceFileRow(uint32 lod) noexcept {
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    InspectorCustomRow row;
    row.tag = "SourceImportFilename";
    row.name = Text(SourceFileText);
    row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && layout->CanImportLods();
    });
    row.makeValue = InspectorRowFactory::CreateLambda([weak, lod](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout ? layout->MakeSourceFileCell(allocator, lod)
                      : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    return row;
}

String MeshDetailsLayout::ReadSourceFile(uint32 lod) const noexcept {
    String path(allocator_);
    if (lodImport_ != nullptr) {
        if (auto read = lodImport_->SourceFile(lod, path); !read) {
            Warn("read the source file of the LOD", read.Error());
        }
    }

    return path;
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeSourceFileCell(Allocator& allocator,
                                                                     uint32 lod) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    const uint32 generation = rowGeneration_;
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform, false);
    auto browse = MakeButtonCell(
        allocator, Text(BrowseText),
        Delegate<void()>::CreateLambda([weak, lod, generation]() noexcept {
            const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
            if (!layout || generation != layout->rowGeneration_ || layout->lodImport_ == nullptr) {
                return;
            }

            if (auto opened = layout->lodImport_->BrowseSourceFile(lod); !opened) {
                layout->Warn("choose the source file of the LOD", opened.Error());
            }
        }));
    if (!line || !box || !browse) {
        return ElementResult::Failure(!line ? line.Error() : !box ? box.Error() : browse.Error());
    }

    const String path = ReadSourceFile(lod);
    auto made = box.Value()->Initialize(path.View(), rowUi_.fontSize);
    if (made) {
        made = ui::SetTextToolTip(*browse.Value().button, allocator, rowUi_.shaper,
                                  Text(BrowseToolTipText));
    }

    if (made) {
        made = line.Value()->TryAddSlot(box.Value(), {.rule = ui::StackSizeRule::Fill,
                                                      .minSize = SourceFileMinWidth,
                                                      .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = line.Value()->TryAddSlot(
            browse.Value().holder,
            {.before = LodButtonGap, .alignment = ui::StackAlignment::Center});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    box.Value()->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [weak, own = WeakPtr<ui::EditableTextBox>(box.Value()), lod,
             generation](StringView text, ui::TextCommitReason reason) noexcept {
                // Esc는 쓰지 않는다.
                const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
                if (layout && reason != ui::TextCommitReason::Cleared) {
                    layout->CommitSourceFile(generation, lod, own, text);
                }
            }));
    return ElementResult::Success(line.Value());
}

void MeshDetailsLayout::CommitSourceFile(uint32 generation, uint32 lod,
                                         const WeakPtr<ui::EditableTextBox>& box,
                                         StringView text) noexcept {
    if (!started_ || generation != rowGeneration_ || lodImport_ == nullptr) {
        return;
    }

    // 고치지 않은 글은 쓰지 않는다(지금 루트로 풀지 못한 기록은 상대 경로라 다시 쓸 수도 없다).
    const String shown = ReadSourceFile(lod);
    if (text == shown.View() || lodImport_->SetSourceFile(lod, text)) {
        return;
    }

    // 쓰지 못한 글은 기록된 값으로 돌린다(까닭은 로그에 있다).
    if (const SharedPtr<ui::EditableTextBox> live = box.Lock()) {
        if (auto restored = live->Editor().SetText(shown.View()); !restored) {
            Warn("restore the source file of the LOD", restored.Error());
        }
    }
}

// ---- 다시 가져오기 단추(스킨 메시) ----

InspectorCustomRow MeshDetailsLayout::MakeLodButtonsRow(uint32 lod) noexcept {
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    InspectorCustomRow row = MakeButtonRow("LODButtons", Text(LodButtonsText));
    row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout && layout->CanImportLods();
    });
    row.makeValue = InspectorRowFactory::CreateLambda([weak, lod](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> layout = weak.Lock();
        return layout ? layout->MakeLodButtonsCell(allocator, lod)
                      : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    return row;
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeLodButtonsCell(Allocator& allocator,
                                                                     uint32 lod) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    const auto press = [weak = WeakFromThis(), lod,
                        generation = rowGeneration_](MeshLodImportMode mode) noexcept {
        return Delegate<void()>::CreateLambda([weak, lod, generation, mode]() noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->ImportLod(generation, lod, mode);
            }
        });
    };
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto recorded =
        MakeButtonCell(allocator, Text(ReimportText), press(MeshLodImportMode::Recorded));
    auto chosen =
        MakeButtonCell(allocator, Text(ReimportNewText), press(MeshLodImportMode::NewFile));
    if (!line || !recorded || !chosen) {
        return ElementResult::Failure(!line       ? line.Error()
                                      : !recorded ? recorded.Error()
                                                  : chosen.Error());
    }

    // 기록이 바뀌면 행을 다시 지으므로 켜짐과 도움말은 지을 때 정한다.
    const String path = ReadSourceFile(lod);
    recorded.Value().button->SetEnabled(!path.IsEmpty());
    auto made = ui::SetTextToolTip(
        *recorded.Value().button, allocator, rowUi_.shaper,
        path.IsEmpty()
            ? Text(NoSourceFileToolTipText)
            : ReimportToolTipText.Format({{"Lod", lod}, {"File", Text::FromValue(path.View())}}));
    if (made) {
        made = ui::SetTextToolTip(*chosen.Value().button, allocator, rowUi_.shaper,
                                  ReimportNewToolTipText.Format({{"Lod", lod}}));
    }

    if (made) {
        made = line.Value()->TryAddSlot(recorded.Value().holder,
                                        {.alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = line.Value()->TryAddSlot(
            chosen.Value().holder,
            {.before = LodButtonGap, .alignment = ui::StackAlignment::Center});
    }

    return made ? ElementResult::Success(line.Value()) : ElementResult::Failure(made.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
