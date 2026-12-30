#pragma once

#include <AudioAssets/SoundSubtitles.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/TypeKey.h>
#include <EngineAudio/AudioPlayback.h>
#include <EngineAudio/SubtitleObserver.h>
#include <World/World.h>

// World 하나의 자막 목록이다(Docs/Design/AudioSystem 3.59.3절, UE USubtitlesSubsystem·
// USubtitlesAudioSubsystem). 이 World의 재생이 시작되면 그 사운드의 자막을 띄우고 끝나면 지운다.
// 무엇을 보일지만 정하고 그리지는 않는다(표시는 Visible·Revision을 읽는 UI 몫).
//
// 사용 예(표시 쪽):
//   auto* subtitles = world.GetSubsystem<SubtitleWorldSubsystem>();
//   if (subtitles->Revision() != seen) {
//       seen = subtitles->Revision();
//       const ActiveSubtitle* line = subtitles->Visible(SubtitleType::Subtitle);
//       label.SetText(line != nullptr ? line->text.Clone() : Text());
//   }
//
// 사용 예(소리 없는 자막):
//   SubtitleValue hint;
//   hint.text = Loc("Hint.Door", "The door is locked.");
//   (void)subtitles->Show(Move(hint), 2.0f);
//
// 스레드: World의 게임 스레드 전용이다.
namespace rocks {

class AudioEngineSubsystem;

// 떠 있거나 뜨기를 기다리는 자막 하나다. 0은 무효다(다시 쓰지 않는 번호).
struct SubtitleHandle {
    uint64 value = 0;

    bool IsValid() const noexcept {
        return value != 0;
    }

    friend bool operator==(SubtitleHandle left, SubtitleHandle right) noexcept {
        return left.value == right.value;
    }
};

// 떠 있는 자막이다.
struct ActiveSubtitle {
    SubtitleHandle handle;
    // 묶인 재생이다(코드로 띄운 자막이면 무효).
    PlaybackHandle playback;
    Text text;
    SubtitleType type = SubtitleType::Subtitle;
    float priority = DefaultSubtitlePriority;
};

class ROCKS_ENGINEAUDIO_API SubtitleWorldSubsystem final : public WorldSubsystem,
                                                           private SubtitleObserver {
public:
    explicit SubtitleWorldSubsystem(Allocator& allocator) noexcept;
    ~SubtitleWorldSubsystem() override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "Subtitles"). AudioWorldSubsystem이 있으면 그
    // 뒤에 만든다. 없으면 코드 자막만 동작한다.
    static WorldSubsystemType Type() noexcept;

    // 종류마다 지금 보일 자막 하나다(목록의 맨 앞). 없으면 null이다. 다음 변경까지 유효하다.
    const ActiveSubtitle* Visible(SubtitleType type) const noexcept;

    // 종류마다 떠 있는 자막 목록이다(보이는 순서). index가 밖이면 null이다.
    uint32 ActiveCount(SubtitleType type) const noexcept;
    const ActiveSubtitle* ActiveAt(SubtitleType type, uint32 index) const noexcept;

    // 어느 종류든 Visible이 바뀔 때마다 는다. 표시 쪽은 값이 다를 때만 다시 그린다. 언어 변경은
    // 세지 않는다(같은 Text를 다시 푼다).
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 소리 없이 자막을 띄운다. duration(초)이 없으면 Hide까지 남는다(UE ExternallyTimed). value의
    // startOffset은 지연이고 durationMode·duration은 보지 않는다. 더 높은 우선순위에 밀렸거나
    // 자막이 꺼져 있으면(audio.subtitles.enabled) 빈 handle을 성공으로 준다. 오류: 빈 글자, 범위
    // 밖·비유한 값, MinSubtitleDuration보다 짧은 duration은 InvalidArgument, 할당 실패.
    Result<SubtitleHandle> Show(SubtitleValue value, Optional<float> duration = {}) noexcept;

    // 자막 하나를 지운다(지연 중이면 뜨지 않는다). 낡은 handle은 아무 일도 하지 않는다. 재생에 묶인
    // 자막도 지울 수 있고, 그 재생의 다른 항목은 그대로다.
    void Hide(SubtitleHandle handle) noexcept;

    // 떠 있는 것과 지연 중인 것을 모두 지운다. 이 뒤에 시작하는 재생의 자막은 다시 뜬다.
    void HideAll() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void OnWorldEndPlay(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // pause 중에도 불려 audio.subtitles.enabled를 반영한다(시간은 흐르지 않는다).
    bool TickWhenPaused() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

private:
    struct Item {
        ActiveSubtitle view;
        // 뜰 때까지 남은 시간(초)이다. 지연 목록에서만 쓴다.
        double delay = 0.0;
        // 거짓이면 재생 끝(또는 Hide)까지 남는다. 참이면 remaining초 뒤 진다.
        bool timed = false;
        double remaining = 0.0;
        // startOffset이 있던 항목이다(같은 우선순위에서 앞에 선다 — UE 정렬).
        bool delayed = false;
    };

    void OnSubtitlesStarted(const SubtitlePlayback& playback) noexcept override;
    void OnSubtitlesEnded(PlaybackHandle handle) noexcept override;

    bool Enabled() const noexcept;
    // 지연이 있으면 지연 목록에, 없으면 바로 띄운다. 밀렸으면 거짓을 성공으로 준다.
    Result<bool> Submit(Item item) noexcept;
    Result<bool> Activate(Item item) noexcept;
    void Advance(double seconds) noexcept;
    // 재생에 묶인 항목의 시간이 멈췄는지다(재생별 일시정지·코드 scene 일시정지).
    bool IsHeld(const Item& item) const noexcept;
    void Release() noexcept;
    // 보이는 것이 바뀌었으면 Revision을 올린다. 목록을 바꾼 공개 진입점이 끝에 부른다.
    void NoteVisible() noexcept;

    World* world_ = nullptr;
    AudioEngineSubsystem* engine_ = nullptr;
    AudioSceneId scene_;
    uint64 nextHandle_ = 1;
    uint64 revision_ = 0;
    SubtitleHandle shown_[SubtitleTypeCount];
    Array<Item> active_[SubtitleTypeCount];
    Array<Item> pending_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::SubtitleWorldSubsystem, ROCKS_ENGINEAUDIO_API)
