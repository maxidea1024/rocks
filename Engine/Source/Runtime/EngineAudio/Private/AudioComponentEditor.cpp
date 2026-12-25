#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AttenuationArea.h"
#include "ControlBatch.h"

#include <EngineAudio/AudioComponent.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Primitives/ShapeLineList.h>

// 에디터 뷰포트에서 소리를 보여 주는 부분이다(Docs/Design/AudioSystem 3.63.13절).
namespace rocks {

namespace {

// 자동으로 재생하지 않는 소리의 아이콘 색이다.
constexpr Color ManualSoundTint = Color(128, 128, 128);

} // namespace

AssetId AudioComponent::EditorSprite() const noexcept {
    return editor_sprites::AudioComponent;
}

Color AudioComponent::EditorSpriteTint() const noexcept {
    return autoActivate ? Color::White() : ManualSoundTint;
}

void AudioComponent::AppendEditorSelectionLines(ShapeLineList& lines) const noexcept {
    if (!allowSpatialization) {
        return;
    }

    // 소리가 없어도 컴포넌트의 감쇠는 보여 준다. 소리를 고르기 전에 범위부터 맞출 수 있다.
    const SoundAttenuation* attenuation = attenuation_.Get();
    if (attenuation == nullptr && sound_.IsValid()) {
        attenuation = EffectiveAttenuation(attenuation_, *sound_.Get());
    }

    if (attenuation == nullptr || !attenuation->attenuate) {
        return;
    }

    engine_audio_detail::AppendAttenuationArea(lines,
                                               engine_audio_detail::AttenuationAreaOf(*attenuation),
                                               WorldLocation(), WorldQuaternion());
}

} // namespace rocks

#endif
