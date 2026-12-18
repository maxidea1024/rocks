#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EngineAudio/AudioPlayback.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/VmHost.h>

namespace rocks {

class AudioWorldSubsystem;
class ScriptAssetBridge;
class ScriptRuntime;
class SoundSourceRef;

// `World.Audio`(schema 타입 `AudioSystem`) 함수의 schema ID다(Docs/Design/ScriptRuntime/
// 26-EI5f.ko.md 30.1절 f-D2):
//   Play2D(sound: SoundAsset)                    — oneShot
//   PlayAt(sound: SoundAsset, location: vec3)    — oneShot
//   StartLoop(sound: SoundAsset): LoopHandle?    — effects: acquire
inline constexpr Guid ScriptAudioPlay2DFunctionId{0x53415544ull, 0x504c324401ull};
inline constexpr Guid ScriptAudioPlayAtFunctionId{0x53415544ull, 0x504c415401ull};
inline constexpr Guid ScriptAudioStartLoopFunctionId{0x53415544ull, 0x534c4f5001ull};
// 결과 타입 `LoopHandle`의 schema ID다(schema `held` 객체 타입 — 엔진 클래스가 없는 host 값
// 타입이다, f-D2). 그 함수의 schema ID다(f-D5, 일시정지는 30.5절 f3-D1):
//   IsPlaying(): bool   — pure
//   Stop()
//   Pause()
//   Resume()
//   IsPaused(): bool    — pure
inline constexpr Guid ScriptAudioLoopHandleTypeId{0x53415544ull, 0x4c4f4f5001ull};
inline constexpr Guid ScriptAudioIsPlayingFunctionId{0x53415544ull, 0x4953504c01ull};
inline constexpr Guid ScriptAudioStopFunctionId{0x53415544ull, 0x53544f5001ull};
inline constexpr Guid ScriptAudioPauseFunctionId{0x53415544ull, 0x5041555301ull};
inline constexpr Guid ScriptAudioResumeFunctionId{0x53415544ull, 0x5245535501ull};
inline constexpr Guid ScriptAudioIsPausedFunctionId{0x53415544ull, 0x4953504101ull};
// 동시에 쥘 수 있는 loop 유지 자원 수 상한이다(f-D4 — 엔진 재생 표 MaxPlaybacks와 같다. 넘는
// 획득은 null과 Warning).
inline constexpr uint32 ScriptAudioMaxLoops = 1024;

// Sparks 오디오 bridge다(Docs/Design/ScriptRuntime/26-EI5f.ko.md 30.1절 — 오디오 문서 AU3b):
// ScriptSession 하나의 확장으로 runtime에 `World.Audio`의 host 정의 엔진 함수와 유지 자원 host 값
// 종류 `LoopHandle`을 넣는다. 재생은 묶인 World의 AudioWorldSubsystem 소유다(World가 끝나면 함께
// 끝난다).
// - `Play2D(sound)`·`PlayAt(sound, location)`: 일회성 재생이다(UE PlaySound2D·
//   PlaySoundAtLocation — location은 world 위치 cm).
// - `StartLoop(sound)`: 2D 재생을 시작하고 `LoopHandle`을 돌려준다(UE SpawnSound2D). 값이 끝나면
//   (블록 끝·필드 덮어쓰기·소유 instance 비활성·파괴) fade-stop한다. 반복 여부는 사운드 설정을
//   따른다(반복이 아니면 한 번 재생하고 끝난다).
// - `LoopHandle.IsPlaying()`: 재생 대기·재생 중이면 참(멈춰도 참 — UE와 같다). `LoopHandle.Stop()`:
//   지금 fade-stop한다. `Pause()`·`Resume()`: 그 재생만 멈추고 잇는다(UE UAudioComponent::
//   SetPaused — 30.5절). `IsPaused()`: 멈춤 요청 값이다(scene 일시정지는 들어가지 않는다).
// 사운드 값은 에셋 bridge가 쥔 lease의 SoundSource에서 재생마다 스냅숏(MakePlayable)을 만든다.
// 실패(상주 아님·PCM 없음·World·AudioWorldSubsystem 없음·재생 거부·칸 상한)는 원인 Warning 한
// 줄이고, `StartLoop`은 null이다. 엔진 오디오가 없는 실행(서버·`--no-sound`)은 실패가 아니다:
// 일회성은 아무 일도 하지 않고 `StartLoop`은 유효한 값(IsPlaying 거짓)을 준다.
//
// 사용 예:
//   ScriptAssetBridge assets(&assetManager);
//   ScriptAudioBridge audio(assets);
//   (void)session.AddExtension(assets.Extension());   // 에셋 bridge 먼저
//   (void)session.AddExtension(audio.Extension());    // session BindWorld 전에
//
// 사용 예(Sparks):
//   class Engine : Actor {
//       var Hum: LoopHandle? = null;
//       on Enable() { Hum = World.Audio.StartLoop(Asset("/Game/Audio/Hum")); }
//       fn Explode() { World.Audio.PlayAt(Asset("/Game/Audio/Boom"), Owner.Location); }
//   }
//
// 수명: 에셋 bridge와 이 bridge는 session보다 오래 산다. 한 bridge는 session 하나 전용이다(다른
// session의 install은 InvalidArgument — 같은 session의 다시 묶기는 된다). 스레드: session과 같은
// 게임 스레드 전용이다.
class ROCKS_SCRIPTAUDIO_API ScriptAudioBridge final {
public:
    // session 확장 이름이다(ScriptSessionExtension::name).
    static constexpr StringView ExtensionName = "ScriptAudio";

