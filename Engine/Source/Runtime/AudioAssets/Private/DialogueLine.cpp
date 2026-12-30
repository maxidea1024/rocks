#include <AudioAssets/DialogueLine.h>
#include <AudioAssets/DialogueContextMapping.generated.h>
#include <AudioAssets/DialogueLine.generated.h>
#include <AudioAssets/DialogueVoice.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundSubtitles.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

// 대사 문맥 찾기와 재생 스냅숏이다(Docs/Design/AudioSystem 3.59.2절).
namespace rocks {

Result<uint32> DialogueLine::FindContext(AssetId speaker,
                                         Span<const AssetId> targets) const noexcept {
    using Found = Result<uint32>;
    if (speaker.IsNull()) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < contexts.Size(); ++index) {
        const DialogueContextMapping& context = contexts[index];
        if (!(context.speaker.asset == speaker) || context.targets.Size() != targets.Size()) {
            continue;
        }

        // 순서까지 같아야 한다(UE FDialogueContext 비교는 배열 비교다).
        bool same = true;
        for (usize listener = 0; same && listener < targets.Size(); ++listener) {
            same = context.targets[listener].asset == targets[listener];
        }

        if (same) {
            return Found::Success(static_cast<uint32>(index));
        }
    }

    return Found::Failure(ErrorCode::NotFound);
}

const Text& DialogueLine::SubtitleFor(uint32 index) const noexcept {
    if (index < contexts.Size() && contexts[index].overrideText) {
        return contexts[index].text;
    }

    return overrideSubtitle ? subtitleText : spokenText;
}

Result<SoundSourceRef>
DialogueLine::MakePlayable(uint32 index, Allocator& allocator, ObjectRegistry& registry,
                           const ObjectAccessContext& access) const noexcept {
    using Made = Result<SoundSourceRef>;
    if (index >= contexts.Size() || contexts[index].clip.Handle().IsNull()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto borrow = registry.Resolve<SoundClip>(access, contexts[index].clip.Handle());
    if (!borrow) {
        return Made::Failure(borrow.Error());
    }

    auto clip = borrow.Value().Get();
    if (!clip) {
        return Made::Failure(clip.Error());
    }

    auto voice = clip.Value()->MakePlayable(allocator, registry, access);
    if (!voice) {
        return voice;
    }

    SubtitleValue subtitle;
    subtitle.text = SubtitleFor(index).Clone();
    subtitle.priority = subtitlePriority;
    if (auto valid = ValidateSubtitleValue(subtitle); !valid) {
        return Made::Failure(valid.Error());
    }

    auto subtitles = MakeSoundSubtitle(Move(subtitle), allocator);
    if (!subtitles) {
        return Made::Failure(subtitles.Error());
    }

    // clip 자막 대신 이 줄의 자막만 쓴다(UE proxy에는 clip의 AssetUserData가 없다).
    SoundPlayable playable = *voice.Value().Get();
    playable.subtitles = Move(subtitles.Value());
    return SoundSourceRef::TryCreate(allocator, playable);
}

} // namespace rocks
