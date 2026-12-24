#pragma once

#include <AudioAssets/MixBus.h>
#include <AudioAssets/MixBusSendSettings.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 리버브 존 안의 소리에 더하는 버스 send 하나다(Docs/Design/AudioSystem 3.63.9절, UE
// FAudioVolumeSubmixSendSettings의 원소). 분류의 applyAmbientVolumes가 켜진 소리만 받는다.
ROCKS_STRUCT()
struct ROCKS_ENGINEAUDIO_API ZoneBusSend : public MixBusSendSettings {
    ROCKS_GENERATED_BODY()

    explicit ZoneBusSend(Allocator& allocator) noexcept : bus(allocator), levelCurve(allocator) {
    }

    // allocator로 깊이 복사한다. 오류: 할당 실패.
    Result<ZoneBusSend> TryClone(Allocator& allocator) const noexcept;

    // 켜면 리스너가 같은 영역에 있을 때, 끄면 다른 곳에 있을 때 쓴다(UE ListenerLocationState).
    ROCKS_PROPERTY(Edit, Category = "Bus Send", DisplayAfter = "levelMethod",
                   Help = "Use the send while the listener is inside the zone. Off uses it while "
                          "the listener is outside.")
    bool listenerInside = true;
    ROCKS_PROPERTY(Edit, Category = "Bus Send", DisplayAfter = "levelMethod")
    SoftObjectRef<MixBus> bus;
    // DistanceCurve의 곡선(X = 정규화 거리 0–1, Y = level)이다. 비었으면 그 send는 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Bus Send", DisplayName = "Custom Send Level Curve",
                   DisplayAfter = "maxDistance",
                   ShowIf = "levelMethod == MixBusSendLevelMethod::DistanceCurve")
    SoftObjectRef<FloatCurveAsset> levelCurve;
};

} // namespace rocks
