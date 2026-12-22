#pragma once

#include <AudioAssets/DialogueVoice.h>
#include <AudioAssets/SoundClip.h>
#include <Core/Containers/Array.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 대사 한 줄의 문맥 하나다: 누가 누구에게 말하면 어느 음성을 쓰는가(Docs/Design/AudioSystem
// 3.59.2절, UE FDialogueContextMapping).
//
// 참조 struct다(clip이 Hard): DialogueLine::contexts(StructRefArray)의 원소로만 둔다. 언어별
// 음성은 clip의 언어별 에셋 판이다(Docs/Design/Localization 6.5절). 여기에는 원본만 둔다.
ROCKS_STRUCT()
struct DialogueContextMapping {
    ROCKS_GENERATED_BODY()

    explicit DialogueContextMapping(Allocator& allocator) noexcept
        : speaker(allocator), targets(allocator) {
    }

    // 말하는 이다. 비었으면 이 문맥은 찾지 못한다. 목소리는 에셋 ID로만 비교하므로 로드하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Dialogue Context") SoftObjectRef<DialogueVoice> speaker;
    // 듣는 이다(순서까지 같아야 같은 문맥이다 — UE와 같다).
    ROCKS_PROPERTY(Edit, Category = "Dialogue Context") Array<SoftObjectRef<DialogueVoice>> targets;
    ROCKS_PROPERTY(Edit, Category = "Dialogue Context", DisplayName = "Sound Clip")
    ObjectRef<SoundClip> clip;
    // 켜면 이 문맥만 다른 자막을 쓴다. 듣는 이에 따라 번역이 달라져야 할 때(높임말·성 일치) 켠다.
    ROCKS_PROPERTY(Edit, Category = "Dialogue Context", InlineToggle) bool overrideText = false;
    ROCKS_PROPERTY(Edit, Category = "Dialogue Context", EnableIf = "overrideText",
                   Help = "Subtitle used only for this speaker and these listeners.")
    Text text;
};

} // namespace rocks
