#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshSectionMenu.h"

#include "../Clothing/ClothSnapshot.h"
#include "../EditorMeshLog.h"
#include "../MeshDetailsLayout.h"
#include "../MeshFileImport.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 메뉴의 글이다(UE FSkeletalMeshEditor::RegisterToolbar의 MeshClickMenu).
constexpr TextLiteral SectionMenuAssetText = Loc("MeshEditor.SectionMenu.Asset", "Asset");
constexpr TextLiteral SectionMenuInfoText =
    Loc("MeshEditor.SectionMenu.Info", "LOD{Lod} - Section {Section}");
constexpr TextLiteral SectionMenuClothingText = Loc("MeshEditor.SectionMenu.Clothing", "Clothing");
constexpr TextLiteral SectionMenuApplyText =
    Loc("MeshEditor.SectionMenu.Apply", "Apply Clothing Data...");
constexpr TextLiteral SectionMenuApplyToolTipText =
    Loc("MeshEditor.SectionMenu.ApplyToolTip",
        "Select clothing data to apply to the selected section.");
constexpr TextLiteral SectionMenuAvailableText =
    Loc("MeshEditor.SectionMenu.Available", "Available Assets");
constexpr TextLiteral SectionMenuClothText =
    Loc("MeshEditor.SectionMenu.Cloth", "{Name} - LOD{ClothLod}");
constexpr TextLiteral SectionMenuClothToolTipText =
    Loc("MeshEditor.SectionMenu.ClothToolTip",
        "Apply this clothing data to the selected mesh LOD and section");
constexpr TextLiteral SectionMenuRemoveText =
    Loc("MeshEditor.SectionMenu.Remove", "Remove Clothing Data");
constexpr TextLiteral SectionMenuRemoveToolTipText =
    Loc("MeshEditor.SectionMenu.RemoveToolTip", "Remove the currently assigned clothing data.");
constexpr TextLiteral SectionMenuCreateText =
    Loc("MeshEditor.SectionMenu.Create", "Create Clothing Data from Section");
constexpr TextLiteral SectionMenuCreateToolTipText =
    Loc("MeshEditor.SectionMenu.CreateToolTip",
        "Create a new clothing data using the selected section as a simulation mesh");
constexpr TextLiteral SectionMenuCreateLodText =
    Loc("MeshEditor.SectionMenu.CreateLod", "Create Clothing LOD from Section");
constexpr TextLiteral SectionMenuCreateLodToolTipText =
    Loc("MeshEditor.SectionMenu.CreateLodToolTip",
        "Create a clothing simulation mesh from the selected section and add it as a LOD to "
        "existing clothing data.");
constexpr TextLiteral SectionMenuLodText = Loc("MeshEditor.SectionMenu.Lod", "LOD");
constexpr TextLiteral SectionMenuGenerateText =
    Loc("MeshEditor.SectionMenu.Generate", "Generate section {Section} up to LOD {Lod}");
constexpr TextLiteral SectionMenuGenerateToolTipText =
    Loc("MeshEditor.SectionMenu.GenerateToolTip",
        "Generated LODs will use section {Section} up to LOD {Lod}, and ignore it for lower "
        "quality LODs");

// 새 천의 처음 이름에 붙는 말이다(UE SCreateClothingSettingsPanel).
constexpr StringView SectionMenuClothSuffix = "_Clothing";
// 메시 이름을 읽지 못했을 때의 천 이름이다(UE FSkeletalMeshClothBuildParams의 기본값).
constexpr StringView SectionMenuDefaultName = "Clothing";

} // namespace

MeshSectionMenu::MeshSectionMenu(Allocator& allocator) noexcept
    : allocator_(allocator), editing_(allocator) {
}

MeshSectionMenu::~MeshSectionMenu() noexcept {
    Release();
}

