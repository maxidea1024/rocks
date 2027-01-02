#pragma once

#include <AbilityCues/CueRuntimeElement.h>
#include <Attenuation/ShapeAttenuationSettings.h>
#include <Core/Memory/Allocator.h>
#include <InputActions/Haptics/HapticEffect.h>
#include <Object/AssetId.h>

namespace rocks {

class GameplayWorldSubsystem;
struct WorldHapticOptions;

namespace detail {

// 연출의 자리에서 내는 HapticCueElement의 실행 객체다(Docs/Design/InputActions 10.6절).
class WorldHapticCueRuntime final : public CueRuntimeElement {
public:
    // attenuation이 null이면 거리와 상관없이 같은 세기다.
    WorldHapticCueRuntime(AssetId effect, AssetId attenuation, float intensity, bool looping,
                          Allocator& allocator) noexcept
        : effect_(effect), attenuation_(attenuation), intensity_(intensity), looping_(looping),
          allocator_(&allocator) {
    }

    // 월드의 진동이 없는 World면 아무것도 하지 않고 성공이다. 오류: 진동이나 감쇠를 읽지 못했으면
    // NotFound, 그 값의 잘못, 재생을 시작하지 못함.
    Result<void> Play(CuePlayContext& context) const noexcept override;

private:
    static Result<void> PlayAtPlace(CuePlayContext& context, GameplayWorldSubsystem& gameplay,
                                    const input::HapticEffect& effect,
                                    const WorldHapticOptions& options) noexcept;
    static Result<void> PlayAttached(CuePlayContext& context, GameplayWorldSubsystem& gameplay,
                                     const input::HapticEffect& effect,
                                     const WorldHapticOptions& options) noexcept;

    AssetId effect_;
    AssetId attenuation_;
    float intensity_;
    bool looping_;
    Allocator* allocator_;
};

} // namespace detail

} // namespace rocks
