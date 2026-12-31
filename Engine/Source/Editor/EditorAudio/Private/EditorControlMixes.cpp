#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorControlMixes.h"

#include "EditorAssetRead.h"
#include "EditorAudioLog.h"
#include "SoundPreviewPlayer.h"
#include "TryoutAudio.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/Modulation/ControlMix.generated.h>
#include <AudioAssets/Modulation/ControlMix.h>
#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/Modulation/ControlModulator.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellTryoutHost.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// 에디터의 컨트롤 믹스 미리듣기다(Docs/Design/AudioSystem 3.60c.4절).
namespace rocks::editor {

namespace {

constexpr TextLiteral ActivateFailedText =
    Loc("ControlMixEditor.ActivateFailed", "{Name} could not be activated");
constexpr TextLiteral DeactivateFailedText =
    Loc("ControlMixEditor.DeactivateFailed", "{Name} could not be deactivated");
constexpr TextLiteral DeactivateAllFailedText =
    Loc("ControlMixEditor.DeactivateAllFailed", "The control mixes could not be deactivated");
constexpr TextLiteral NoDeviceText =
    Loc("ControlMixEditor.NoDevice", "There is no audio output device");

// 믹스를 고쳤을 때 단계마다 자기 attack으로 옮긴다(UE UpdateMix의 기본값).
constexpr float KeepStageFade = -1.0f;

// id의 대표 에셋이다. 패키지가 열려 있어야 한다.
Result<ObjectHandle> AssetOf(EditorPackageSet& packages, AssetId id) noexcept {
    const EditorPackageInfo* info = packages.Find(id);
    return info != nullptr ? packages.Registry().FindChild(packages.Access(), info->package, "")
                           : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
}

// 열린 패키지의 T 에셋이 지금 값으로 만든 스냅숏이다.
template <class T, class Ref>
Result<Ref> MakeOpenSnapshot(EditorPackageSet& packages, AssetId id,
                             Allocator& allocator) noexcept {
    using Made = Result<Ref>;
    auto asset = AssetOf(packages, id);
    if (!asset) {
        return Made::Failure(asset.Error());
    }

    auto value = ReadAs<T>(packages.Registry(), packages.Access(), asset.Value());
    if (!value) {
        return Made::Failure(value.Error());
    }

    return value.Value() != nullptr
               ? value.Value()->MakeRef(allocator, packages.Registry(), packages.Access())
               : Made::Failure(ErrorCode::TypeMismatch);
}

// 닫힌 패키지는 읽는 동안만 연다.
template <class T, class Ref>
Result<Ref> MakeSnapshot(EditorPackageSet& packages, AssetId id, Allocator& allocator) noexcept {
    using Made = Result<Ref>;
    if (packages.Find(id) != nullptr) {
        return MakeOpenSnapshot<T, Ref>(packages, id, allocator);
    }

    Array<AssetId> before(allocator);
    for (usize at = 0; at < packages.Count(); ++at) {
        if (auto pushed = before.TryPushBack(packages.At(at).id); !pushed) {
            return Made::Failure(pushed.Error());
        }
    }

    if (auto opened = packages.Open(id); !opened) {
        return Made::Failure(opened.Error());
    }

    auto made = MakeOpenSnapshot<T, Ref>(packages, id, allocator);
    if (auto closed = packages.CloseTemporary(before.View()); !closed) {
        Log::Error(LogEditorAudio,
                   "The packages opened to read {Asset} could not be closed ({Error})", id,
                   ErrorCodeName(closed.Error()));
        return Made::Failure(closed.Error());
    }

    return made;
}

// 두 엔진의 결과를 하나로 모은다. retry는 다음 프레임에 다시 하면 될 수도 있는지다: Tryout이 다른
// 일을 하는 중(Busy)이거나 이번 묶음의 명령이 찼다(CapacityExceeded).
Result<void> Combine(Result<void>&& preview, Result<void>&& tryout, bool& retry) noexcept {
    const auto passing = [](const Result<void>& result) noexcept {
        return !result &&
               (result.Error() == ErrorCode::Busy || result.Error() == ErrorCode::CapacityExceeded);
    };
    retry = passing(preview) || passing(tryout);
    return preview ? Move(tryout) : Move(preview);
}

bool IsKnown(const EditorPackageSet& packages, AssetId id) noexcept {
    const AssetIndex* index = packages.Index();
    return packages.Find(id) != nullptr || (index != nullptr && index->FindById(id));
}

} // namespace

EditorControlMixes::EditorControlMixes(Allocator& allocator) noexcept
    : allocator_(allocator), edited_(allocator), applied_(allocator) {
}

EditorControlMixes::~EditorControlMixes() noexcept {
    Detach();
}

void EditorControlMixes::Attach(const Shell& shell) noexcept {
    extensions_ = &shell.extensions;
    notifications_ = &shell.notifications;
    player_ = &shell.player;
    tryout_ = &shell.tryout;
    tryout_->SetStartHandler(Delegate<void(AudioEngineSubsystem&)>::CreateLambda(
        [this](AudioEngineSubsystem& audio) noexcept { OnTryoutStarted(audio); }));
}

void EditorControlMixes::Detach() noexcept {
    CloseSession();
    if (tryout_ != nullptr) {
        tryout_->SetStartHandler({});
    }

    extensions_ = nullptr;
    notifications_ = nullptr;
    player_ = nullptr;
    tryout_ = nullptr;
}

void EditorControlMixes::CloseSession() noexcept {
    // 관찰자 목록은 편집 기반의 것이다. 그쪽이 먼저 사라졌으면 Registry에서도 떨어져 있다.
    if (observers_ != nullptr && registry_->GetEditObservers() == observers_) {
        observers_->Remove(*this);
    }

    observers_ = nullptr;
    registry_ = nullptr;
    packages_ = nullptr;
    edited_.Clear();
    applied_.Clear();
}

EditorAssetSession* EditorControlMixes::Session() const noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    return session != nullptr && session->IsOpen() ? session : nullptr;
}

