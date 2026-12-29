#include "ShellSelfTestMissing.h"

#include "ShellAssetEditors.h"
#include "ShellAssets.h"
#include "ShellCapture.h"
#include "ShellMenuBar.h"
#include "ShellMissingReferences.h"
#include "ShellPixelChecks.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

constexpr StringView MissingCategoryType = "SoundCategory";
constexpr StringView MissingBusType = "MixBus";
constexpr StringView MissingParentPath = "/Game/SelfTest/MissingReferences/Music";
constexpr StringView MissingBusPath = "/Game/SelfTest/MissingReferences/MusicBus";
// 창 폭보다 긴 경로도 잘리지 않는지 보려고 길게 짓는다. 이름 한 구간은 64 byte까지다.
constexpr StringView MissingChildPath =
    "/Game/SelfTest/MissingReferences/AmbientExplorationAndCombatTransitions/LayeredStems/"
    "ExplorationMusicCategoryWithAnIntentionallyLongDescriptiveName";
constexpr StringView MissingReferencesFileName = "MissingReferences.ppm";

// tool 이름의 타입이다. 없으면 0이다.
TypeId MissingSelfTestType(ShellAssets& assets, StringView toolName) noexcept {
    auto lease =
        assets.Types().AcquireByToolName(Span<const char>(toolName.Data(), toolName.ByteCount()));
    return lease ? lease.Value().Schema().id : TypeId{};
}

// 열린 에셋 owner의 field가 target 에셋을 가리키게 한다.
bool LinkMissingSelfTest(Allocator& allocator, EditorPackageSet& set, ObjectHandle owner,
                         StringView field, AssetId target) noexcept {
    const EditorPackageInfo* info = set.Find(target);
    if (info == nullptr) {
        return false;
    }

    ObjectRegistry& registry = set.Registry();
    auto asset = registry.FindChild(set.Access(), info->package, "");
    PropertyPathBuffer path;
    FieldValue value(allocator);
    value.kind = ValueKind::ObjectReference;
    value.present = true;
    if (!asset || !ParsePropertyPath(registry, set.Access(), owner, field, path)) {
        return false;
    }

    value.reference = asset.Value();
    return static_cast<bool>(PathWrite(registry, set.Access(), owner, path.View(), value));
}

} // namespace

bool RunMissingReferencesSelfTest(Allocator& allocator, ui::UiWindowSet& windows,
                                  ShellAssets& assets, AssetKindRegistry& kinds,
                                  ShellAssetEditors& assetEditors,
                                  ShellMissingReferences& missing) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Missing references self-test check failed: {Check}",
                       what);
            passed = false;
        }
    };
    EditorAssetSession& session = assets.Session();
    EditorPackageSet& set = session.Packages();
    const TypeId category = MissingSelfTestType(assets, MissingCategoryType);
    const TypeId bus = MissingSelfTestType(assets, MissingBusType);
    AssetOperationReport parent(allocator);
    AssetOperationReport mixBus(allocator);
    AssetOperationReport child(allocator);
    bool made = session.CreateAsset(MissingParentPath, category, {}, parent) &&
                session.CreateAsset(MissingBusPath, bus, {}, mixBus) && set.Open(parent.id) &&
                set.Open(mixBus.id);
    made = made &&
           session.CreateAsset(
               MissingChildPath, category,
               AssetCreateInitializer::CreateLambda([&](const AssetCreateInitArgs& args) noexcept {
                   const bool linked = LinkMissingSelfTest(allocator, args.packages, args.object,
                                                           "parent", parent.id) &&
                                       LinkMissingSelfTest(allocator, args.packages, args.object,
                                                           "defaultBus", mixBus.id);
                   return linked ? Result<void>::Success()
                                 : Result<void>::Failure(ErrorCode::NotFound);
               }),
               child);
    expect(made, "the sound categories and their bus are created");
    if (!made) {
        return false;
    }

    // 만든 에셋은 닫혀 있다. 참조되는 둘을 지우면 남은 분류의 파일만 옛 id를 가진다.
    AssetOperationReport removed(allocator);
    expect(session.Delete(MissingParentPath, AssetDeleteMode::Force, removed) &&
               session.Delete(MissingBusPath, AssetDeleteMode::Force, removed),
           "the referenced assets are deleted");
    const bool opened = kinds.Open(category, child.id).IsOk() && DrawShellFrames(windows);
    const ShellMenuBar* bar = opened ? assetEditors.FindMenuBar(child.id) : nullptr;
    const ui::CommandList* commands =
        bar != nullptr ? bar->FillContext().FindCommands(AssetEditorSaveCommand) : nullptr;
    expect(commands != nullptr && set.SetDirty(child.id, true),
           "the sound category opens with its references missing");
    if (commands == nullptr) {
        return false;
    }

    const auto save = [&]() noexcept {
        const bool pressed = commands->Execute(AssetEditorSaveCommand);
        return pressed && DrawShellFrames(windows) ? missing.Dialog() : nullptr;
    };
    const auto choose = [&](MissingReferencesButton button) noexcept {
        ui::CustomDialog* dialog = missing.Dialog();
        return dialog != nullptr && dialog->PressButton(static_cast<usize>(button)) &&
               DrawShellFrames(windows) && windows.ActiveModalWindow() == nullptr;
    };
    ui::CustomDialog* dialog = save();
    ui::UiWindow* modal = dialog != nullptr ? windows.FindModalWindow(dialog->ModalId()) : nullptr;
    const Span<const MissingReferenceAsset> listed = missing.Assets();
    expect(modal != nullptr && listed.Size() == 1 && listed[0].rows.Size() == 2 &&
               listed[0].path.View() == MissingChildPath,
           "Save asks about both missing references of the asset");
    ShellImage image(allocator);
    if (modal != nullptr && CaptureShellWindow(windows, *modal, image)) {
        const PixelRect body{.left = 0, .top = 0, .right = image.width, .bottom = image.height};
        expect(HasMarksOnOwnBackground(image.View(), body) &&
                   WriteShellCapture(allocator, image, MissingReferencesFileName),
               "the missing references prompt is drawn and captured");
    } else {
        expect(false, "the missing references prompt is captured");
    }

    const auto isUnsaved = [&]() noexcept {
        const EditorPackageInfo* package = set.Find(child.id);
        return package == nullptr || package->dirty || set.FirstUnresolved(*package) != nullptr;
    };
    expect(choose(MissingReferencesButton::Cancel) && isUnsaved(),
           "Cancel keeps the asset unsaved");
    expect(save() != nullptr && choose(MissingReferencesButton::Remove) && !isUnsaved(),
           "Remove and Save clears the references and saves");
    expect(assetEditors.Close(child.id) && DrawShellFrames(windows),
           "the sound category window closes");
    if (set.Find(child.id) != nullptr) {
        (void)set.SetDirty(child.id, false);
    }

    return passed;
}

} // namespace rocks::editor
