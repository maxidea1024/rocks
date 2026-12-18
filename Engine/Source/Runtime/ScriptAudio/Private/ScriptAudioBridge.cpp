#include <ScriptAudio/ScriptAudioBridge.h>

#include <AssetRuntime/AssetManager.h>
#include <AudioAssets/SoundSource.generated.h>
#include <AudioAssets/SoundSource.h>
#include <AudioAssets/SoundSourceRef.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <Platform/Memory.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptAudioSystem.generated.h>
#include <ScriptWorld/ScriptAudioSystem.h>
#include <SparksVm/VmHost.h>
#include <World/World.h>
#include "ScriptAudioAllocator.h"
#include "ScriptAudioLog.h"

// Sparks 오디오 bridge 구현이다(Docs/Design/ScriptRuntime/26-EI5f.ko.md 30.1절 f-D2–D6).
namespace rocks {

namespace {

// host 정의 함수 하나의 선언이다: 주인 schema 타입, ID, 로그 이름, bridge가 구현하는 서술자.
struct AudioFunction {
    StringView name;
    StringView member;
    StringView descriptor;
    StringView signature;
};

// 서술자(SparksVm 6a절): 수신자 `x` Ref, 사운드 에셋 값 `x` Ref, 위치 `v3` Scalar 3(f64), 결과
// `?<x>` Ref·`b` Scalar·`void`.
constexpr AudioFunction AudioFunctions[] = {
    {"World.Audio.Play2D", "Play2D", "x,x>void", "(sound: SoundAsset)"},
    {"World.Audio.PlayAt", "PlayAt", "x,x,v3>void", "(sound: SoundAsset, location: vec3)"},
    {"World.Audio.StartLoop", "StartLoop", "x,x>?<x>", "(sound: SoundAsset): LoopHandle?"},
    {"LoopHandle.IsPlaying", "IsPlaying", "x>b", "(): bool"},
    {"LoopHandle.Stop", "Stop", "x>void", "()"},
    {"LoopHandle.Pause", "Pause", "x>void", "()"},
    {"LoopHandle.Resume", "Resume", "x>void", "()"},
    {"LoopHandle.IsPaused", "IsPaused", "x>b", "(): bool"},
};

// 창 자리다: Ref 0 수신자, 1 사운드. PlayAt의 Scalar 0–2가 위치다.
constexpr usize SoundRef = 1;
constexpr usize PlayRefs = 2;
constexpr usize LocationScalars = 3;
// 유지 자원 칸 번호의 칸 bit 수다(번호 = 세대 << 칸 bit | 칸 — ScriptAudioMaxLoops가 들어간다).
constexpr uint32 LoopSlotBits = 16;
constexpr uint64 LoopSlotMask = (uint64(1) << LoopSlotBits) - 1;
// 칸 세대의 폭이다(24비트 — 0을 건너뛴다).
constexpr uint32 LoopGenerationMask = (uint32(1) << 24) - 1;
static_assert(ScriptAudioMaxLoops <= (uint32(1) << LoopSlotBits),
              "loop slots must fit their bit field");
// Warning 원인 문장의 크기다.
constexpr usize ReasonBytes = 160;

uint32 NextLoopGeneration(uint32 generation) noexcept {
    const uint32 next = (generation + 1) & LoopGenerationMask;
    return next == 0 ? 1 : next;
}

} // namespace

ScriptAudioBridge::ScriptAudioBridge(ScriptAssetBridge& assets) noexcept
    : assets_(&assets), loops_(detail::ScriptAudioAllocator()) {
}

ScriptSessionExtension ScriptAudioBridge::Extension() noexcept {
    return ScriptSessionExtension{ExtensionName, this, &ScriptAudioBridge::Install};
}

Result<void> ScriptAudioBridge::Install(void* context, ScriptSession& session,
                                        ScriptRuntime& runtime,
                                        StringBuilderBase& reason) noexcept {
    ScriptAudioBridge& bridge = *static_cast<ScriptAudioBridge*>(context);
    if (bridge.session_ != nullptr && bridge.session_ != &session) {
        Log::Error(LogScriptAudio,
                   "Script audio bridge refused a second script session (one bridge serves one "
                   "session)");
        reason.Append("the script audio bridge already serves another script session");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 사운드 값의 lease는 에셋 bridge가 쥔다(f-D6 — 같은 session에 먼저 install).
    if (bridge.assets_->Session() != &session) {
        reason.Append("the script audio bridge needs the script asset bridge installed first in "
                      "the same session");
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    const TypeId system = TypeIdOf<ScriptAudioSystem>();
    const TypeId loop = ScriptAudioLoopHandleTypeId;
    const struct {
        TypeId owner;
        Guid id;
        Function function;
    } definitions[] = {
        {system, ScriptAudioPlay2DFunctionId, Function::Play2D},
        {system, ScriptAudioPlayAtFunctionId, Function::PlayAt},
        {system, ScriptAudioStartLoopFunctionId, Function::StartLoop},
        {loop, ScriptAudioIsPlayingFunctionId, Function::IsPlaying},
        {loop, ScriptAudioStopFunctionId, Function::Stop},
        {loop, ScriptAudioPauseFunctionId, Function::Pause},
        {loop, ScriptAudioResumeFunctionId, Function::Resume},
        {loop, ScriptAudioIsPausedFunctionId, Function::IsPaused},
    };
    for (const auto& definition : definitions) {
        ScriptHostFunctionDesc desc;
        desc.owner = definition.owner;
        desc.id = definition.id;
        desc.name = AudioFunctions[static_cast<usize>(definition.function)].name;
        desc.context = &bridge;
        desc.bind = &ScriptAudioBridge::Bind;
        desc.call = &ScriptAudioBridge::Call;
        if (auto defined = runtime.DefineHostFunction(desc); !defined) {
            reason.AppendFormat("the host function '{}' could not be defined ({})", desc.name,
                                ErrorCodeName(defined.Error()));
            return defined;
        }
    }

    ScriptHostValueOps ops;
    ops.release = &ScriptAudioBridge::ReleaseLoop;
    if (auto registered = runtime.RegisterHostValueKind(
            ScriptHostValueKind::AudioLoop, &ScriptAudioBridge::IsLoopAlive, &bridge, ops);
        !registered) {
        reason.AppendFormat("the audio loop host value kind could not be registered ({})",
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    // 다시 묶기(같은 session의 다음 World)는 옛 World의 칸을 버린다 — VM이 끝난 session의 유지
    // 자원을 이미 놓았고, 옛 World의 재생은 그 World와 함께 끝났다.
    bridge.loops_.Clear();
    bridge.liveLoops_ = 0;
    bridge.session_ = &session;
    return Result<void>::Success();
}

Result<uint64> ScriptAudioBridge::Bind(void*, StringView name, StringView descriptor,
                                       TypeId typeArgument, StringBuilderBase& reason) noexcept {
    // 참조 이름은 schema 타입 이름 + 멤버다(링크가 주인·ID로 이미 골랐다 — 멤버만 대조한다).
    StringView member = name;
    for (usize at = name.ByteCount(); at > 0; --at) {
        if (name.Data()[at - 1] == '.') {
            member = name.SliceBytes(at, name.ByteCount() - at);
            break;
        }
    }

    for (usize index = 0; index < sizeof(AudioFunctions) / sizeof(AudioFunctions[0]); ++index) {
        const AudioFunction& function = AudioFunctions[index];
        if (function.member != member) {
            continue;
        }

        if (typeArgument != TypeId{}) {
            reason.AppendFormat("'{}' takes no type argument", name);
            return Result<uint64>::Failure(ErrorCode::InvalidArgument);
        }

        if (descriptor != function.descriptor) {
            reason.AppendFormat("'{}' is declared as '{}', but the bridge implements '{}' {}", name,
                                descriptor, function.descriptor, function.signature);
            return Result<uint64>::Failure(ErrorCode::TypeMismatch);
        }

        return Result<uint64>::Success(index);
    }

    reason.AppendFormat("the script audio bridge has no host function named '{}'", name);
    return Result<uint64>::Failure(ErrorCode::NotFound);
}

sparks::VmFaultKind ScriptAudioBridge::Call(void* context, uint64 function,
                                            sparks::VmHostCall& call) noexcept {
    ScriptAudioBridge& bridge = *static_cast<ScriptAudioBridge*>(context);
    if (bridge.session_ == nullptr ||
        function >= sizeof(AudioFunctions) / sizeof(AudioFunctions[0])) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 정했다 — 계약 위반
    }

    const Function kind = static_cast<Function>(function);
    switch (kind) {
    case Function::Play2D:
    case Function::PlayAt:
    case Function::StartLoop:
        return bridge.CallPlay(kind, call);
    case Function::IsPlaying:
    case Function::Stop:
    case Function::Pause:
    case Function::Resume:
    case Function::IsPaused:
        return bridge.CallLoop(kind, call);
    }

    return sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind ScriptAudioBridge::CallPlay(Function function,
                                                sparks::VmHostCall& call) noexcept {
    const StringView name = AudioFunctions[static_cast<usize>(function)].name;
    const bool at = function == Function::PlayAt;
    const bool loop = function == Function::StartLoop;
    if (call.Refs().Size() < PlayRefs || (at && call.Scalars().Size() < LocationScalars)) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    // 결과 창이 인자 창과 겹치므로 인자를 먼저 읽는다.
    const uint64 value = call.Refs()[SoundRef];
    Vec3d location;
    if (at) {
        location.x = platform::BitCast<double>(call.Scalars()[0]);
        location.y = platform::BitCast<double>(call.Scalars()[1]);
        location.z = platform::BitCast<double>(call.Scalars()[2]);
    }

    if (loop) {
        call.Refs()[0] = 0;
    }

    if (value == 0) {
        // 비 Optional 매개변수라 컴파일러가 막는다.
        Log::Error(LogScriptAudio, "Sparks '{Function}' received a null sound; the call faults",
                   name);
        return sparks::VmFaultKind::ContractViolation;
    }

    StringBuilder<ReasonBytes> why(detail::ScriptAudioAllocator());
    SoundSourceRef sound;
    sparks::VmFaultKind fault = sparks::VmFaultKind::None;
    if (!SnapshotOf(value, sound, why, fault)) {
        if (fault == sparks::VmFaultKind::None) {
            Fail(name, why.View());
        }

        return fault;
    }

    AudioWorldSubsystem* audio = WorldAudio();
    if (audio == nullptr) {
        Fail(name, "the script session is not bound to a World with an audio world subsystem");
        return sparks::VmFaultKind::None;
    }

    // 칸을 먼저 잡는다(재생을 시작한 뒤 기록을 못 하면 멈출 길이 없다).
    Result<uint64> taken = Result<uint64>::Success(0);
    if (loop) {
        taken = TakeLoop(PlaybackHandle{});
        if (!taken) {
            Fail(name, taken.Error() == ErrorCode::CapacityExceeded
                           ? StringView("too many audio loops are held by scripts")
                           : StringView("out of memory"));
            return sparks::VmFaultKind::None;
        }
    }

    auto played = at ? audio->PlayAt(sound, location) : audio->Play2D(sound);
    if (!played) {
        if (loop) {
            DropLoop(*FindLoop(taken.Value()));
        }

        why.Clear();
        why.AppendFormat("the World refused to play it ({})", ErrorCodeName(played.Error()));
        Fail(name, why.View());
        return sparks::VmFaultKind::None;
    }

    if (loop) {
        FindLoop(taken.Value())->playback = played.Value();
        call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::AudioLoop, taken.Value());
    }

    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptAudioBridge::CallLoop(Function function,
                                                sparks::VmHostCall& call) noexcept {
    const bool query = function == Function::IsPlaying || function == Function::IsPaused;
    if (call.Refs().Size() < 1 || (query && call.Scalars().Size() < 1)) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    const uint64 receiver = call.Refs()[0];
    if (ScriptHostValueKindOf(receiver) != ScriptHostValueKind::AudioLoop) {
        Log::Error(LogScriptAudio,
                   "Sparks '{Function}' got a receiver ({Value}) that is not an audio loop; the "
                   "call faults",
                   AudioFunctions[static_cast<usize>(function)].name, receiver);
        return sparks::VmFaultKind::ContractViolation;
    }

    // 놓은 값·World가 없는 값은 재생하지 않는다(질의는 거짓, 그 밖은 할 일 없음).
    const LoopHold* hold = FindLoop(ScriptHostValueIndexOf(receiver));
    AudioWorldSubsystem* audio = hold != nullptr ? WorldAudio() : nullptr;
    if (function == Function::IsPlaying) {
        const PlaybackStatus status =
            audio != nullptr ? audio->Status(hold->playback) : PlaybackStatus::Finished;
        call.Scalars()[0] =
            status == PlaybackStatus::Pending || status == PlaybackStatus::Playing ? 1 : 0;
        return sparks::VmFaultKind::None;
    }

    if (function == Function::IsPaused) {
        call.Scalars()[0] = audio != nullptr && audio->IsPlaybackPaused(hold->playback) ? 1 : 0;
        return sparks::VmFaultKind::None;
    }

    // 엔진 오디오 subsystem이 없으면 재생이 빈 handle이다 — 할 일 없음이다(30.5절 f3-D1).
    if (audio == nullptr || !hold->playback.IsValid()) {
        return sparks::VmFaultKind::None;
    }

    if (function == Function::Stop) {
        if (auto stopped = audio->Stop(hold->playback); !stopped) {
            Log::Warning(LogScriptAudio, "Sparks audio loop could not be stopped ({Error})",
                         ErrorCodeName(stopped.Error()));
        }

        return sparks::VmFaultKind::None;
    }

    // Pause·Resume(30.5절 f3-D1 — 재생별 일시정지).
    const bool paused = function == Function::Pause;
    if (auto set = audio->SetPlaybackPaused(hold->playback, paused); !set) {
        Log::Warning(LogScriptAudio, "Sparks audio loop could not be {Action} ({Error})",
                     paused ? StringView("paused") : StringView("resumed"),
                     ErrorCodeName(set.Error()));
    }

    return sparks::VmFaultKind::None;
}

bool ScriptAudioBridge::SnapshotOf(uint64 value, SoundSourceRef& out, StringBuilderBase& why,
                                   sparks::VmFaultKind& fault) noexcept {
    const AssetLease* lease = assets_->LeaseOf(value);
    const AssetId asset = assets_->AssetOf(value);
    if (lease == nullptr && asset.IsNull()) {
        Log::Error(LogScriptAudio,
                   "Sparks audio call received a sound value the script asset bridge does not "
                   "hold; the call faults");
        fault = sparks::VmFaultKind::ContractViolation;
        return false;
    }

    if (lease == nullptr) {
        // 하드 리터럴의 해석 실패다(원인은 에셋 bridge의 Error 로그 — 25장 29.32절 c4-D5).
        why.Append("the sound asset is not resident");
        return false;
    }

    AssetManager* manager = assets_->Assets();
    if (manager == nullptr) {
        why.Append("the script asset bridge has no AssetManager");
        return false;
    }

    bool sound = false;
    Result<SoundSourceRef> made = Result<SoundSourceRef>::Failure(ErrorCode::NotFound);
    auto opened = manager->With(*lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager->Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        auto borrowed = registry.Resolve<SoundSource>(access, object);
        if (!borrowed) {
            return;
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return;
        }

        sound = true;
        made = pointer.Value()->MakePlayable(detail::ScriptAudioAllocator(), registry, access);
    });
    if (!opened) {
        why.AppendFormat("the sound asset could not be opened ({})", ErrorCodeName(opened.Error()));
        return false;
    }

    if (!sound) {
        why.Append("the asset is not a sound source");
        return false;
    }

    if (!made) {
        why.AppendFormat("the sound has no playable data ({})", ErrorCodeName(made.Error()));
        return false;
    }

    out = Move(made.Value());
    return true;
}

AudioWorldSubsystem* ScriptAudioBridge::WorldAudio() const noexcept {
    World* world = session_ != nullptr ? session_->BoundWorld() : nullptr;
    return world != nullptr ? world->GetSubsystem<AudioWorldSubsystem>() : nullptr;
}

void ScriptAudioBridge::Fail(StringView function, StringView why) noexcept {
    Log::Warning(LogScriptAudio, "Sparks '{Function}' could not play: {Reason}", function, why);
    ++playFailures_;
}

Result<uint64> ScriptAudioBridge::TakeLoop(PlaybackHandle playback) noexcept {
    usize slot = loops_.Size();
    for (usize at = 0; at < loops_.Size(); ++at) {
        if (!loops_[at].live) {
            slot = at;
            break;
        }
    }

    if (slot == loops_.Size()) {
        if (loops_.Size() >= ScriptAudioMaxLoops) {
            return Result<uint64>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto pushed = loops_.TryPushBack(LoopHold{}); !pushed) {
            return Result<uint64>::Failure(pushed.Error());
        }
    }

    LoopHold& hold = loops_[slot];
    hold.playback = playback;
    hold.live = true;
    ++liveLoops_;
    return Result<uint64>::Success((uint64(hold.generation) << LoopSlotBits) | slot);
}

ScriptAudioBridge::LoopHold* ScriptAudioBridge::FindLoop(uint64 index) noexcept {
    const usize slot = static_cast<usize>(index & LoopSlotMask);
    const uint64 generation = index >> LoopSlotBits;
    if (slot >= loops_.Size() || !loops_[slot].live || loops_[slot].generation != generation) {
        return nullptr;
    }

    return &loops_[slot];
}

void ScriptAudioBridge::DropLoop(LoopHold& hold) noexcept {
    hold.live = false;
    hold.playback = PlaybackHandle{};
    hold.generation = NextLoopGeneration(hold.generation);
    --liveLoops_;
}

bool ScriptAudioBridge::IsLoopAlive(void* context, uint64 index) noexcept {
    return static_cast<ScriptAudioBridge*>(context)->FindLoop(index) != nullptr;
}

void ScriptAudioBridge::ReleaseLoop(void* context, uint64 index) noexcept {
    ScriptAudioBridge& bridge = *static_cast<ScriptAudioBridge*>(context);
    LoopHold* hold = bridge.FindLoop(index);
    if (hold == nullptr) {
        return; // 이미 놓은 번호(계약 — 받는다)
    }

    const PlaybackHandle playback = hold->playback;
    bridge.DropLoop(*hold);
    // World가 이미 끝났으면 그 재생도 함께 끝났다. 끝난·낡은 handle의 Stop은 아무 일도 하지 않는다
    // (f-D5).
    AudioWorldSubsystem* audio = bridge.WorldAudio();
    if (audio == nullptr || !playback.IsValid()) {
        return; // 엔진 오디오 subsystem 없음의 빈 handle이다(할 일 없음)
    }

    if (auto stopped = audio->Stop(playback); !stopped) {
        Log::Warning(LogScriptAudio, "Sparks audio loop could not be stopped on release ({Error})",
                     ErrorCodeName(stopped.Error()));
    }
}

} // namespace rocks