Result<void> MeshSectionMenu::Start(const StartArgs& args) noexcept {
    if (args.document == nullptr || args.commands == nullptr || args.mesh.IsNull() ||
        args.layout == nullptr || args.state == nullptr || args.viewport == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = args;
    target_.Set(MeshEditorKind::Skeletal, *args.document, *args.commands, args.mesh);
    editing_.Set(*args.document, *args.commands, args.mesh, args.window, args.packages,
                 args.settings);
    started_ = true;
    return Result<void>::Success();
}

void MeshSectionMenu::Release() noexcept {
    if (!started_) {
        return;
    }

    // 메뉴 항목은 이 객체를 가리킨다.
    args_.viewport->CloseContextMenu();
    started_ = false;
    editing_.Reset();
    target_.Reset();
    args_ = {};
}

void MeshSectionMenu::Open(MeshSectionRef section, const EditorViewportClick& click) noexcept {
    if (!started_) {
        return;
    }

    // 앞 메뉴의 항목이 새 섹션을 가리키지 않게 먼저 닫는다.
    args_.viewport->CloseContextMenu();
    section_ = section;
    revision_ = args_.document->Revision();
    auto opened = args_.viewport->OpenContextMenu(
        click, EditorPreviewViewport::ContextMenuFactory::CreateLambda(
                   [this](ui::MenuAnchor& root) noexcept { return MakeMenu(root); }));
    if (!opened && opened.Error() == ErrorCode::Busy) {
        Log::Debug(LogEditorMesh, "The section menu was not opened because another press began");
    } else if (!opened) {
        Log::Warning(LogEditorMesh,
                     "The menu of section {Section} of LOD {Lod} could not be "
                     "opened: {Error}",
                     section.section, section.lod, ErrorCodeName(opened.Error()));
    }
}

// ---- 메뉴 ----

Result<SharedPtr<ui::Element>> MeshSectionMenu::MakeMenu(ui::MenuAnchor& root) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const SharedPtr<ui::TextShaper>& shaper = args_.layout->RowUi().shaper;
    auto context = ui::MenuContext::ForElement(allocator_, root, shaper, root);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    // 섹션 번호는 가운데에 있다.
    auto info = ui::MakePlainLabel(
        allocator_, shaper,
        SectionMenuInfoText.Format({{"Lod", section_.lod}, {"Section", section_.section}}),
        ui::NormalFontSize);
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!info || !line) {
        return ElementResult::Failure(!info ? info.Error() : line.Error());
    }

    if (auto added =
            line.Value()->TryAddSlot(info.Value(), {.alignment = ui::StackAlignment::Center});
        !added) {
        return ElementResult::Failure(added.Error());
    }

    ui::MenuBuilder menu(context.Value(), &root);
    menu.BeginSection(Text(SectionMenuAssetText));
    menu.AddWidget(Text(), line.Value());
    menu.BeginSection(Text(SectionMenuClothingText));
    AddClothEntries(menu);
    menu.BeginSection(Text(SectionMenuLodText));
    menu.AddEntry(
        SectionMenuGenerateText.Format({{"Section", section_.section}, {"Lod", section_.lod}}),
        {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
             if (IsCurrent()) {
                 args_.layout->SetGenerateUpTo(section_.lod, section_.section,
                                               static_cast<int32>(section_.lod));
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept {
             return args_.layout->CanEdit() &&
                    args_.layout->FindSection(section_.lod, section_.section) != nullptr;
         }),
         .toolTip = SectionMenuGenerateToolTipText.Format(
             {{"Section", section_.section}, {"Lod", section_.lod}})});
    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

