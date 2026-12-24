#pragma once

#include "EditorSoundPreparer.h"
#include "SoundPreviewPinWatch.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Engine/Engine.h>
#include <EngineAudio/AudioPlayback.h>
#include <Object/AssetId.h>

namespace rocks {

class AudioEngineSubsystem;
class ModuleLoader;

} // namespace rocks

namespace rocks::soundgraph {

class SoundGraphPatchSources;

} // namespace rocks::soundgraph

namespace rocks::editor {

class EditorNotifications;
class ShellExtensions;

// UpdateGraph의 결과다.
enum class SoundPreviewUpdate : uint8 {
    // 이 에셋이 재생 중이 아니다.
    NotPlaying,
    // 앞 교체가 끝나지 않았거나 지금은 전체 준비를 할 수 없다. 다음 프레임에 다시 부른다.
    Waiting,
    // 소리에 닿는 변경이 없다.
    Unchanged,
    Applied,
    // 출력 채널 수가 바뀌어 처음부터 다시 재생했다.
    Restarted,
    // 그래프에 오류가 있어 앞 소리를 유지한다.
    Errors,
    // 준비하거나 바꾸지 못해 앞 소리를 유지한다. 알림은 재생마다 한 번이다.
    Failed
};

// 에디터의 사운드 미리듣기다(Docs/Design/AudioSystem 3.60.5절 — UE
// UEditorEngine::PlayPreviewSound). 한 번에 하나만 재생한다. 자기 Engine 하나를 쥐므로 버스·동시
// 발음·믹스 상태가 Tryout과 나뉜다. Engine은 첫 재생 때 만든다. 에디터를 켜는 것만으로 오디오
// 장치를 열지 않는다.
//
// 사용 예(기능 모듈 — 프레임 확장과 종류 미리듣기에 잇는다):
//   SoundPreviewPlayer player(allocator);
//   player.Attach({.extensions = extensions, .notifications = notifications, .modules = loader});
//   player.Toggle(asset);      // Space 키·타일 단추
//   player.Tick();             // 셸 프레임마다
//   player.CloseSession();     // 셸이 떨어지기 직전
//
// 실패는 이 클래스가 셸 알림으로 띄운다. UI 스레드 전용이다.
class SoundPreviewPlayer final {
public:
    // 셸 재료다(Detach까지 산다).
    struct Shell {
        ShellExtensions& extensions;
        EditorNotifications& notifications;
        ModuleLoader& modules;
    };

    explicit SoundPreviewPlayer(Allocator& allocator) noexcept;
    ~SoundPreviewPlayer() noexcept;

    SoundPreviewPlayer(const SoundPreviewPlayer&) = delete;
    SoundPreviewPlayer& operator=(const SoundPreviewPlayer&) = delete;

    void Attach(const Shell& shell) noexcept;
    // CloseSession 뒤 셸 재료를 놓는다.
    void Detach() noexcept;

    // asset이 재생 중이면 멈추고 아니면 처음부터 재생한다.
    void Toggle(AssetId asset) noexcept;
    // 앞 재생을 멈추고 asset을 처음부터 재생한다.
    void Play(AssetId asset) noexcept;
    // 재생을 짧은 fade로 멈춘다(없으면 할 일이 없다).
    void Stop() noexcept;

    // 재생 중인 asset의 그래프를 지금 문서로 바꾼다(3.60b.3절). 바뀌지 않은 노드는 이어진다.
    // patches는 문서가 부르는 Patch의 사본이다(null이면 전체 준비가 다시 모은다). 새 에셋을 읽어야
    // 하는데 canPrepare가 거짓이면(값을 끄는 중) Waiting이다.
    SoundPreviewUpdate UpdateGraph(AssetId asset, const soundgraph::SoundGraphPatchSources* patches,
                                   bool canPrepare) noexcept;

    // 재생 중인 asset 그래프에서 볼 출력 핀을 정한다(3.60b.4절). 프레임마다 부른다. 핀이나 그래프가
    // 바뀌었을 때만 감시를 다시 건다. 앞 MaxSoundGraphProbes개만 보고, 빈 목록이면 끈다. asset이
    // 재생 중이 아니면 할 일이 없다. 거짓이면 할당에 실패해 앞 목록 그대로다(로그). 그때 ReadPin의
    // 번호는 앞 목록의 것이다.
    bool WatchPins(AssetId asset, Span<const SoundPreviewPin> pins) noexcept;

    // WatchPins의 index번째 핀의 지금 값이다. asset이 재생 중이 아니거나 값이 없으면 hasValue가
    // 거짓이다. Audio는 앞 읽기 뒤의 최대이므로 프레임마다 한 번 읽는다.
    soundgraph::SoundGraphProbeReading ReadPin(AssetId asset, usize index) noexcept;

    // 재생 중인 그래프에 index번째 핀이 없는지다(가지치기로 빠진 노드 등). 그래프를 바꾼 직후처럼
    // 아직 모르면 거짓이다.
    bool IsPinMissing(AssetId asset, usize index) const noexcept;

    // ReadPin의 Clip·WaveTableBank 값(테이블 번호)이 가리키는 에셋이다(없으면 null id).
    AssetId PinAsset(const soundgraph::SoundGraphProbeReading& value) const noexcept;

