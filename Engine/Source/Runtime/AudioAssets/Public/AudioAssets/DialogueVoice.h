#pragma once

#include <AssetRuntime/Package.h>
#include <AudioAssets/DialogueTypes.h>

namespace rocks {

// 대사를 말하거나 듣는 이다(Docs/Design/AudioSystem 3.59.2절, UE UDialogueVoice). 등장인물마다
// 하나 만든다. 실행 중에는 DialogueLine의 문맥을 가리는 키이고, 성·수는 번역자와 녹음 대본에 준다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API DialogueVoice final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit DialogueVoice(Allocator& allocator) noexcept {
        (void)allocator;
    }

    ROCKS_PROPERTY(Edit, Category = "Dialogue Voice")
    GrammaticalGender gender = GrammaticalGender::Neuter;
    ROCKS_PROPERTY(Edit, Category = "Dialogue Voice")
    GrammaticalNumber plurality = GrammaticalNumber::Singular;
};

} // namespace rocks
