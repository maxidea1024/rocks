#pragma once

#include "AnimationBlendWindowTestBench.h"

#include <Core/Containers/Array.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiCore/ModalWindowService.h>

// 에셋 편집기 창과 새 에셋 시험이 함께 쓰는 셸 대역이다. 블렌드와 컴포지션이 쓴다.
namespace rocks::editor::animation_editor_shell_test_support {

using namespace animation_blend_window_test_support;

// 툴바 다시 짓기와 알림을 적어 두는 창이다.
class RecordingWindow final : public AssetEditorWindow {
public:
    explicit RecordingWindow(AssetId asset) noexcept : asset_(asset) {
    }

    AssetId Asset() const noexcept override {
        return asset_;
    }

    void RequestClose() noexcept override {
    }

    void RequestToolBarRebuild() noexcept override {
        ++rebuilds;
    }

    void ShowError(const Text&, const Text&) noexcept override {
        ++errors;
    }

    void Notify(ui::NotificationInfo&& info, bool) noexcept override {
        ++notices;
        notice = info.text.Clone();
        detail = info.subText.Clone();
        state = info.defaultState;
    }

    void SetStatusMessage(const Text& message) noexcept override {
        ++statusChanges;
        status = message.Clone();
    }

    bool SaveAsset(AssetId asset) noexcept override {
        ++saves;
        saved = asset;
        return onSave.IsBound() && onSave.Execute(asset);
    }

    bool CanSaveAsset(AssetId) const noexcept override {
        return onSave.IsBound();
    }

    // 묶으면 저장할 수 있는 창이다.
    Delegate<bool(AssetId)> onSave;
    int32 saves = 0;
    AssetId saved{};
    int32 rebuilds = 0;
    int32 errors = 0;
    int32 notices = 0;
    int32 statusChanges = 0;
    Text status;
    Text notice;
    Text detail;
    ui::NotificationCompletionState state = ui::NotificationCompletionState::None;

private:
    AssetId asset_{};
};

// 받은 요청을 적어 두는 Asset Browser다.
class RecordingBrowser final : public AssetBrowsingProvider {
public:
    explicit RecordingBrowser(Allocator& allocator) noexcept : folder(allocator), name(allocator) {
    }

    Result<void> SelectedAssets(Array<AssetId>&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ShowAssets(Span<const AssetId> assets) noexcept override {
        shown = assets[0];
        return Answer();
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Answer();
    }

    Result<void> BeginCreate(AssetInlineCreateArgs&& args) noexcept override {
        ++begun;
        CHECK(folder.TryAssign(args.folder) && name.TryAssign(args.name));
        type = args.type;
        create = Move(args.create);
        return Answer();
    }

    Result<void> Answer() const noexcept {
        return result == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(result);
    }

    AssetId shown{};
    String folder;
    String name;
    TypeId type{};
    AssetCreator create;
    int32 begun = 0;
    ErrorCode result = ErrorCode::None;
};

// 대화상자를 자기 Application에 띄우는 모달 창이다. 대화상자는 그 Application의 서비스로 닫힌다.
class RecordingModals final : public ui::ModalWindowService {
public:
    explicit RecordingModals(ui::Application& app) noexcept : app_(app) {
    }

    Result<ui::ModalWindowId> OpenModal(ui::ModalWindowRequest&& request,
                                        const SharedPtr<ui::Element>& shown) noexcept override {
        title = request.title.Clone();
        content = shown;
        app_.SetRoot(shown);
        isOpen = true;
        return Result<ui::ModalWindowId>::Success(++opened);
    }

    Result<void> CloseModal(ui::ModalWindowId id) noexcept override {
        CHECK(isOpen && id == opened);
        // 대화상자가 자기 함수 안에서 닫으므로 내용은 그대로 둔다.
        isOpen = false;
        return Result<void>::Success();
    }

    Text title;
    SharedPtr<ui::Element> content;
    ui::ModalWindowId opened = 0;
    bool isOpen = false;

private:
    ui::Application& app_;
};

// 셸의 등록부, 알림, Asset Browser, 창이다. Asset Details와 에셋 선택기는 빈 틀이다. Assets는
// AssetEditsScene에서 온 장면이고 EditedId는 창이 여는 에셋이다.
//
// 사용 예:
//   struct BlendEditorBench : EditorShellBench<EditsBench, BlendId> {};
template <class Assets, uint64 EditedId>
struct EditorShellBench {
    EditorShellBench() noexcept
        : shell(screen.allocator), extensions(screen.allocator), kinds(screen.allocator),
          menus(screen.allocator), browsing(screen.allocator), browser(screen.allocator) {
        TestClipboard::Get().Reset();
        ready = assets.ready && shell.ready && Make();
    }

    ~EditorShellBench() noexcept {
        browsing.SetPickerSource(nullptr, {});
        browsing.RemoveProvider(browser);
        extensions.AttachAssetSession(nullptr);
    }