void MeshSectionMenu::AddClothEntries(ui::MenuBuilder& menu) noexcept {
    using Kind = ClothCreatePanel::Kind;
    const auto canUseCloth = [this]() noexcept { return CanCreate() && HasCloth(); };
    menu.AddSubMenu(Text(SectionMenuApplyText),
                    ui::MenuFill::CreateLambda([this](ui::MenuBuilder& cloths) noexcept {
                        return Reported(FillApply(cloths));
                    }),
                    {.canExecute = Delegate<bool()>::CreateLambda(canUseCloth),
                     .toolTip = Text(SectionMenuApplyToolTipText)});
    menu.AddEntry(
        Text(SectionMenuRemoveText),
        {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
             if (IsCurrent()) {
                 args_.layout->SetSectionCloth(section_.lod, section_.section,
                                               MeshDetailsLayout::NoCloth, 0);
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept { return CanRemove(); }),
         .toolTip = Text(SectionMenuRemoveToolTipText)});
    menu.AddSubMenu(
        Text(SectionMenuCreateText),
        ui::MenuFill::CreateLambda([this](ui::MenuBuilder& create) noexcept {
            return Reported(FillCreate(create, Kind::Cloth));
        }),
        {.canExecute = Delegate<bool()>::CreateLambda([this]() noexcept { return CanCreate(); }),
         .toolTip = Text(SectionMenuCreateToolTipText)});
    menu.AddSubMenu(Text(SectionMenuCreateLodText),
                    ui::MenuFill::CreateLambda([this](ui::MenuBuilder& create) noexcept {
                        return Reported(FillCreate(create, Kind::Lod));
                    }),
                    {.canExecute = Delegate<bool()>::CreateLambda(canUseCloth),
                     .toolTip = Text(SectionMenuCreateLodToolTipText)});
}

Result<void> MeshSectionMenu::Reported(Result<void>&& filled) const noexcept {
    if (!filled) {
        Log::Warning(LogEditorMesh,
                     "A menu of section {Section} of LOD {Lod} could not be filled: {Error}",
                     section_.section, section_.lod, ErrorCodeName(filled.Error()));
    }

    return Move(filled);
}

Result<void> MeshSectionMenu::FillApply(ui::MenuBuilder& menu) noexcept {
    NamePool* names = editing_.Names();
    ClothSnapshot snapshot(allocator_);
    if (auto read = editing_.Read(snapshot); !read || names == nullptr) {
        return Result<void>::Failure(!read ? read.Error() : ErrorCode::NotReady);
    }

    menu.BeginSection(Text(SectionMenuAvailableText));
    for (uint32 cloth = 0; cloth < snapshot.cloths.Size(); ++cloth) {
        const Text name = MeshNameText(*names, snapshot.cloths[cloth].name);
        for (uint32 clothLod = 0; clothLod < snapshot.cloths[cloth].lods.Size(); ++clothLod) {
            menu.AddEntry(
                SectionMenuClothText.Format({{"Name", name}, {"ClothLod", clothLod}}),
                {.execute = Delegate<void()>::CreateLambda([this, cloth, clothLod]() noexcept {
                     if (IsCurrent()) {
                         args_.layout->SetSectionCloth(section_.lod, section_.section, cloth,
                                                       clothLod);
                     }
                 }),
                 .toolTip = Text(SectionMenuClothToolTipText)});
        }
    }

    return Result<void>::Success();
}

Result<void> MeshSectionMenu::FillCreate(ui::MenuBuilder& menu,
                                         ClothCreatePanel::Kind kind) noexcept {
    ClothCreatePanel::Args args(allocator_);
    args.kind = kind;
    args.ui = args_.layout->RowUi();
    args.onCreate = Delegate<void(const ClothCreatePanel::Choice&)>::CreateLambda(
        [this, kind](const ClothCreatePanel::Choice& choice) noexcept { Create(kind, choice); });
    if (auto read = ReadDefaults(args); !read) {
        return read;
    }

    auto panel = ClothCreatePanel::Make(allocator_, Move(args));
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    menu.AddWidget(Text(), panel.Value());
    return Result<void>::Success();
}