void EditorControlMixes::Observe(EditorPackageSet& packages) noexcept {
    EditObservers* current = packages.Registry().GetEditObservers();
    if (packages_ == &packages && observers_ == current) {
        return;
    }

    registry_ = &packages.Registry();
    packages_ = &packages;
    observers_ = nullptr;
    if (current == nullptr) {
        return;
    }

    if (auto added = current->Add(*this); !added) {
        // 다음 Tick이 다시 건다.
        Log::Warning(LogEditorAudio,
                     "Edits of modulation assets could not be observed ({Error}); they are not "
                     "heard until the next attempt succeeds",
                     ErrorCodeName(added.Error()));
        return;
    }

    observers_ = current;
}

void EditorControlMixes::NoteEdited(AssetId id) noexcept {
    for (const AssetId& each : edited_) {
        if (each == id) {
            return;
        }
    }

    if (auto pushed = edited_.TryPushBack(id); !pushed) {
        Log::Warning(LogEditorAudio, "The edit of {Asset} could not be applied to sounds ({Error})",
                     id, ErrorCodeName(pushed.Error()));
    }
}

void EditorControlMixes::NoteEdited(const EditBatch& batch) noexcept {
    for (const ObjectHandle object : batch.objects) {
        auto outermost = registry_->GetOutermost(packages_->Access(), object);
        const EditorPackageInfo* info =
            outermost ? packages_->FindByPackage(outermost.Value()) : nullptr;
        if (info != nullptr) {
            NoteEdited(info->id);
        }
    }
}

void EditorControlMixes::OnBeforeEdit(const EditBatch&) noexcept {
}

void EditorControlMixes::OnAfterEdit(const EditBatch& batch) noexcept {
    NoteEdited(batch);
}

void EditorControlMixes::OnEditCancelled(const EditBatch& batch) noexcept {
    NoteEdited(batch);
}

void EditorControlMixes::OnUndoApplied(const EditBatch& batch) noexcept {
    NoteEdited(batch);
}

Result<void> EditorControlMixes::RunInTryout(const Command& command) noexcept {
    ShellTryoutHost* host = extensions_ != nullptr ? extensions_->Tryout() : nullptr;
    if (tryout_ == nullptr || tryout_->AnyAudio() == nullptr || host == nullptr) {
        return Result<void>::Success();
    }

    // 게임마다 한다. 하나가 실패해도 나머지에는 걸고 첫 오류를 돌려준다.
    Result<void> result = Result<void>::Success();
    const auto ran =
        host->RunInEverySession(Delegate<void(Engine&, const ShellTryoutSession&)>::CreateLambda(
            [this, &command, &result](Engine& engine, const ShellTryoutSession&) noexcept {
                AudioEngineSubsystem* const audio = tryout_->AudioOf(engine);
                if (audio == nullptr) {
                    return;
                }

                if (auto done = command.Execute(*audio); !done && result) {
                    result = Move(done);
                }
            }));
    // 끝내기를 요청한 세션이다. 곧 믹스와 함께 사라진다.
    if (!ran && ran.Error() != ErrorCode::NotReady) {
        return Result<void>::Failure(ran.Error());
    }

    return result;
}

