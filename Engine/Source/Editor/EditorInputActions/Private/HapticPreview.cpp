#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "HapticPreview.h"

#include "EditorInputActionsLog.h"
#include "InputActionAssets.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <InputActions/InputAssetAccess.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr double NanosecondsPerSecond = 1e9;

constexpr TextLiteral FailedText = Loc("InputEditor.Haptic.Failed", "{Name} could not be played");
constexpr TextLiteral NoGamepadText =
    Loc("InputEditor.Haptic.NoGamepad", "Connect a gamepad to play the haptic effect.");
constexpr TextLiteral UnsupportedText =
    Loc("InputEditor.Haptic.Unsupported", "This gamepad or platform has no vibration.");
constexpr TextLiteral TryoutText =
    Loc("InputEditor.Haptic.Tryout", "The Tryout is using the gamepad. Stop it first.");
constexpr TextLiteral ErrorText = Loc("InputEditor.Haptic.Error", "Reason: {Error}");

Text ErrorReason(ErrorCode error) noexcept {
    return Text::Format(Text(ErrorText), {{"Error", Text::FromValue(ErrorCodeName(error))}});
}

// HapticPreviewPlayer::Play가 실패한 까닭이다.
Text PlayReason(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::NotFound:
        return Text(NoGamepadText);
    case ErrorCode::Unsupported:
    case ErrorCode::DependencyFailed:
        return Text(UnsupportedText);
    default:
        return ErrorReason(error);
    }
}

} // namespace

HapticPreview::HapticPreview(Allocator& allocator, SharedPtr<InputGamepadLink> link) noexcept
    : allocator_(allocator), player_(allocator, Move(link)) {
}

void HapticPreview::Attach(ShellExtensions& extensions,
                           EditorNotifications& notifications) noexcept {
    extensions_ = &extensions;
    notifications_ = &notifications;
}

void HapticPreview::Detach() noexcept {
    Stop();
    extensions_ = nullptr;
    notifications_ = nullptr;
    isTryoutRunning_ = false;
}

void HapticPreview::Play(AssetId effect) noexcept {
    // 실패해도 앞의 효과가 이어지지 않는다.
    Stop();
    if (isTryoutRunning_) {
        Report(effect, ErrorCode::Busy, Text(TryoutText));
        return;
    }

    input::HapticEffect values(allocator_);
    if (const Result<void> loaded = Load(effect, values); !loaded) {
        Report(effect, loaded.Error(), ErrorReason(loaded.Error()));
        return;
    }

    if (const Result<void> played = player_.Play(values); !played) {
        Report(effect, played.Error(), PlayReason(played.Error()));
    }
}

Result<void> HapticPreview::Load(AssetId effect, input::HapticEffect& values) noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    EditorPackageSet& packages = session->Packages();
    // 이미 열렸으면 고친 값이 그대로 온다.
    const Result<ObjectHandle> object =
        OpenAssetObject(packages, effect, ObjectTypeIdOf<input::HapticEffectAsset>());
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    Result<void> copied =
        input::CopyHapticEffect(packages.Registry(), packages.Access(), object.Value(), values);
    // IsPlaying이 에셋 id로 견준다.
    values.id = effect.value;
    return copied;
}

void HapticPreview::Stop() noexcept {
    player_.Stop();
    lastTick_ = 0;
}

void HapticPreview::Toggle(AssetId effect) noexcept {
    if (IsPlaying(effect)) {
        Stop();
    } else {
        Play(effect);
    }
}

void HapticPreview::Tick(uint64 nowNanoseconds) noexcept {
    if (!player_.IsPlaying()) {
        return;
    }

    const double seconds =
        lastTick_ != 0 && nowNanoseconds > lastTick_
            ? static_cast<double>(nowNanoseconds - lastTick_) / NanosecondsPerSecond
            : 0.0;
    lastTick_ = nowNanoseconds;
    player_.Update(seconds);
    if (!player_.IsPlaying()) {
        lastTick_ = 0;
    }
}

void HapticPreview::SetForeground(bool isForeground) noexcept {
    if (!isForeground) {
        Stop();
    }
}

void HapticPreview::SetTryoutRunning(bool isRunning) noexcept {
    isTryoutRunning_ = isRunning;
    if (isRunning) {
        Stop();
    }
}

void HapticPreview::Report(AssetId effect, ErrorCode error, const Text& reason) noexcept {
    Log::Warning(LogEditorInputActions, "The haptic effect {Asset} could not be played ({Error})",
                 effect, ErrorCodeName(error));
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (notifications_ == nullptr || session == nullptr || !session->IsOpen()) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text::Format(Text(FailedText), {{"Name", AssetNameText(*session, effect)}});
    info.subText = reason.Clone();
    info.defaultState = ui::NotificationCompletionState::Fail;
    // 띄우지 못하면 Add가 원인을 남긴다.
    (void)notifications_->Add(Move(info));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
