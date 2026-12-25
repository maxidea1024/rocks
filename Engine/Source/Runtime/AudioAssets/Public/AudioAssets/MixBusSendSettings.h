#pragma once

#include <AudioAssets/MixBusTypes.h>
#include <Meta/Annotations.h>

namespace rocks {

// 버스 send 하나의 값 설정이다(Docs/Design/AudioSystem 3.45.7절, UE FSoundSubmixSendInfoBase에서
// 버스 참조와 곡선을 뺀 것). 에셋의 send(MixBusSend — 하드 참조), 리버브 존의 send(ZoneBusSend —
// soft 참조), 재생 스냅숏(MixBusSendValue)이 이것을 잇고 버스와 곡선만 저마다 둔다.
ROCKS_STRUCT()
struct MixBusSendSettings {
    ROCKS_GENERATED_BODY()

    // level을 정하는 방법이다(UE SendLevelControlMethod, 기본 Constant).
    ROCKS_PROPERTY(Edit, Category = "Bus Send", DisplayName = "Send Level Control Method")
    MixBusSendLevelMethod levelMethod = MixBusSendLevelMethod::Constant;
    // Constant의 level(≥ 0)과 [0, 1] 자르기 끄기다(UE SendLevel·DisableManualSendClamp).
    ROCKS_PROPERTY(Edit, Category = "Bus Send", DisplayName = "Send Level", Min = 0,
                   ShowIf = "levelMethod == MixBusSendLevelMethod::Constant")
    float level = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Bus Send", DisplayName = "Disable Send Level Clamp",
                   ShowIf = "levelMethod == MixBusSendLevelMethod::Constant")
    bool disableLevelClamp = false;
    // DistanceLinear의 level 범위(UE MinSendLevel·MaxSendLevel)와 거리 방법의 거리 범위(cm, ≥ 0 —
    // UE MinSendDistance·MaxSendDistance)다.
    ROCKS_PROPERTY(Edit, Category = "Bus Send", DisplayName = "Send Level Min",
                   ShowIf = "levelMethod == MixBusSendLevelMethod::DistanceLinear")
    float minLevel = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Bus Send", DisplayName = "Send Level Max",
                   ShowIf = "levelMethod == MixBusSendLevelMethod::DistanceLinear")
    float maxLevel = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Bus Send", DisplayName = "Send Distance Min", Min = 0,
                   Units = "Centimeters", ShowIf = "levelMethod != MixBusSendLevelMethod::Constant")
    float minDistance = DefaultMixBusSendMinDistance;
    ROCKS_PROPERTY(Edit, Category = "Bus Send", DisplayName = "Send Distance Max", Min = 0,
                   Units = "Centimeters", ShowIf = "levelMethod != MixBusSendLevelMethod::Constant")
    float maxDistance = DefaultMixBusSendMaxDistance;
    // send 필터(Hz, [MinMixBusSendFilterHz, MaxMixBusSendFilterHz] — UE bEnableLPFCutoff·
    // LPFCutoff·bEnableHPFCutoff·HPFCutoff)다.
    ROCKS_PROPERTY(Edit, Category = "HPF/LPF", InlineToggle) bool lowPassEnabled = false;
    ROCKS_PROPERTY(Edit, Category = "HPF/LPF", DisplayName = "LPF Cutoff", Min = 20, Max = 20000,
                   Step = 0.1, Units = "Hertz", EnableIf = "lowPassEnabled")
    float lowPassHz = MaxMixBusSendFilterHz;
    ROCKS_PROPERTY(Edit, Category = "HPF/LPF", InlineToggle) bool highPassEnabled = false;
    ROCKS_PROPERTY(Edit, Category = "HPF/LPF", DisplayName = "HPF Cutoff", Min = 20, Max = 20000,
                   Step = 0.1, Units = "Hertz", EnableIf = "highPassEnabled")
    float highPassHz = MinMixBusSendFilterHz;
    // 신호 지점이다(UE SendStage, 기본 post).
    ROCKS_PROPERTY(Edit, Category = "Bus Send", DisplayName = "Send Stage")
    MixBusSendStage stage = MixBusSendStage::PostAttenuation;

    friend bool operator==(const MixBusSendSettings&, const MixBusSendSettings&) noexcept = default;
};

} // namespace rocks
