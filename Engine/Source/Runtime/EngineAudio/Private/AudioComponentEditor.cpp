#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AttenuationArea.h"
#include "ComponentAudioAssets.h"
#include "ControlBatch.h"

#include <AudioAssets/AttenuationSettings.generated.h>
#include <AudioAssets/AttenuationSettings.h>
#include <AudioAssets/SoundSource.generated.h>
#include <AudioAssets/SoundSource.h>
#include <Core/Move.h>
#include <EngineAudio/AudioComponent.h>
#include <Object/ObjectRegistry.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Primitives/ShapeLineList.h>

// 에디터 뷰포트에서 소리를 보여 주는 부분이다(Docs/Design/AudioSystem 3.63.13절).
namespace rocks {

namespace {

// 자동으로 재생하지 않는 소리의 아이콘 색이다.
constexpr Color ManualSoundTint = Color(128, 128, 128);

// 열린 object(사운드 또는 감쇠)의 감쇠다. 사운드에 감쇠가 없으면 빈 참조다.
Result<SoundAttenuationRef> AttenuationOf(ObjectRegistry& registry, ObjectHandle object,
                                          Allocator& allocator) noexcept {
    using Made = Result<SoundAttenuationRef>;
    const ObjectAccessContext access = registry.OwnerAccess();
    ObjectHandle settings = object;
    {
        auto borrowed = registry.Resolve<SoundSource>(access, object);
        if (borrowed) {
            auto sound = borrowed.Value().Get();
            if (!sound) {
                return Made::Failure(sound.Error());
            }

            settings = sound.Value()->attenuation.Handle();
            if (settings.IsNull()) {
                return Made::Success(SoundAttenuationRef{});
            }
        } else if (borrowed.Error() != ErrorCode::TypeMismatch) {
            return Made::Failure(borrowed.Error());
        }
    }

    auto borrowed = registry.Resolve<AttenuationSettings>(access, settings);
    if (!borrowed) {
        return Made::Failure(borrowed.Error());
    }

    auto attenuation = borrowed.Value().Get();
    return attenuation ? attenuation.Value()->MakeRef(allocator, registry, access)
                       : Made::Failure(attenuation.Error());
}

} // namespace

Result<SoundAttenuationRef>
engine_audio_detail::ReadShownAttenuation(const ComponentAssetReady& ready) noexcept {
    using Made = Result<SoundAttenuationRef>;
    return ShareAudioAssetValue<SoundAttenuationRef>(ready, [&ready]() noexcept -> Made {
        Made made = Made::Failure(ErrorCode::NotFound);
        auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
            made = AttenuationOf(ready.manager->Registry(), object, *ready.allocator);
        });
        return opened ? Move(made) : Made::Failure(opened.Error());
    });
}

void AudioComponent::ApplyShownAttenuation(const ComponentAssetReady& ready,
                                           SoundAttenuationRef attenuation) noexcept {
    if (soundAsset_.asset == ready.asset) {
        shownAttenuation_ = Move(attenuation);
    }
}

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
    if (attenuation == nullptr) {
        attenuation = sound_.IsValid() ? EffectiveAttenuation(attenuation_, *sound_.Get())
                                       : shownAttenuation_.Get();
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
