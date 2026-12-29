#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlPatchEditorRegistration.h"

#include "EditorAssetRead.h"
#include "EditorAudioLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AudioAssets/Modulation/ControlPatch.generated.h>
#include <AudioAssets/Modulation/ControlPatch.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ToolElements/Charts/XYChart.h>
#include <ToolElements/Curves/CurveView.h>
#include <UiFramework/Layout/Splitter.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral EditorText = Loc("ControlPatchEditor.Name", "Control Patch Editor");
constexpr uint32 WindowWidth = 1120;
constexpr uint32 WindowHeight = 680;
// 처음 폭의 몫이다(UE FModulationPatchEditor의 0.225와 0.775).
constexpr float DetailsShare = 0.225f;
constexpr float CurvesShare = 0.775f;
constexpr float DetailsMinWidth = 260.0f;
constexpr float CurvesMinWidth = 240.0f;
// 창 검사가 더하는 입력 수, 고르는 키, 판독을 보일 차트와 자리다. 고치는 곡선이 맨 위라 캡처에
// 온전히 나온다.
constexpr usize SelfCheckInputs = 3;
constexpr usize SelfCheckKey = 1;
constexpr usize SelfCheckChart = 1;
constexpr double SelfCheckReadout = 0.5;

bool AllDrawn(const ControlPatchCurveList& curves) noexcept {
    bool drawn = curves.Count() > 0;
    for (usize at = 0; drawn && at < curves.Count(); ++at) {
        drawn = curves.IsDrawn(at);
    }

    return drawn;
}

// 계단과 접선이 있는 Custom 곡선 하나와 식 곡선 둘이다.
Result<bool> AddSelfCheckInputs(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle object) noexcept {
    using Written = Result<bool>;
    auto borrowed = registry.ResolveForWrite<ControlPatch>(access, object);
    if (!borrowed) {
        return Written::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Written::Failure(value.Error());
    }

    ControlPatch& patch = *value.Value();
    patch.bypass = false;
    const usize first = patch.inputs.Size();
    constexpr ControlCurveType Curves[SelfCheckInputs] = {
        ControlCurveType::Custom, ControlCurveType::Exp, ControlCurveType::SCurve};
    for (const ControlCurveType curve : Curves) {
        auto index = registry.AddElement(access, object, patch.inputs);
        if (!index) {
            return Written::Failure(index.Error());
        }

        patch.inputs[index.Value()].curve = curve;
    }

    constexpr TangentCurveKey Keys[] = {
        {.time = 0.0f, .value = 0.2f, .interp = CurveInterp::Constant},
        {.time = 0.4f, .value = 0.8f, .interp = CurveInterp::Cubic},
        {.time = 0.7f, .value = 0.3f, .interp = CurveInterp::Cubic},
        {.time = 1.0f, .value = 0.1f, .interp = CurveInterp::Linear}};
    auto keyed = patch.inputs[first].custom.curve.TrySetKeys(Keys);
    return keyed ? Written::Success(true) : Written::Failure(keyed.Error());
}

// 접선 손잡이와 숫자 칸이 캡처에 보이게 키 하나를 고른다.
bool SelectKey(const ControlPatchCurveEditor* curve, Allocator& allocator) noexcept {
    Array<ui::CurveKeyView> keys(allocator);
    return curve != nullptr && curve->Source()->ReadKeys(keys) && keys.Size() > SelfCheckKey &&
           curve->View()
               ->Select({curve->Curve(), keys[SelfCheckKey].handle}, ui::SelectMode::Replace)
               .IsOk();
}

} // namespace

ControlPatchEditorRegistration::ControlPatchEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), windows_(allocator) {
}

ControlPatchEditorRegistration::~ControlPatchEditorRegistration() noexcept {
    Release();
}

Result<void> ControlPatchEditorRegistration::Register(ShellExtensions& extensions,
                                                      const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    ControlPatchEditorRegistration* self = this;
    auto registered = extensions.RegisterAssetEditor(
        ObjectTypeIdOf<ControlPatch>(),
        {.name = ControlPatchEditorName,
         .displayName = Text(EditorText),
         .make = AssetEditorFactory::CreateLambda(
             [self](const AssetEditorArgs& args) noexcept { return self->Make(args); }),
         .windowWidth = WindowWidth,
         .windowHeight = WindowHeight,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [self](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                 return self->SelfCheck(content, context);
             }),
         .lease = lease});
    if (!registered) {
        Log::Error(LogEditorAudio, "The control patch editor could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return Result<void>::Failure(registered.Error());
    }

    extensions_ = &extensions;
    editor_ = Move(registered.Value());
    return Result<void>::Success();
}

void ControlPatchEditorRegistration::Release() noexcept {
    // 편집기를 놓으면 host가 그 창의 내용을 놓는다.
    editor_.Reset();
    windows_.Clear();
    extensions_ = nullptr;
}

