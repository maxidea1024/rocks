#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiConversationSample/SubtitleReel.h>

namespace rocks::conversation_sample {

namespace {

constexpr LogCategory LogReel{"ConversationSample"};
constexpr float MillisecondsPerSecond = 1000.0f;

// 자막 하나와 뜨는 때다. 시작 순서가 아니라 보일 순서로 적는다.
struct Cue {
    TextLiteral text;
    uint32 startMilliseconds = 0;
    uint32 durationMilliseconds = 0;
    SubtitleType type = SubtitleType::Subtitle;
    float priority = DefaultSubtitlePriority;
};

constexpr float LowPriority = 1.0f;
constexpr float HighPriority = 2.0f;

// 0·1은 이어지는 두 줄, 2는 3에 밀려 일찍 사라지는 낮은 우선순위, 5는 3이 떠 있어 아예 뜨지 않는
// 낮은 우선순위, 4는 2·3과 함께 보이는 다른 종류다.
constexpr Cue ReelCues[] = {{Loc("ConversationSample.Reel.Dawn", "Mira: The gate opens at dawn."),
                             0, 1500, SubtitleType::Subtitle, LowPriority},
                            {Loc("ConversationSample.Reel.Bell", "Mira: Be there before the bell."),
                             1500, 1500, SubtitleType::Subtitle, LowPriority},
                            {Loc("ConversationSample.Reel.Crowd", "Crowd: Let us through!"), 3200,
                             2600, SubtitleType::Subtitle, LowPriority},
                            {Loc("ConversationSample.Reel.Halt", "Guard: Halt! Nobody passes."),
                             4200, 1800, SubtitleType::Subtitle, HighPriority},
                            {Loc("ConversationSample.Reel.Tolls", "[Bell tolls]"), 3700, 1500,
                             SubtitleType::ClosedCaption, LowPriority},
                            {Loc("ConversationSample.Reel.Please", "Crowd: Please!"), 4800, 600,
                             SubtitleType::Subtitle, LowPriority}};
constexpr uint32 ReelCueCount = static_cast<uint32>(sizeof(ReelCues) / sizeof(ReelCues[0]));
// 이 cue가 떴다가 사라지면 끝이다(가장 늦게 끝난다).
constexpr uint32 LastCue = 3;
static_assert(ReelCueCount <= SubtitleReel::MaxCues);

StringView TypeName(uint32 type) noexcept {
    switch (static_cast<SubtitleType>(type)) {
    case SubtitleType::Subtitle:
        return "subtitle";
    case SubtitleType::ClosedCaption:
        return "closed caption";
    case SubtitleType::AudioDescription:
        return "audio description";
    }

    return "unknown";
}

} // namespace

uint32 SubtitleReel::CueCount() noexcept {
    return ReelCueCount;
}

Result<void> SubtitleReel::Play(SubtitleWorldSubsystem& subtitles) noexcept {
    Stop(subtitles);
    bool any = false;
    for (uint32 index = 0; index < ReelCueCount; ++index) {
        const Cue& cue = ReelCues[index];
        SubtitleValue value;
        value.text = cue.text;
        value.type = cue.type;
        value.priority = cue.priority;
        value.startOffset = static_cast<float>(cue.startMilliseconds) / MillisecondsPerSecond;
        auto shown = subtitles.Show(Move(value), static_cast<float>(cue.durationMilliseconds) /
                                                     MillisecondsPerSecond);
        if (!shown) {
            Stop(subtitles);
            return Result<void>::Failure(shown.Error());
        }

        handles_[index] = shown.Value();
        any = any || shown.Value().IsValid();
    }

    // 미뤄 띄우는 cue는 켜져 있으면 늘 handle을 받으므로, 하나도 없으면 자막이 꺼진 것이다.
    if (!any) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    playing_ = true;
    Log::Info(LogReel, "Subtitle reel started with {Cues} cues", ReelCueCount);
    return Result<void>::Success();
}

void SubtitleReel::Stop(SubtitleWorldSubsystem& subtitles) noexcept {
    for (SubtitleHandle& handle : handles_) {
        subtitles.Hide(handle);
        handle = {};
    }

    for (Optional<uint32>& visible : visible_) {
        visible = {};
    }

    playing_ = false;
    lastSeen_ = false;
    finished_ = false;
}

void SubtitleReel::Observe(const SubtitleWorldSubsystem& subtitles) noexcept {
    if (!playing_) {
        return;
    }

    bool any = false;
    for (uint32 type = 0; type < SubtitleTypeCount; ++type) {
        const Optional<uint32> cue = CueOf(subtitles.Visible(static_cast<SubtitleType>(type)));
        any = any || cue.HasValue();
        lastSeen_ = lastSeen_ || cue == Optional<uint32>(LastCue);
        if (cue == visible_[type]) {
            continue;
        }

        visible_[type] = cue;
        if (cue) {
            Log::Info(LogReel, "Subtitle {Cue} is visible as {Type}", *cue, TypeName(type));
        } else {
            Log::Info(LogReel, "No {Type} is visible", TypeName(type));
        }
    }

    if (lastSeen_ && !any) {
        playing_ = false;
        finished_ = true;
        Log::Info(LogReel, "Subtitle reel finished");
    }
}

Optional<uint32> SubtitleReel::VisibleCue(SubtitleType type) const noexcept {
    const uint32 index = static_cast<uint32>(type);
    return index < SubtitleTypeCount ? visible_[index] : Optional<uint32>();
}

bool SubtitleReel::IsFinished() const noexcept {
    return finished_;
}

Optional<uint32> SubtitleReel::CueOf(const ActiveSubtitle* shown) const noexcept {
    if (shown == nullptr || !shown->handle.IsValid()) {
        return {};
    }

    for (uint32 index = 0; index < ReelCueCount; ++index) {
        if (handles_[index] == shown->handle) {
            return index;
        }
    }

    return {};
}

} // namespace rocks::conversation_sample