    bool IsPlaying(AssetId asset) const noexcept {
        return playing_ != AssetId{} && playing_ == asset;
    }

    // 재생 중인 에셋이다(없으면 null id).
    AssetId Playing() const noexcept {
        return playing_;
    }

    // 재생 중인 사운드의 handle이다(없으면 무효). 다시 시작하면 바뀐다.
    PlaybackHandle Handle() const noexcept {
        return handle_;
    }

    // 재생 중인 사운드의 출력 채널 수다(없으면 앞 재생의 것).
    uint32 OutputChannels() const noexcept {
        return channels_;
    }

    // 마지막 재생이 스스로 끝난 까닭이다(재생 중이거나 Stop으로 멈췄으면 None).
    PlaybackEndReason EndReason() const noexcept {
        return endReason_;
    }

    // asset의 이름이다(논리 경로의 끝 — 색인에 없으면 id).
    Text NameOf(AssetId asset) const noexcept;

    // "/Game/..." 경로의 에셋이다. 오류: 경로 규칙 위반 InvalidArgument, 없는 경로 NotFound, 열린
    // 에셋 세션이 없음 NotReady.
    Result<AssetId> FindAsset(StringView path) const noexcept;

    // 에디터가 앞 앱인지다. 뒤로 가면 소리를 audio.unfocused.volume만큼 줄인다. 처음은 참이다.
    void SetForeground(bool foreground) noexcept;

    // 소리 없이 미리듣기 엔진만 만든다(컨트롤 믹스 켜기). 이미 있으면 할 일이 없다. 오류: 열린
    // 에셋 세션이 없음 NotReady, 엔진 시작의 오류.
    Result<void> StartEngine() noexcept;

    // 재생 중이거나 사라지는 소리, 움직이는 컨트롤 믹스가 남았으면 엔진 프레임 하나를 돈다. 버스를
    // 재는 동안에는 끝난 소리의 잔향도 상한 안에서 기다린다.
    void Tick() noexcept;
    bool NeedsFrames() const noexcept;

    // 재생과 Engine을 끝내고 쥔 스냅숏을 놓는다. 셸 에셋 세션이 부서지기 전에 부른다. 다음
    // 재생이 다시 만든다.
    void CloseSession() noexcept;

    // 만든 Engine의 오디오 서브시스템이다(없으면 null — 시험).
    AudioEngineSubsystem* Audio() const noexcept;

    // 만든 Engine의 번호다. 새로 만들 때마다 오른다. 0은 만든 적이 없다.
    uint64 EngineSerial() const noexcept {
        return engineSerial_;
    }

private:
    void HandleEnded() noexcept;
    // 보낸 교체가 오디오 쪽에서 실패했으면 한 번 알리고 재료를 놓는다. 다음 편집은 전체 준비부터
    // 한다.
    void HandleReplaceFailed() noexcept;
    // 반영 실패를 기록하고 재생마다 한 번 알린다.
    void NotifyUpdateFailed(Text&& reason, StringView error) noexcept;
    // 재생 중인 것이 없는 상태로 되돌린다(볼 핀의 목록은 둔다).
    void ForgetPlayback() noexcept;
    // 핀 목록이나 재생 중인 프로그램이 바뀌었으면 감시 묶음을 다시 건다.
    void UpdatePinWatch() noexcept;
    Text ReasonOf(const EditorSoundFailure& failure) const noexcept;
    void NotifyPrepareFailed(AssetId asset, const EditorSoundFailure& failure) noexcept;
    // reason은 {Detail} 하나를 쓰는 문구다.
    void NotifyFailed(AssetId asset, TextLiteral reason, StringView detail) noexcept;
    // 알림을 띄운다. title은 {Name}(에셋 이름) 하나를 쓰는 제목이고 reason은 아랫줄이다.
    void Notify(AssetId asset, TextLiteral title, Text&& reason) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    ModuleLoader* modules_ = nullptr;
    EditorSoundPreparer preparer_;
    EngineSubsystemType subsystems_[1]{};
    UniquePtr<Engine> engine_;
    uint64 engineSerial_ = 0;
    bool foreground_ = true;
    // 도는 소리 없이 이어진 프레임 수다.
    uint32 tailFrames_ = 0;
    AssetId playing_{};
    PlaybackHandle handle_;
    // 재생을 시작한 스냅숏의 출력 채널 수다.
    uint32 channels_ = 0;
    // 엔진 프레임 안에서 받은 끝 이벤트다(프레임이 끝난 뒤 처리한다).
    PlaybackEndReason endReason_ = PlaybackEndReason::None;
    bool ended_ = false;
    SoundPreviewPinWatch pins_;
    // 재생 중인 스냅숏의 프로그램이다(그래프가 아니면 null).
    SharedPtr<const soundgraph::SoundGraphProgram> program_;
    // 감시 묶음을 만든 출처 테이블의 번호다.
    uint64 probeRevision_ = 0;
    // 핀 값 감시를 걸지 못한 뒤 아직 성공하지 못했다.
    bool pinWatchFailed_ = false;
    // 이번 재생에서 반영 실패를 이미 알렸다.
    bool updateFailureShown_ = false;
    // 마지막 교체의 실패를 이미 처리했다.
    bool replaceFailureSeen_ = false;
};

} // namespace rocks::editor