    // assets는 같은 session에 먼저 install해야 한다(아니면 install이 DependencyFailed — f-D6).
    explicit ScriptAudioBridge(ScriptAssetBridge& assets) noexcept;
    ScriptAudioBridge(const ScriptAudioBridge&) = delete;
    ScriptAudioBridge& operator=(const ScriptAudioBridge&) = delete;

    // ScriptSession::AddExtension에 넘길 확장이다(context = 이 bridge).
    ScriptSessionExtension Extension() noexcept;

    // install한 session이다(아직 없으면 null).
    ScriptSession* Session() const noexcept {
        return session_;
    }

    // 살아 있는 loop 유지 자원 수다(f-D5 — 시험·진단).
    usize LoopCount() const noexcept {
        return liveLoops_;
    }

    // 실패로 끝난 재생 요청 수다(일회성 Warning·`StartLoop` null — f-D4, 시험·진단).
    uint64 PlayFailures() const noexcept {
        return playFailures_;
    }

    // 확장 install이다(ScriptSessionInstall): host 정의 함수 여덟과 host 값 종류 `AudioLoop`을
    // 등록한다. 다른 session이면 InvalidArgument, 에셋 bridge가 이 session에 없으면
    // DependencyFailed, 등록 실패는 그 오류이고 reason에 영어 한 줄 사유를 남긴다.
    static Result<void> Install(void* context, ScriptSession& session, ScriptRuntime& runtime,
                                StringBuilderBase& reason) noexcept;

private:
    // host 정의 함수의 종류다(bind 값).
    enum class Function : uint8 {
        Play2D,
        PlayAt,
        StartLoop,
        IsPlaying,
        Stop,
        Pause,
        Resume,
        IsPaused
    };

    // loop 유지 자원 칸이다(f-D5). host 값 번호 = 세대 << 칸 bit | 칸.
    struct LoopHold {
        PlaybackHandle playback;
        uint32 generation = 1;
        bool live = false;
    };

    static Result<uint64> Bind(void* context, StringView name, StringView descriptor,
                               TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind Call(void* context, uint64 function,
                                    sparks::VmHostCall& call) noexcept;
    // host 값 종류 `AudioLoop`의 생존 질의·해제다(f-D5).
    static bool IsLoopAlive(void* context, uint64 index) noexcept;
    static void ReleaseLoop(void* context, uint64 index) noexcept;

    sparks::VmFaultKind CallPlay(Function function, sparks::VmHostCall& call) noexcept;
    sparks::VmFaultKind CallLoop(Function function, sparks::VmHostCall& call) noexcept;
    // 사운드 값의 재생 스냅숏을 out에 만든다. 실패는 거짓이고 why에 원인을 남긴다. 값이 에셋
    // bridge의 것이 아니면 계약 위반 fault를 fault에 둔다.
    bool SnapshotOf(uint64 value, SoundSourceRef& out, StringBuilderBase& why,
                    sparks::VmFaultKind& fault) noexcept;
    // 묶인 World의 AudioWorldSubsystem이다(없으면 null).
    AudioWorldSubsystem* WorldAudio() const noexcept;
    // 실패를 센다(원인 Warning 한 줄 — f-D4).
    void Fail(StringView function, StringView why) noexcept;
    // 빈 칸을 잡아 쥔다. 상한이면 CapacityExceeded, 할당 실패는 OutOfMemory다.
    Result<uint64> TakeLoop(PlaybackHandle playback) noexcept;
    // 번호가 가리키는 살아 있는 칸이다(없으면 null).
    LoopHold* FindLoop(uint64 index) noexcept;
    // 칸을 비운다(세대를 올린다).
    void DropLoop(LoopHold& hold) noexcept;

    ScriptAssetBridge* assets_ = nullptr;
    ScriptSession* session_ = nullptr;
    Array<LoopHold> loops_;
    usize liveLoops_ = 0;
    uint64 playFailures_ = 0;
};

} // namespace rocks
