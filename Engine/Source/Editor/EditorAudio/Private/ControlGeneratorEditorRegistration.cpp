#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlGeneratorEditorRegistration.h"

#include "EditorAssetRead.h"
#include "EditorAudioLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AudioAssets/Modulation/ControlAdEnvelope.generated.h>
#include <AudioAssets/Modulation/ControlAdEnvelope.h>
#include <AudioAssets/Modulation/ControlLfo.generated.h>
#include <AudioAssets/Modulation/ControlLfo.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Charts/XYChart.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral LfoEditorText = Loc("ControlGeneratorEditor.LfoName", "Control LFO Editor");
constexpr TextLiteral AdEditorText =
    Loc("ControlGeneratorEditor.AdEnvelopeName", "Control AD Envelope Editor");
constexpr uint32 WindowWidth = 640;
constexpr uint32 WindowHeight = 720;
constexpr float CurveHeight = 220.0f;
// 곡선과 창 가장자리, 곡선과 속성 사이다.
constexpr float CurveGap = 8.0f;

} // namespace

ControlGeneratorEditorRegistration::ControlGeneratorEditorRegistration(
    Allocator& allocator) noexcept
    : allocator_(allocator), windows_(allocator) {
}

ControlGeneratorEditorRegistration::~ControlGeneratorEditorRegistration() noexcept {
    Release();
}

Result<void> ControlGeneratorEditorRegistration::Register(ShellExtensions& extensions,
                                                          const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    extensions_ = &extensions;
    auto lfo =
        RegisterEditor(ObjectTypeIdOf<ControlLfo>(), ControlLfoEditorName, LfoEditorText, lease);
    auto ad = lfo ? RegisterEditor(ObjectTypeIdOf<ControlAdEnvelope>(), ControlAdEnvelopeEditorName,
                                   AdEditorText, lease)
                  : Result<ShellExtensionToken>::Failure(lfo.Error());
    if (!ad) {
        Log::Error(LogEditorAudio,
                   "The control generator editors could not be registered ({Error})",
                   ErrorCodeName(ad.Error()));
        extensions_ = nullptr;
        return Result<void>::Failure(ad.Error());
    }

    lfoEditor_ = Move(lfo.Value());
    adEditor_ = Move(ad.Value());
    return Result<void>::Success();
}

void ControlGeneratorEditorRegistration::Release() noexcept {
    // 편집기를 놓으면 host가 그 창의 내용을 놓는다.
    adEditor_.Reset();
    lfoEditor_.Reset();
    windows_.Clear();
    extensions_ = nullptr;
}

Result<ShellExtensionToken>
ControlGeneratorEditorRegistration::RegisterEditor(TypeId type, StringView name, TextLiteral text,
                                                   const ModuleLease& lease) noexcept {
    ControlGeneratorEditorRegistration* self = this;
    return extensions_->RegisterAssetEditor(
        type, {.name = name,
               .displayName = Text(text),
               .make = AssetEditorFactory::CreateLambda(
                   [self](const AssetEditorArgs& args) noexcept { return self->Make(args); }),
               .windowWidth = WindowWidth,
               .windowHeight = WindowHeight,
               .selfCheck = AssetEditorSelfCheck::CreateLambda(
                   [self](ui::Element& content, const PanelSelfCheckContext&) noexcept {
                       return self->SelfCheck(content);
                   }),
               .lease = lease});
}

Result<AssetEditorContent>
ControlGeneratorEditorRegistration::Make(const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    if (args.details.assets == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<Window>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!made || !column || !box) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    const SharedPtr<Window>& window = made.Value();
    window->generator = args.details.object;
    window->packages = &args.details.assets->Packages();
    window->content = column.Value().Get();
    auto built = window->preview.Initialize(args.details.shaper);
    if (built) {
        built = box.Value()->SetHeightOverride(CurveHeight);
    }

    if (built) {
        built = box.Value()->TryAddChild(window->preview.Chart());
    }

    if (built) {
        built = column.Value()->TryAddSlot(box.Value(), {.before = CurveGap,
                                                         .after = CurveGap,
                                                         .crossBefore = CurveGap,
                                                         .crossAfter = CurveGap});
    }

    if (built) {
        built = KeepWindow(window);
    }

    if (!built) {
        return Made::Failure(built.Error());
    }

    auto release = Delegate<void()>::TryCreateLambda(
        allocator_, [window]() noexcept { ReleaseWindow(*window); });
    if (!release) {
        return Made::Failure(release.Error());
    }

    auto details = extensions_->MakeAssetDetails(args.details);
    if (!details) {
        return Made::Failure(details.Error());
    }

    window->details = Move(details.Value());
    if (auto added =
            column.Value()->TryAddSlot(window->details.element, {.rule = ui::StackSizeRule::Fill});
        !added) {
        ReleaseWindow(*window);
        return Made::Failure(added.Error());
    }

    Refresh(*window);
    return Made::Success({.element = column.Value(), .release = Move(release.Value())});
}

void ControlGeneratorEditorRegistration::Tick() noexcept {
    for (const WeakPtr<Window>& weak : windows_) {
        if (const SharedPtr<Window> window = weak.Lock(); window && !window->released) {
            Refresh(*window);
        }
    }
}

void ControlGeneratorEditorRegistration::Refresh(Window& window) noexcept {
    ObjectRegistry& objects = window.packages->Registry();
    const ObjectAccessContext access = window.packages->Access();
    // 패키지를 다시 읽는 중이면 다음 프레임에 본다.
    if (auto lfo = ReadAs<ControlLfo>(objects, access, window.generator);
        lfo && lfo.Value() != nullptr) {
        window.preview.Show(lfo.Value()->Values(), lfo.Value()->Key(), lfo.Value()->bypass);
        return;
    }

    if (auto ad = ReadAs<ControlAdEnvelope>(objects, access, window.generator);
        ad && ad.Value() != nullptr) {
        window.preview.Show(ad.Value()->Values(), ad.Value()->bypass);
    }
}

void ControlGeneratorEditorRegistration::ReleaseWindow(Window& window) noexcept {
    if (window.released) {
        return;
    }

    window.released = true;
    if (window.details.release.IsBound()) {
        const Delegate<void()> release = Move(window.details.release);
        release.Execute();
    }
}

Result<void>
ControlGeneratorEditorRegistration::KeepWindow(const SharedPtr<Window>& window) noexcept {
    for (usize at = windows_.Size(); at > 0; --at) {
        if (!windows_[at - 1].Lock()) {
            (void)windows_.TryRemoveAt(at - 1);
        }
    }

    return windows_.TryPushBack(WeakPtr<Window>(window));
}

const ControlGeneratorPreview*
ControlGeneratorEditorRegistration::PreviewOf(const ui::Element& content) const noexcept {
    for (const WeakPtr<Window>& weak : windows_) {
        if (const SharedPtr<Window> window = weak.Lock();
            window && !window->released && window->content == &content) {
            // 창 내용의 release가 쥐므로 돌려준 뒤에도 산다.
            return &window->preview;
        }
    }

    return nullptr;
}

bool ControlGeneratorEditorRegistration::SelfCheck(const ui::Element& content) const noexcept {
    const ControlGeneratorPreview* preview = PreviewOf(content);
    const bool drawn = preview != nullptr && !preview->Points().IsEmpty() &&
                       preview->Chart()->ReducedPointCount(0) > 0;
    if (!drawn) {
        Log::Error(LogEditorAudio,
                   "Control generator editor self check failed: the output curve is not drawn");
    }

    return drawn;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