    bool Make() noexcept {
        Allocator& allocator = screen.allocator;
        auto madeModals = SharedPtr<RecordingModals>::TryMake(allocator, dialogApp);
        auto madeRoot = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto madeList = SharedPtr<ui::NotificationList>::TryMake(
            allocator, allocator, screen.MakeShaper(), ui::Platform{});
        auto madeDetails =
            extensions.RegisterAssetDetails({.make = AssetDetailsFactory::CreateLambda(
                                                 [this](const AssetDetailsArgs& args) noexcept {
                                                     hasLayout = args.instanceLayouts.Size() == 1;
                                                     return MakeDetails();
                                                 }),
                                             .lease = {}});
        auto madePicker = extensions.RegisterAssetPicker(
            {.make = AssetPickerFactory::CreateLambda(
                 [this](const AssetPickerArgs&, AssetPickerConfig&& config) noexcept {
                     return MakePicker(Move(config));
                 }),
             .lease = {}});
        if (!madeModals || !madeRoot || !madeList || !madeDetails || !madePicker) {
            return false;
        }

        modals = madeModals.Value();
        root = madeRoot.Value();
        list = madeList.Value();
        details = Move(madeDetails.Value());
        picker = Move(madePicker.Value());
        extensions.AttachAssetSession(&assets.assets.session);
        browsing.SetPickerSource(&extensions, {.allocator = &allocator,
                                               .assets = &assets.assets.session,
                                               .shaper = screen.MakeShaper()});
        notifications.Attach(list,
                             EditorNotifications::ShowLogAction::CreateLambda([]() noexcept {}));
        return root->TryAddChild(list) && screen.SetRoot(root) &&
               screen.app.SetModalWindowService(modals) &&
               dialogApp.SetModalWindowService(modals) &&
               browsing.AddProvider(browser, nullptr, StringView());
    }

    Result<AssetDetailsContent> MakeDetails() noexcept {
        auto frame = SharedPtr<ui::Frame>::TryMake(screen.allocator, screen.allocator);
        if (!frame) {
            return Result<AssetDetailsContent>::Failure(frame.Error());
        }

        ++detailsMade;
        return Result<AssetDetailsContent>::Success(
            {.element = SharedPtr<ui::Element>(frame.Value()),
             .release = Delegate<void()>::CreateLambda([this]() noexcept { ++detailsReleased; }),
             .retarget = Delegate<Result<void>(const AssetDetailsTargets&)>::CreateLambda(
                 [this](const AssetDetailsTargets& targets) noexcept {
                     ++retargets;
                     shownObjects = targets.objects.Size();
                     showsReadOnly = shownObjects > 0 && targets.commands == nullptr;
                     return Result<void>::Success();
                 })});
    }

    Result<SharedPtr<ui::Element>> MakePicker(AssetPickerConfig&& config) noexcept {
        ++pickers;
        // 목록은 부르는 동안만 산다.
        picksSkeleton = config.types.Size() == 1 && config.types[0] == ObjectTypeIdOf<Skeleton>();
        pickedTypes.Clear();
        const Result<void> kept = pickedTypes.TryAppend(config.types);
        picked = Move(config);
        picked.types = {};
        if (picked.refresh != nullptr) {
            *picked.refresh =
                AssetPickerRefresh::CreateLambda([this]() noexcept { ++pickerRefreshes; });
        }

        auto frame = SharedPtr<ui::Frame>::TryMake(screen.allocator, screen.allocator);
        return frame && kept
                   ? Result<SharedPtr<ui::Element>>::Success(SharedPtr<ui::Element>(frame.Value()))
                   : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    AssetEditorArgs EditorArgs() noexcept {
        return {.details = {.allocator = &screen.allocator,
                            .document = assets.document,
                            .commands = &assets.fieldEdits,
                            .object = assets.Asset(EditedId),
                            .assets = &assets.assets.session,
                            .browsing = &browsing,
                            .kinds = &kinds,
                            .shaper = screen.MakeShaper()},
                .bindings = &shell.commands.Bindings(),
                .window = &window,
                .preview = {.commands = &shell.commands}};
    }

    Assets assets;
    GridBenchBase screen;
    ui::Application dialogApp{screen.allocator};
    TestShellCommands shell;
    ShellExtensions extensions;
    AssetKindRegistry kinds;
    MenuRegistry menus;
    EditorNotifications notifications;
    ShellAssetBrowsing browsing;
    RecordingBrowser browser;
    RecordingWindow window{FixedId(EditedId)};
    SharedPtr<RecordingModals> modals;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::NotificationList> list;
    ShellExtensionToken details;
    ShellExtensionToken picker;
    AssetPickerConfig picked{};
    Array<TypeId> pickedTypes{screen.allocator};
    int32 pickers = 0;
    int32 pickerRefreshes = 0;
    int32 detailsMade = 0;
    int32 detailsReleased = 0;
    // 속성 화면의 대상을 바꾼 횟수와 마지막 대상의 수다.
    int32 retargets = 0;
    usize shownObjects = 0;
    bool showsReadOnly = false;
    bool picksSkeleton = false;
    // 속성 화면에 창의 배치를 걸었는지다.
    bool hasLayout = false;
    bool ready = false;
};

} // namespace rocks::editor::animation_editor_shell_test_support