Result<void> EditorControlMixes::Activate(AssetId mix) noexcept {
    return Start(mix, false);
}

Result<void> EditorControlMixes::Solo(AssetId mix) noexcept {
    return Start(mix, true);
}

Result<void> EditorControlMixes::Start(AssetId mix, bool solo) noexcept {
    EditorAssetSession* session = Session();
    if (session == nullptr) {
        Log::Warning(LogEditorAudio,
                     "{Mix} cannot be activated without an open editor asset session", mix);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    EditorPackageSet& packages = session->Packages();
    Observe(packages);
    auto made = MakeSnapshot<ControlMix, ControlMixRef>(packages, mix, allocator_);
    if (!made) {
        NotifyFailed(mix, ActivateFailedText, made.Error());
        return Result<void>::Failure(made.Error());
    }

    const ControlMixRef& snapshot = made.Value();
    const auto start = [&snapshot, solo](AudioEngineSubsystem& audio) noexcept {
        return solo ? audio.SoloControlMix(snapshot) : audio.ActivateControlMix(snapshot);
    };
    Result<void> preview = player_->StartEngine();
    if (preview) {
        preview = start(*player_->Audio());
    }

    // 한쪽이 실패해도 다른 쪽에는 건다.
    const Result<void> tryout = RunInTryout(Command::CreateLambda(start));
    if (IsActive(mix)) {
        Remember(packages, mix, {.mix = true});
    }

    if (preview && tryout) {
        return Result<void>::Success();
    }

    const ErrorCode error = preview ? tryout.Error() : preview.Error();
    NotifyFailed(mix, ActivateFailedText, error);
    return Result<void>::Failure(error);
}

void EditorControlMixes::Deactivate(AssetId mix) noexcept {
    const uint64 key = AudioObjectKey(mix);
    const auto stop = [key](AudioEngineSubsystem& audio) noexcept {
        return audio.IsControlMixActive(key) ? audio.DeactivateControlMix(key)
                                             : Result<void>::Success();
    };
    AudioEngineSubsystem* audio = player_ != nullptr ? player_->Audio() : nullptr;
    const Result<void> preview = audio != nullptr ? stop(*audio) : Result<void>::Success();
    const Result<void> tryout = RunInTryout(Command::CreateLambda(stop));
    if (!preview || !tryout) {
        NotifyFailed(mix, DeactivateFailedText, preview ? tryout.Error() : preview.Error());
    }
}

void EditorControlMixes::DeactivateAll() noexcept {
    const auto stop = [](AudioEngineSubsystem& audio) noexcept {
        return audio.DeactivateAllControlMixes();
    };
    AudioEngineSubsystem* audio = player_ != nullptr ? player_->Audio() : nullptr;
    const Result<void> preview = audio != nullptr ? stop(*audio) : Result<void>::Success();
    const Result<void> tryout = RunInTryout(Command::CreateLambda(stop));
    const ErrorCode error = !preview ? preview.Error() : !tryout ? tryout.Error() : ErrorCode::None;
    // 출력 장치가 없으면 켠 믹스도 없다.
    if (error != ErrorCode::None && error != ErrorCode::NotReady) {
        NotifyFailed(AssetId{}, DeactivateAllFailedText, error);
    }
}

bool EditorControlMixes::IsActive(AssetId mix) const noexcept {
    const uint64 key = AudioObjectKey(mix);
    const AudioEngineSubsystem* preview = player_ != nullptr ? player_->Audio() : nullptr;
    const AudioEngineSubsystem* tryout = tryout_ != nullptr ? tryout_->AnyAudio() : nullptr;
    return (preview != nullptr && preview->IsControlMixActive(key)) ||
           (tryout != nullptr && tryout->IsControlMixActive(key));
}

Text EditorControlMixes::NameOf(AssetId mix) const noexcept {
    return player_->NameOf(mix);
}

void EditorControlMixes::Tick() noexcept {
    EditorAssetSession* session = Session();
    if (session == nullptr) {
        return;
    }

    EditorPackageSet& packages = session->Packages();
    Observe(packages);
    for (const Applied& applied : applied_) {
        const bool retry = applied.retries != 0 && applied.retries < MaxRetries;
        if (retry || !SameEditorPackageContent(applied.stamp,
                                               StampEditorPackage(packages, applied.stamp.id))) {
            NoteEdited(applied.stamp.id);
        }
    }

    for (usize at = 0; at < edited_.Size(); ++at) {
        Reflect(packages, edited_[at]);
    }

    edited_.Clear();
}

void EditorControlMixes::Reflect(EditorPackageSet& packages, AssetId id) noexcept {
    Applied* applied = FindApplied(id);
    if (!IsKnown(packages, id)) {
        if (applied != nullptr) {
            HandleRemoved(id, applied->mix);
        }

        return;
    }

    bool mix = applied != nullptr && applied->mix;
    if (applied == nullptr) {
        // 고친 에셋은 열려 있다. 그 사이 닫혔으면 엔진에 넣은 적도 없으니 할 일이 없다.
        auto asset = AssetOf(packages, id);
        if (!asset) {
            return;
        }

        ObjectRegistry& registry = packages.Registry();
        auto asMix = ReadAs<ControlMix>(registry, packages.Access(), asset.Value());
        auto asModulator = ReadAs<ControlModulator>(registry, packages.Access(), asset.Value());
        mix = asMix && asMix.Value() != nullptr;
        if (!mix && (!asModulator || asModulator.Value() == nullptr)) {
            return;
        }
    }

    // 쓰는 엔진이 없으면 다음에 켜거나 재생할 때 지금 값을 읽는다.
    const bool used =
        mix ? IsActive(id) : player_->Audio() != nullptr || tryout_->Audio() != nullptr;
    if (!used) {
        Forget(id);
        return;
    }

    const Applied before = applied != nullptr ? *applied : Applied{};
    bool retry = false;
    const Result<void> done =
        mix ? ReflectMix(packages, id, retry) : ReflectModulator(packages, id, retry);
    const uint32 retries = retry ? math::Min(before.retries + 1, MaxRetries) : 0;
    // 고치는 도중의 잘못된 값이면 앞 값을 그대로 둔다. 끄는 동안 되풀이하지 않게 한 번만 남긴다.
    const bool failed =
        !done && done.Error() != ErrorCode::NotReady && (!retry || retries == MaxRetries);
    if (failed && !before.warned) {
        Log::Warning(LogEditorAudio,
                     "The edits of {Asset} could not be applied to the running sounds ({Error}); "
                     "they keep the previous values",
                     id, ErrorCodeName(done.Error()));
    }

    // 다시 할 실패는 앞의 기록을 지우지 않는다.
    Remember(packages, id,
             {.mix = mix, .warned = failed || (retry && before.warned), .retries = retries});
}

Result<void> EditorControlMixes::ReflectMix(EditorPackageSet& packages, AssetId id,
                                            bool& retry) noexcept {
    auto made = MakeSnapshot<ControlMix, ControlMixRef>(packages, id, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const ControlMixRef& snapshot = made.Value();
    const auto update = [&snapshot](AudioEngineSubsystem& audio) noexcept {
        return audio.IsControlMixActive(snapshot->key)
                   ? audio.UpdateControlMix(snapshot, KeepStageFade)
                   : Result<void>::Success();
    };
    AudioEngineSubsystem* audio = player_->Audio();
    Result<void> preview = audio != nullptr ? update(*audio) : Result<void>::Success();
    return Combine(Move(preview), RunInTryout(Command::CreateLambda(update)), retry);
}

Result<void> EditorControlMixes::ReflectModulator(EditorPackageSet& packages, AssetId id,
                                                  bool& retry) noexcept {
    auto made = MakeSnapshot<ControlModulator, ControlModulatorRef>(packages, id, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const ControlModulatorRef& snapshot = made.Value();
    // 미리듣기는 재생마다 편집 객체를 읽으므로 도는 값만 바꾼다. Tryout은 저장된 에셋을 읽으므로
    // 뒤의 재생까지 바꿔 둔다.
    AudioEngineSubsystem* audio = player_->Audio();
    Result<void> preview =
        audio != nullptr ? audio->UpdateControlModulator(snapshot) : Result<void>::Success();
    Result<void> tryout =
        RunInTryout(Command::CreateLambda([&snapshot](AudioEngineSubsystem& target) noexcept {
            return target.OverrideControlModulator(snapshot);
        }));
    return Combine(Move(preview), Move(tryout), retry);
}

void EditorControlMixes::HandleRemoved(AssetId id, bool mix) noexcept {
    if (mix) {
        Deactivate(id);
    } else {
        const uint64 key = AudioObjectKey(id);
        // 풀지 못해도 세션과 함께 사라진다.
        (void)RunInTryout(Command::CreateLambda([key](AudioEngineSubsystem& audio) noexcept {
            return audio.ClearControlModulatorOverride(key);
        }));
    }

    Forget(id);
}

void EditorControlMixes::OnTryoutStarted(AudioEngineSubsystem& audio) noexcept {
    EditorAssetSession* session = Session();
    if (session == nullptr) {
        return;
    }

    EditorPackageSet& packages = session->Packages();
    ObjectRegistry& registry = packages.Registry();
    for (usize at = 0; at < packages.Count(); ++at) {
        const EditorPackageInfo& info = packages.At(at);
        // 저장한 적 없는 에셋은 Tryout이 읽을 수 없다. 켤 때 스냅숏으로 함께 간다.
        if (!info.dirty || info.unsaved) {
            continue;
        }

        const AssetId id = info.id;
        auto asset = AssetOf(packages, id);
        auto modulator = asset
                             ? ReadAs<ControlModulator>(registry, packages.Access(), asset.Value())
                             : Result<const ControlModulator*>::Success(nullptr);
        if (!modulator || modulator.Value() == nullptr) {
            continue;
        }

        auto made = modulator.Value()->MakeRef(allocator_, registry, packages.Access());
        const Result<void> done = made ? audio.OverrideControlModulator(made.Value())
                                       : Result<void>::Failure(made.Error());
        const bool failed = !done && done.Error() != ErrorCode::NotReady;
        if (failed) {
            Log::Warning(LogEditorAudio,
                         "The unsaved edits of {Asset} could not be applied to Tryout ({Error}); "
                         "it uses the saved values",
                         id, ErrorCodeName(done.Error()));
        }

        Remember(packages, id, {.warned = failed});
    }
}

EditorControlMixes::Applied* EditorControlMixes::FindApplied(AssetId id) noexcept {
    for (Applied& applied : applied_) {
        if (applied.stamp.id == id) {
            return &applied;
        }
    }

    return nullptr;
}

void EditorControlMixes::Remember(const EditorPackageSet& packages, AssetId id,
                                  const Applied& state) noexcept {
    Applied next = state;
    next.stamp = StampEditorPackage(packages, id);
    if (Applied* applied = FindApplied(id)) {
        *applied = next;
        return;
    }

    if (auto pushed = applied_.TryPushBack(next); !pushed) {
        // 이 에셋을 버리거나 지운 것을 알아채지 못한다. 고치는 것은 계속 반영된다.
        Log::Warning(LogEditorAudio, "The state of {Asset} could not be recorded ({Error})", id,
                     ErrorCodeName(pushed.Error()));
    }
}

void EditorControlMixes::Forget(AssetId id) noexcept {
    for (usize at = 0; at < applied_.Size(); ++at) {
        if (applied_[at].stamp.id == id) {
            (void)applied_.TryRemoveAt(at);
            return;
        }
    }
}

void EditorControlMixes::NotifyFailed(AssetId mix, TextLiteral title, ErrorCode error) noexcept {
    Log::Warning(LogEditorAudio, "The control mix command for {Mix} failed ({Error})", mix,
                 ErrorCodeName(error));
    ui::NotificationInfo info(allocator_);
    // 쓰지 않는 인자는 오류다.
    info.text = mix.IsNull() ? Text(title) : Text::Format(title, {{"Name", player_->NameOf(mix)}});
    info.subText =
        error == ErrorCode::NotReady ? Text(NoDeviceText) : Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_->AddShowLogLink(info);
    (void)notifications_->Add(Move(info));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
