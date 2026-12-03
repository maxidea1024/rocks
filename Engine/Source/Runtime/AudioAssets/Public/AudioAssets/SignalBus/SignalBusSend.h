#pragma once

#include <AudioAssets/MixBusTypes.h>
#include <AudioAssets/SignalBus/SignalBusData.h>
#include <CurveAssets/FloatCurveSource.h>
#include <Meta/Annotations.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRefs.h>

// 신호 send 하나다(Docs/Design/AudioSystem 3.54.2절, UE FSoundSourceBusSendInfo —
// SoundSourceBusSend.h 33–81). 사운드의 세 신호 send 목록의 원소다. signalBus와 sound가 둘 다
// 있으면 둘 다에 같은 level로 보낸다(UE AudioMixerSource.cpp:764–806).
//
// 참조 struct다(ObjectRef — Hard): StructRefArray의 원소로만 둔다.
namespace rocks {

class ObjectRegistry;
class SignalBus;
class SignalBusSound;

ROCKS_STRUCT()
struct SignalBusSend {
    ROCKS_GENERATED_BODY()

    explicit SignalBusSend(Allocator& allocator) noexcept : levelCurve(allocator) {
    }

    ROCKS_PROPERTY() MixBusSendLevelMethod levelMethod = MixBusSendLevelMethod::Constant;
    // 대상 신호 버스(UE AudioBus)와 대상 신호 버스 사운드(UE SoundSourceBus — 그 사운드의 버스)다.
    ROCKS_PROPERTY() ObjectRef<SignalBus> signalBus;
    ROCKS_PROPERTY() ObjectRef<SignalBusSound> sound;
    // Constant level(≥ 0 — 계산은 [0, 1])이다.
    ROCKS_PROPERTY() float level = 1.0f;
    // DistanceLinear level 범위와 거리 방법의 거리 범위(cm, ≥ 0 — UE 기본 100·1000)다.
    ROCKS_PROPERTY() float minLevel = 0.0f;
    ROCKS_PROPERTY() float maxLevel = 1.0f;
    ROCKS_PROPERTY() float minDistance = DefaultMixBusSendMinDistance;
    ROCKS_PROPERTY() float maxDistance = DefaultMixBusSendMaxDistance;
    // DistanceCurve 곡선(X = 정규화 거리 0–1)이다.
    ROCKS_PROPERTY() FloatCurveSource levelCurve;
    // send 필터(Hz, 20–20000)다.
    ROCKS_PROPERTY() bool lowPassEnabled = false;
    ROCKS_PROPERTY() float lowPassHz = MaxMixBusSendFilterHz;
    ROCKS_PROPERTY() bool highPassEnabled = false;
    ROCKS_PROPERTY() float highPassHz = MinMixBusSendFilterHz;
};

// send 하나를 값으로 평탄화한다(대상마다 하나 — out에 0–2개를 붙인다). 둘 다 비면 Warning과 함께
// 건너뛴다. 오류: 대상을 찾지 못함·값 범위 밖 InvalidArgument, 곡선 평탄화 오류, out이 차면
// CapacityExceeded.
ROCKS_AUDIOASSETS_API Result<void>
AppendSignalBusSendValues(const SignalBusSend& send, audio::AudioSignalStage stage,
                          SignalBusSendValue* out, uint32 capacity, uint32& count,
                          Allocator& allocator, ObjectRegistry& registry,
                          const ObjectAccessContext& access) noexcept;

} // namespace rocks
