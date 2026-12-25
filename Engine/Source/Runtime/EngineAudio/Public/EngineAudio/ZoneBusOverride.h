#pragma once

#include <AudioAssets/BusEffectPreset.h>
#include <AudioAssets/MixBus.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 리버브 존이 바꾸는 버스 효과 하나다(Docs/Design/AudioSystem 3.63.9절, UE
// FAudioVolumeSubmixOverrideSettings). 리스너가 영역에 있는 동안 bus의 효과를 effects로 바꾼다.
// 쓸 효과가 하나도 없으면 그 버스는 바꾸지 않는다.
ROCKS_STRUCT()
struct ROCKS_ENGINEAUDIO_API ZoneBusOverride {
    ROCKS_GENERATED_BODY()

    explicit ZoneBusOverride(Allocator& allocator) noexcept : bus(allocator), effects(allocator) {
    }

    // allocator로 깊이 복사한다. 오류: 할당 실패.
    Result<ZoneBusOverride> TryClone(Allocator& allocator) const noexcept;

    ROCKS_PROPERTY(Edit, Category = "Bus Override", Help = "Mix bus whose effects are replaced.")
    SoftObjectRef<MixBus> bus;
    // 순서대로 지난다. 빈 칸은 건너뛴다(8 = audio::MaxBusEffects).
    ROCKS_PROPERTY(Edit, Category = "Bus Override", MaxElements = 8,
                   Help = "Effects used while the listener is inside the zone.")
    Array<SoftObjectRef<BusEffectPreset>> effects;
    ROCKS_PROPERTY(Edit, Category = "Bus Override", Min = 0, Units = "Seconds",
                   Help = "Time to crossfade to the new effects.")
    float crossfadeTime = 0.0f;
};

} // namespace rocks