Result<AssetEditorContent>
ControlPatchEditorRegistration::Make(const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    if (args.details.assets == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<Window>::TryMake(allocator_, allocator_);
    auto split = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    if (!made || !split) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    const SharedPtr<Window>& window = made.Value();
    window->patch = args.details.object;
    window->packages = &args.details.assets->Packages();
    window->document = args.details.document;
    window->commands = args.details.commands;
    window->content = split.Value().Get();
    auto built = window->curves.Initialize(args.details.shaper, {.patch = window->patch,
                                                                 .packages = window->packages,
                                                                 .document = window->document,
                                                                 .commands = window->commands});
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
    built = split.Value()->AddSlot(window->details.element,
                                   {.value = DetailsShare, .minSize = DetailsMinWidth});
    if (built) {
        built = split.Value()->AddSlot(window->curves.Content(),
                                       {.value = CurvesShare, .minSize = CurvesMinWidth});
    }

    if (!built) {
        ReleaseWindow(*window);
        return Made::Failure(built.Error());
    }

    Refresh(*window);
    return Made::Success({.element = split.Value(), .release = Move(release.Value())});
}

void ControlPatchEditorRegistration::Tick() noexcept {
    for (const WeakPtr<Window>& weak : windows_) {
        if (const SharedPtr<Window> window = weak.Lock(); window && !window->released) {
            Refresh(*window);
        }
    }
}

void ControlPatchEditorRegistration::Refresh(Window& window) noexcept {
    ObjectRegistry& objects = window.packages->Registry();
    const ObjectAccessContext access = window.packages->Access();
    // 패키지를 다시 읽는 중이면 다음 프레임에 본다.
    if (auto patch = ReadAs<ControlPatch>(objects, access, window.patch);
        patch && patch.Value() != nullptr) {
        window.curves.Show(*patch.Value());
    }
}

void ControlPatchEditorRegistration::ReleaseWindow(Window& window) noexcept {
    if (window.released) {
        return;
    }

    window.released = true;
    // 셸이 요소를 더 오래 쥐어도 닫힌 문서에 쓰지 않는다.
    window.curves.Clear();
    if (window.details.release.IsBound()) {
        const Delegate<void()> release = Move(window.details.release);
        release.Execute();
    }
}

Result<void> ControlPatchEditorRegistration::KeepWindow(const SharedPtr<Window>& window) noexcept {
    for (usize at = windows_.Size(); at > 0; --at) {
        if (!windows_[at - 1].Lock()) {
            (void)windows_.TryRemoveAt(at - 1);
        }
    }

    return windows_.TryPushBack(WeakPtr<Window>(window));
}

SharedPtr<ControlPatchEditorRegistration::Window>
ControlPatchEditorRegistration::FindWindow(const ui::Element& content) const noexcept {
    for (const WeakPtr<Window>& weak : windows_) {
        if (SharedPtr<Window> window = weak.Lock();
            window && !window->released && window->content == &content) {
            return window;
        }
    }

    return {};
}

const ControlPatchCurveList*
ControlPatchEditorRegistration::CurvesOf(const ui::Element& content) const noexcept {
    // 창 내용의 release가 쥐므로 돌려준 뒤에도 산다.
    const SharedPtr<Window> window = FindWindow(content);
    return window ? &window->curves : nullptr;
}

bool ControlPatchEditorRegistration::SelfCheck(const ui::Element& content,
                                               const PanelSelfCheckContext& context) noexcept {
    const SharedPtr<Window> window = FindWindow(content);
    const bool shown = window && (AllDrawn(window->curves) ||
                                  (window->curves.Count() == 0 && window->curves.ShowsEmptyText()));
    const bool checked = shown && (!context.scratchProject || !context.drawFrames.IsBound() ||
                                   CheckInputCurves(*window, context, allocator_));
    if (!checked) {
        Log::Error(LogEditorAudio,
                   "Control patch editor self check failed: an input curve is not drawn");
    }

    return checked;
}

bool ControlPatchEditorRegistration::CheckInputCurves(Window& window,
                                                      const PanelSelfCheckContext& context,
                                                      Allocator& allocator) noexcept {
    ObjectRegistry& registry = window.packages->Registry();
    const ObjectAccessContext access = window.packages->Access();
    PropertyPathBuffer inputs;
    PropertyPathBuffer bypass;
    if (window.document == nullptr || window.commands == nullptr ||
        !ParsePropertyPath(registry, access, window.patch, "inputs", inputs) ||
        !ParsePropertyPath(registry, access, window.patch, "bypass", bypass)) {
        return false;
    }

    const Guid fields[] = {inputs.View().steps[0].fieldId, bypass.View().steps[0].fieldId};
    CommandHeader header;
    header.document = window.document->Id();
    const CommandResult edited =
        window.commands->EditFields(header, Span<const ObjectHandle>(&window.patch, 1), fields,
                                    Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
                                        [&registry, &access](ObjectHandle object, uint32) noexcept {
                                            return AddSelfCheckInputs(registry, access, object);
                                        }));
    if (!edited.IsSuccess()) {
        return false;
    }

    Refresh(window);
    if (window.curves.Count() != SelfCheckInputs) {
        return false;
    }

    // 판독도 캡처에 보이게 한다.
    window.curves.At(SelfCheckChart).Chart()->SetReadoutX(SelfCheckReadout);
    if (!SelectKey(window.curves.EditorAt(0), allocator)) {
        return false;
    }

    return context.drawFrames.Execute() && AllDrawn(window.curves) &&
           (!context.capture.IsBound() || context.capture.Execute("ControlPatchCurves.ppm"));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