Result<void> MeshSectionMenu::ReadDefaults(ClothCreatePanel::Args& args) const noexcept {
    if (args.kind == ClothCreatePanel::Kind::Lod) {
        NamePool* names = editing_.Names();
        ClothSnapshot snapshot(allocator_);
        if (auto read = editing_.Read(snapshot); !read || names == nullptr) {
            return Result<void>::Failure(!read ? read.Error() : ErrorCode::NotReady);
        }

        for (const ClothSnapshot::Cloth& cloth : snapshot.cloths) {
            if (auto added =
                    args.targets.TryPushBack({.name = MeshNameText(*names, cloth.name),
                                              .lodCount = static_cast<uint32>(cloth.lods.Size())});
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    auto read =
        target_.Visit(false, MeshVisitor::CreateLambda([&args](const MeshView& view) noexcept {
                          args.physicsAsset = view.skeletalMesh->physicsAsset.Handle();
                          return Result<bool>::Success(false);
                      }));
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (auto named = args_.layout->AssetNameOf(args_.mesh, args.name); !named) {
        // 이름은 고칠 수 있는 칸이다. 만들기를 막지 않는다.
        Log::Warning(LogEditorMesh,
                     "The name of the mesh could not be read for the new clothing: {Error}",
                     ErrorCodeName(named.Error()));
        return args.name.TryAssign(SectionMenuDefaultName);
    }

    return args.name.TryAppend(SectionMenuClothSuffix);
}

void MeshSectionMenu::Create(ClothCreatePanel::Kind kind,
                             const ClothCreatePanel::Choice& choice) noexcept {
    // 메뉴를 닫으면 판과 그 칸의 글이 사라질 수 있다.
    String name(allocator_);
    if (auto kept = name.TryAssign(choice.name); !kept) {
        Log::Warning(LogEditorMesh, "The clothing could not be created: {Error}",
                     ErrorCodeName(kept.Error()));
        return;
    }

    const ClothCreatePanel::Choice chosen = choice;
    args_.viewport->CloseContextMenu();
    if (!IsCurrent()) {
        return;
    }

    const Optional<uint32> made =
        kind == ClothCreatePanel::Kind::Cloth
            ? editing_.CreateCloth({.lod = section_.lod,
                                    .section = section_.section,
                                    .name = name.View(),
                                    .removeFromMesh = chosen.removeFromMesh,
                                    .physicsAsset = chosen.physicsAsset})
            : editing_.CreateClothLod({.lod = section_.lod,
                                       .section = section_.section,
                                       .cloth = chosen.cloth,
                                       .clothLod = chosen.clothLod,
                                       .remapMasks = chosen.remapMasks,
                                       .removeFromMesh = chosen.removeFromMesh});
    // 섹션이 메시에서 빠졌을 수 있다. UE도 강조와 격리를 모두 푼다.
    if (made.HasValue()) {
        args_.state->ClearMarks();
    }
}

// ---- 조건 ----

bool MeshSectionMenu::IsBound() const noexcept {
    const MeshDetailsLayout::SectionState* state =
        args_.layout->FindSection(section_.lod, section_.section);
    return state != nullptr && state->cloth != MeshDetailsLayout::NoCloth;
}

bool MeshSectionMenu::CanRemove() const noexcept {
    return args_.layout->CanChangeSectionCloth(section_.lod, section_.section) && IsBound();
}

bool MeshSectionMenu::CanCreate() const noexcept {
    return args_.layout->CanChangeSectionCloth(section_.lod, section_.section) && !IsBound();
}

bool MeshSectionMenu::HasCloth() const noexcept {
    bool any = false;
    auto read =
        target_.Visit(false, MeshVisitor::CreateLambda([&any](const MeshView& view) noexcept {
                          any = !view.skeletalMesh->clothing.IsEmpty();
                          return Result<bool>::Success(false);
                      }));
    return read && any;
}

bool MeshSectionMenu::IsCurrent() const noexcept {
    if (args_.document->Revision() == revision_) {
        return true;
    }

    Log::Warning(LogEditorMesh,
                 "The mesh changed while the section menu was open; the menu command was not run");
    return false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
