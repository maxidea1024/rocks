#include "AudioEngineTestSupport.h"

#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/DialogueContextMapping.generated.h>
#include <AudioAssets/DialogueLine.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundSource.generated.h>
#include <AudioAssets/SubtitleEntry.generated.h>
#include <Core/Module/ModuleEntry.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// AU10g1 자막·대사 에셋 시험이다(Docs/Design/AudioSystem 3.59.2·3.59.6절): 자막 스냅숏(빈 글자
// 빼기·값 검사·수 상한·원본 해제 뒤), 대사 문맥 찾기, 자막 고르기, 대사 재생 스냅숏.
using namespace rocks;
namespace audio_dialogue_asset_tests_file {

using namespace rocks::engine_audio_test;

namespace {

// 시험 음성의 크기와 길이(frame)다.
constexpr float VoiceLevel = 0.1f;
constexpr uint32 VoiceFrames = 64;

// 시험 목소리의 에셋 ID다(문맥 비교는 ID만 본다).
constexpr AssetId Guard{Guid{0x564f4943ull, 1}};
constexpr AssetId Player{Guid{0x564f4943ull, 2}};
constexpr AssetId Queen{Guid{0x564f4943ull, 3}};

float Infinite() noexcept {
    return platform::BitCast<float>(uint32{0x7f800000u});
}

struct DialogueRig {
    explicit DialogueRig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registered(static_cast<bool>(RegisterAudioAssetsTypes(registration))),
          objects(allocator, types, {0x4449414c4f473031ull, 1}) {
    }

    template <class T>
    ObjectHandle Make() noexcept {
        auto made = objects.NewObject<T>(objects.OwnerAccess(), TypeIdOf<T>());
        return made ? made.Value().Handle() : ObjectHandle{};
    }

