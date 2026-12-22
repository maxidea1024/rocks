#pragma once

#include <AssetRuntime/Package.h>
#include <AudioAssets/DialogueContextMapping.h>
#include <AudioAssets/SoundSourceRef.h>
#include <AudioAssets/SubtitleTypes.h>
#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/StructRefArray.h>

namespace rocks {

class ObjectRegistry;

// 대사 한 줄이다(Docs/Design/AudioSystem 3.59.2절, UE UDialogueWave). 글자 하나와, 말하는 이·듣는
// 이마다의 음성을 가진다. 재생하면 음성에 자막이 붙는다.
//
// 사용 예:
//   const AssetId listeners[] = {player.Id()};
//   auto context = line.FindContext(guard.Id(), Span<const AssetId>(listeners, 1));
//   auto sound = line.MakePlayable(context.Value(), allocator, registry, access);
//   (void)audio->PlayAt(sound.Value(), guardPosition);   // 소리와 자막이 함께 나온다
//
// 언어: 음성은 clip의 언어별 에셋 판이고(쿠킹한 게임의 로더가 고른다) 글자는 Text 번역이다. 이
// 클래스는 언어를 보지 않는다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API DialogueLine final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit DialogueLine(Allocator& allocator) noexcept
        : contexts(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          voiceActorDirection(allocator)
#endif
    {
    }

    // 음성이 말하는 글자다. 자막을 따로 정하지 않으면 자막으로도 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Script", DisplayName = "Spoken Text") Text spokenText;
    ROCKS_PROPERTY(Edit, Category = "Script", InlineToggle) bool overrideSubtitle = false;
    ROCKS_PROPERTY(Edit, Category = "Script", DisplayName = "Subtitle Override",
                   EnableIf = "overrideSubtitle",
                   Help = "Subtitle shown instead of the spoken text.")
    Text subtitleText;
    ROCKS_PROPERTY(Edit, Category = "Script", DisplayName = "Subtitle Priority")
    float subtitlePriority = DefaultSubtitlePriority;
    // 성인용 내용이다. 재생을 막지는 않는다(게임이 보고 정한다 — UE bMature).
    ROCKS_PROPERTY(Edit, Category = "Filter",
                   Help = "Marks mature content. Playback is not blocked.")
    bool mature = false;
    // 말하는 이·듣는 이마다의 음성이다.
    ROCKS_PROPERTY(Edit, Category = "Dialogue Contexts")
    StructRefArray<DialogueContextMapping> contexts;

#if ROCKS_WITH_EDITOR_DATA
    // 성우에게 주는 지시다(번역하지 않고 녹음 대본에 싣는다).
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Script", DisplayName = "Voice Actor Direction")
    String voiceActorDirection;
#endif

    // 말하는 이가 speaker이고 듣는 이가 targets와 순서까지 같은 첫 문맥의 색인이다(DialogueVoice의
    // Id()를 넘긴다). 오류: speaker가 null이면 InvalidArgument, 없으면 NotFound.
    Result<uint32> FindContext(AssetId speaker, Span<const AssetId> targets) const noexcept;

    // index번째 문맥의 자막 글자다(문맥 글자 → 줄의 자막 → 말하는 글자, 켠 것 중 앞). index가
    // 밖이면 줄의 글자다. 이 객체를 바꾸기 전까지 유효하다.
    const Text& SubtitleFor(uint32 index) const noexcept;

    // index번째 문맥의 음성에 자막을 붙인 재생 스냅숏이다. 볼륨·감쇠·분류 등은 clip 값이고, clip에
    // 붙은 자막은 쓰지 않는다. 오류: index 밖·clip 없음·유한하지 않은 subtitlePriority
    // InvalidArgument, 그 밖은 SoundSource::MakePlayable과 같다(PCM이 없으면 NotReady).
    Result<SoundSourceRef> MakePlayable(uint32 index, Allocator& allocator,
                                        ObjectRegistry& registry,
                                        const ObjectAccessContext& access) const noexcept;
};

} // namespace rocks
