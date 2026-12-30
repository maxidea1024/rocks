#pragma once

#include <Core/Result.h>
#include <EngineAudio/SubtitleWorldSubsystem.h>

namespace rocks::conversation_sample {

// 소리 없이 자막을 이어 띄우는
// 견본이다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.5절 15–16항). 고정
// cue를 한 번에 SubtitleWorldSubsystem::Show로 넣고 시간은 World가 센다. 그리는 것은 SubtitleUi다.
// cue 목록에는 이어지는 두 줄, 낮은 우선순위가 밀리는 겹침, 다른 종류가 함께 보이는 구간이 있다.
//
// 사용 예:
//   conversation_sample::SubtitleReel reel;
//   (void)reel.Play(*world.GetSubsystem<SubtitleWorldSubsystem>());
//   ...
//   reel.Observe(*subtitles);     // 프레임마다 — 바뀐 자막을 로그로 남긴다
//   if (reel.IsFinished()) { ... }
//
// 수명: subsystem을 쥐지 않는다. 스레드: World의 게임 스레드다.
class ROCKS_UICONVERSATIONSAMPLE_API SubtitleReel {
public:
    // cue를 모두 띄운다(이미 틀었으면 앞에 띄운 것을 지우고 처음부터). 자막이 꺼져 있으면
    // (audio.subtitles.enabled) NotReady다. 오류가 나면 넣은 cue를 모두 거둔다: Show의 오류.
    Result<void> Play(SubtitleWorldSubsystem& subtitles) noexcept;
    // 띄운 cue를 모두 지운다(두 번 불러도 된다).
    void Stop(SubtitleWorldSubsystem& subtitles) noexcept;
    // 종류마다 보이는 자막이 바뀌었으면 `[Info][ConversationSample]` 줄을 남긴다. 이 견본의 cue가
    // 아니면 세지 않는다. 틀지 않았으면 아무 일도 하지 않는다.
    void Observe(const SubtitleWorldSubsystem& subtitles) noexcept;

    // 이 목록의 cue 수다.
    static uint32 CueCount() noexcept;
    // 지금 type에 보인다고 Observe가 본 cue 번호다(없으면 빈 값).
    Optional<uint32> VisibleCue(SubtitleType type) const noexcept;
    // 틀었고 마지막 cue까지 나타났다가 모두 사라졌는지다(Observe가 본 것으로 판단한다).
    bool IsFinished() const noexcept;

    static constexpr uint32 MaxCues = 8;

private:
    // handle이 이 목록의 몇 번 cue인지다(아니면 빈 값).
    Optional<uint32> CueOf(const ActiveSubtitle* shown) const noexcept;

    SubtitleHandle handles_[MaxCues];
    Optional<uint32> visible_[SubtitleTypeCount];
    bool playing_ = false;
    bool lastSeen_ = false;
    bool finished_ = false;
};

} // namespace rocks::conversation_sample