    TypeRegistry types;
    ModuleRegistration registration;
    bool registered = false;
    ObjectRegistry objects;
};

SubtitleEntry MakeEntry(Allocator& allocator, StringView text) noexcept {
    SubtitleEntry entry(allocator);
    entry.text = Text::FromValue(text);
    return entry;
}

Result<SoundSubtitlesRef> MakeOne(const SubtitleEntry& entry, Allocator& allocator) noexcept {
    return MakeSoundSubtitles(Span<const SubtitleEntry>(&entry, 1), allocator);
}

} // namespace

// 자막 스냅숏: 값이 그대로 옮겨지고 글자가 빈 항목은 빠진다. 남은 것이 없으면 null이다.
TEST(EngineAudio_SubtitleSnapshot) {
    SystemAllocator allocator;
    Array<SubtitleEntry> entries(allocator);
    REQUIRE(entries.TryPushBack(MakeEntry(allocator, "Halt!")));
    REQUIRE(entries.TryPushBack(SubtitleEntry(allocator)));
    SubtitleEntry caption = MakeEntry(allocator, "[Door creaks]");
    caption.type = SubtitleType::ClosedCaption;
    caption.durationMode = SubtitleDurationMode::FixedDuration;
    caption.duration = 2.0f;
    caption.startOffset = 0.5f;
    caption.priority = 3.0f;
    REQUIRE(entries.TryPushBack(Move(caption)));

    auto made =
        MakeSoundSubtitles(Span<const SubtitleEntry>(entries.Data(), entries.Size()), allocator);
    REQUIRE(made && made.Value());
    const Array<SubtitleValue>& values = made.Value()->entries;
    REQUIRE(values.Size() == 2);
    CHECK(values[0].text.IsIdentical(entries[0].text));
    CHECK(values[0].type == SubtitleType::Subtitle);
    CHECK(values[0].durationMode == SubtitleDurationMode::SoundDuration);
    CHECK(values[0].priority == DefaultSubtitlePriority && values[0].startOffset == 0.0f);
    CHECK(values[1].text.IsIdentical(entries[2].text));
    CHECK(values[1].type == SubtitleType::ClosedCaption);
    CHECK(values[1].durationMode == SubtitleDurationMode::FixedDuration);
    CHECK(values[1].duration == 2.0f && values[1].startOffset == 0.5f);
    CHECK(values[1].priority == 3.0f);

    const SubtitleEntry empty(allocator);
    auto none = MakeOne(empty, allocator);
    CHECK(none && !none.Value());
}

// 값 검사: 범위 밖·비유한 값은 InvalidArgument, SoundDuration이면 duration을 보지 않는다. 수
// 상한을 넘으면 CapacityExceeded다.
TEST(EngineAudio_SubtitleValidation) {
    SystemAllocator allocator;
    const float infinite = Infinite();

    SubtitleEntry entry = MakeEntry(allocator, "Line");
    entry.duration = 0.0f;
    CHECK(MakeOne(entry, allocator));
    entry.durationMode = SubtitleDurationMode::FixedDuration;
    CHECK(MakeOne(entry, allocator).Error() == ErrorCode::InvalidArgument);
    entry.duration = MinSubtitleDuration;
    CHECK(MakeOne(entry, allocator));
    entry.duration = infinite;
    CHECK(MakeOne(entry, allocator).Error() == ErrorCode::InvalidArgument);
    entry.duration = 1.0f;

    entry.startOffset = -0.5f;
    CHECK(MakeOne(entry, allocator).Error() == ErrorCode::InvalidArgument);
    entry.startOffset = infinite;
    CHECK(MakeOne(entry, allocator).Error() == ErrorCode::InvalidArgument);
    entry.startOffset = 0.0f;

    entry.priority = infinite;
    CHECK(MakeOne(entry, allocator).Error() == ErrorCode::InvalidArgument);
    entry.priority = -1.0f;
    CHECK(MakeOne(entry, allocator));

    Array<SubtitleEntry> many(allocator);
    for (uint32 index = 0; index < MaxSoundSubtitles; ++index) {
        REQUIRE(many.TryPushBack(MakeEntry(allocator, "Line")));
    }

    CHECK(MakeSoundSubtitles(Span<const SubtitleEntry>(many.Data(), many.Size()), allocator));
    REQUIRE(many.TryPushBack(MakeEntry(allocator, "Line")));
    CHECK(MakeSoundSubtitles(Span<const SubtitleEntry>(many.Data(), many.Size()), allocator)
              .Error() == ErrorCode::CapacityExceeded);
}

// 사운드의 자막이 재생 스냅숏에 실리고, 원본 사운드를 바꿔도 이미 만든 스냅숏은 그대로다.
TEST(EngineAudio_SoundCarriesSubtitles) {
    SystemAllocator allocator;
    DialogueRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle clip = rig.Make<SoundClip>();
    REQUIRE(!clip.IsNull());
    auto borrow = rig.objects.Resolve<SoundClip>(access, clip);
    REQUIRE(borrow);
    SoundClip& sound = *borrow.Value().Get().Value();
    REQUIRE(sound.SetPcm(MakeConstantPcm(allocator, VoiceLevel, VoiceFrames)));

    auto plain = sound.MakePlayable(allocator, rig.objects, access);
    REQUIRE(plain);
    CHECK(!plain.Value().Get()->subtitles);

    REQUIRE(sound.subtitles.TryPushBack(MakeEntry(allocator, "Hello")));
    auto made = sound.MakePlayable(allocator, rig.objects, access);
    REQUIRE(made && made.Value().Get()->subtitles);
    const Text expected = Text::FromValue("Hello");
    sound.subtitles.Clear();
    REQUIRE(made.Value().Get()->subtitles->entries.Size() == 1);
    CHECK(made.Value().Get()->subtitles->entries[0].text.IsIdentical(expected));

    SubtitleEntry invalid = MakeEntry(allocator, "Broken");
    invalid.startOffset = -1.0f;
    REQUIRE(sound.subtitles.TryPushBack(Move(invalid)));
    CHECK(sound.MakePlayable(allocator, rig.objects, access).Error() == ErrorCode::InvalidArgument);
}

// 대사 문맥: 말하는 이와 듣는 이(순서까지)가 같은 첫 문맥을 찾고, 그 음성에 이 줄의 자막을 붙인다.
TEST(EngineAudio_DialogueLineContexts) {
    SystemAllocator allocator;
    DialogueRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle clip = rig.Make<SoundClip>();
    const ObjectHandle line = rig.Make<DialogueLine>();
    REQUIRE(!clip.IsNull() && !line.IsNull());

    auto clipBorrow = rig.objects.Resolve<SoundClip>(access, clip);
    auto lineBorrow = rig.objects.Resolve<DialogueLine>(access, line);
    REQUIRE(clipBorrow && lineBorrow);
    SoundClip& sound = *clipBorrow.Value().Get().Value();
    DialogueLine& dialogue = *lineBorrow.Value().Get().Value();
    REQUIRE(sound.SetPcm(MakeConstantPcm(allocator, VoiceLevel, VoiceFrames)));
    sound.volume = 0.5f;
    REQUIRE(sound.subtitles.TryPushBack(MakeEntry(allocator, "Clip subtitle")));

    // 문맥 넷: 빈 것, Guard → {Player, Queen}, Guard → {Queen}(음성 없음), 둘째와 같은 문맥.
    for (usize index = 0; index < 4; ++index) {
        auto added = rig.objects.AddElement(access, line, dialogue.contexts);
        REQUIRE(added && added.Value() == index);
    }

    const AssetId both[] = {Player, Queen};
    const AssetId swapped[] = {Queen, Player};
    const auto fill = [&](usize index, const AssetId* targets, usize count) noexcept {
        DialogueContextMapping& data = dialogue.contexts[index];
        bool done = static_cast<bool>(data.speaker.TryAssign(Guard, ""));
        for (usize listener = 0; listener < count; ++listener) {
            SoftObjectRef<DialogueVoice> target(allocator);
            done = done && target.TryAssign(targets[listener], "") &&
                   data.targets.TryPushBack(Move(target));
        }

        return done;
    };
    REQUIRE(fill(1, both, 2) && fill(2, swapped, 1) && fill(3, both, 2));
    DialogueContextMapping& mapping = dialogue.contexts[1];
    REQUIRE(
        rig.objects.SetElementReference(access, line, dialogue.contexts, 1, mapping.clip, clip));

    const auto find = [&](AssetId speaker, const AssetId* targets, usize count) noexcept {
        return dialogue.FindContext(speaker, Span<const AssetId>(targets, count));
    };
    auto first = find(Guard, both, 2);
    REQUIRE(first);
    CHECK(first.Value() == 1);
    auto second = find(Guard, swapped, 1);
    REQUIRE(second);
    CHECK(second.Value() == 2);
    CHECK(find(Guard, swapped, 2).Error() == ErrorCode::NotFound);
    CHECK(find(Guard, both, 0).Error() == ErrorCode::NotFound);
    CHECK(find(Player, both, 2).Error() == ErrorCode::NotFound);
    CHECK(find(AssetId{}, both, 2).Error() == ErrorCode::InvalidArgument);

    // 자막은 문맥 글자 → 줄의 자막 → 말하는 글자 순이고, 켠 것만 쓴다. 색인 밖은 줄의 글자다.
    const auto subtitleIs = [&](uint32 index, const Text& expected) noexcept {
        return dialogue.SubtitleFor(index).IsIdentical(expected);
    };
    dialogue.spokenText = Text::FromValue("Spoken");
    dialogue.subtitleText = Text::FromValue("Subtitle");
    mapping.text = Text::FromValue("Context");
    CHECK(subtitleIs(1, dialogue.spokenText));
    dialogue.overrideSubtitle = true;
    CHECK(subtitleIs(1, dialogue.subtitleText));
    mapping.overrideText = true;
    CHECK(subtitleIs(1, mapping.text));
    CHECK(subtitleIs(2, dialogue.subtitleText));
    CHECK(subtitleIs(4, dialogue.subtitleText));

    dialogue.subtitlePriority = 4.0f;
    auto made = dialogue.MakePlayable(1, allocator, rig.objects, access);
    REQUIRE(made);
    const SoundPlayable& playable = *made.Value().Get();
    CHECK(playable.volume == 0.5f && playable.FrameCount() == VoiceFrames);
    REQUIRE(playable.subtitles && playable.subtitles->entries.Size() == 1);
    const SubtitleValue& subtitle = playable.subtitles->entries[0];
    CHECK(subtitle.text.IsIdentical(mapping.text));
    CHECK(subtitle.priority == 4.0f && subtitle.type == SubtitleType::Subtitle);
    CHECK(subtitle.durationMode == SubtitleDurationMode::SoundDuration);

    // 빈 문맥·음성 없는 문맥·색인 밖, 유한하지 않은 우선순위.
    CHECK(dialogue.MakePlayable(0, allocator, rig.objects, access).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(dialogue.MakePlayable(2, allocator, rig.objects, access).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(dialogue.MakePlayable(4, allocator, rig.objects, access).Error() ==
          ErrorCode::InvalidArgument);
    dialogue.subtitlePriority = Infinite();
    CHECK(dialogue.MakePlayable(1, allocator, rig.objects, access).Error() ==
          ErrorCode::InvalidArgument);
    dialogue.subtitlePriority = DefaultSubtitlePriority;

    // 글자가 비면 clip 자막도 쓰지 않고 자막 없이 재생한다.
    mapping.text.Reset();
    auto silent = dialogue.MakePlayable(1, allocator, rig.objects, access);
    REQUIRE(silent);
    CHECK(!silent.Value().Get()->subtitles);
}

} // namespace audio_dialogue_asset_tests_file
