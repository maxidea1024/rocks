#include "ClothAddMenu.h"

#include "../EditorMeshLog.h"
#include "ClothingState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ClothAddText = Loc("MeshEditor.Clothing.Data.Add", "Add Clothing");
constexpr TextLiteral ClothAddToolTip =
    Loc("MeshEditor.Clothing.Data.AddToolTip", "Create clothing data from another asset.");

// 에셋 목록의 크기다(UE OnGenerateSkeletalMeshPickerForClothCopy의 SBox).
constexpr Vec2 ClothAddPickerSize{300.0f, 400.0f};

} // namespace

ClothAddMenu::ClothAddMenu(Allocator& allocator, Args&& args) noexcept
    : allocator_(allocator), args_(Move(args)) {
}

ClothAddMenu::~ClothAddMenu() noexcept {
    Release();
}

void ClothAddMenu::Release() noexcept {
    ++opened_;
    if (button_) {
        button_->DisconnectMenu();
        button_->SetEnabled(false);
    }

    args_ = {};
    owner_ = nullptr;
}

bool ClothAddMenu::CanOpen() const noexcept {
    return args_.state && args_.state->CanEdit() && args_.assets != nullptr &&
           args_.browsing != nullptr && args_.browsing->CanMakeAssetPicker();
}

void ClothAddMenu::Sync() noexcept {
    if (button_) {
        button_->SetEnabled(CanOpen());
    }
}

Result<SharedPtr<ui::ActionButton>> ClothAddMenu::MakeButton(const ui::Element& owner) noexcept {
    using ButtonResult = Result<SharedPtr<ui::ActionButton>>;
    if (button_) {
        return ButtonResult::Failure(ErrorCode::AlreadyExists);
    }

    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, args_.shaper);
    if (!button) {
        return ButtonResult::Failure(button.Error());
    }

    auto built = button.Value()->Initialize(
        {.kind = ui::ActionButtonKind::Positive,
         .text = Text(ClothAddText),
         .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(this, &ClothAddMenu::MakeMenu)});
    if (built) {
        built =
            ui::SetTextToolTip(*button.Value(), allocator_, args_.shaper, Text(ClothAddToolTip));
    }

    if (!built) {
        return ButtonResult::Failure(built.Error());
    }

    // 열리면 검색 칸에 바로 쓴다.
    button.Value()->SetFocusMenuOnOpen(true);
    owner_ = &owner;
    button_ = button.Value();
    Sync();
    return button;
}

Result<SharedPtr<ui::Element>> ClothAddMenu::MakeMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!CanOpen()) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *owner_, args_.shaper, *button_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    // 문맥은 메뉴가 쥔다. 선택기는 약하게 가리킨다.
    const WeakPtr<ui::MenuContext> weak(context.Value());
    auto picker = MakePicker(++opened_, Delegate<void()>::CreateLambda([weak]() noexcept {
        if (const SharedPtr<ui::MenuContext> open = weak.Lock()) {
            open->CloseAll();
        }
    }));
    if (!picker) {
        Log::Warning(LogEditorMesh, "The skeletal mesh list could not be made: {Error}",
                     ErrorCodeName(picker.Error()));
        return picker;
    }

    ui::MenuBuilder menu(context.Value(), button_.Get());
    menu.AddWidget(Text(), picker.Value());
    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

Result<SharedPtr<ui::Element>> ClothAddMenu::MakePicker(uint64 opened,
                                                        Delegate<void()>&& close) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto closing = SharedPtr<Delegate<void()>>::TryMake(allocator_, Move(close));
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!closing || !box) {
        return ElementResult::Failure(!closing ? closing.Error() : box.Error());
    }

    // 메뉴가 닫히면 선택기도 없어지지만, 이 객체가 먼저 놓일 때는 Release가 메뉴를 닫는다.
    const auto choose = [this, opened, done = closing.Value()](Span<const AssetId> ids) noexcept {
        if (opened != opened_ || ids.IsEmpty()) {
            return;
        }

        ++opened_;
        Copy(ids[0]);
        done->ExecuteIfBound();
    };
    const TypeId types[] = {ObjectTypeIdOf<SkeletalMesh>()};
    auto picker = args_.browsing->MakeAssetPicker(
        {.types = types,
         .filter = AssetPickerFilter::CreateLambda(
             [own = args_.state->Editing().Asset()](AssetId asset) noexcept {
                 return !(asset == own);
             }),
         .selection = AssetPickerSelectionMode::Single,
         .view = AssetPickerViewMode::List,
         .focusSearch = true,
         .onSelected = AssetPickerCallback::CreateLambda(choose),
         .onConfirmed = AssetPickerCallback::CreateLambda(choose)});
    if (!picker) {
        return picker;
    }

    auto built = box.Value()->TryAddChild(picker.Value());
    if (built) {
        built = box.Value()->SetWidthOverride(ClothAddPickerSize.x);
    }

    if (built) {
        built = box.Value()->SetHeightOverride(ClothAddPickerSize.y);
    }

    return built ? ElementResult::Success(box.Value()) : ElementResult::Failure(built.Error());
}

void ClothAddMenu::Copy(AssetId asset) noexcept {
    ClothEditing& editing = args_.state->Editing();
    auto mesh = OpenMesh(asset);
    if (!mesh) {
        Log::Warning(LogEditorMesh, "The skeletal mesh {Asset} could not be opened: {Error}",
                     asset.value, ErrorCodeName(mesh.Error()));
        editing.NotifyCopyFailed();
        return;
    }

    // 실패한 까닭은 편집이 알린다.
    (void)editing.CopyClothFrom(mesh.Value());
}

Result<ObjectHandle> ClothAddMenu::OpenMesh(AssetId asset) noexcept {
    EditorPackageSet& packages = args_.assets->Packages();
    Array<EditorWarning> warnings(allocator_);
    auto package = packages.Open(asset, &warnings);
    for (const EditorWarning& warning : warnings) {
        Log::Warning(LogEditorMesh, "Opening the skeletal mesh {Asset} reported {Code}",
                     asset.value, AssetDiagnosticName(warning.diagnostic.code));
    }

    if (!package) {
        return Result<ObjectHandle>::Failure(package.Error());
    }

    return packages.Registry().FindChild(packages.Access(), package.Value(), StringView());
}

} // namespace rocks::editor
