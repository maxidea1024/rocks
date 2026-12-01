#pragma once

#include <Base/NumericLimits.h>
#include <Core/Hash/TypeHash.h>
#include <Object/ObjectHandle.h>

// 재생 스냅숏의 동시 발음 키(Docs/Design/AudioSystem 3.41.2절)다. 객체 handle 전체(Registry·slot·
// generation)의 실행 중 해시라 World·Registry 사이에도 겹치지 않는다(UE UObject::GetUniqueID 대응).
// 0은 "키 없음"이라 피하고, 맨 위 ReservedAudioObjectKeyCount개는 엔진 키로 남긴다(3.48.3절 — 그
// 구간이면 그 수만큼 뺀다).
namespace rocks {

inline constexpr uint64 ReservedAudioObjectKeyCount = 256;
inline constexpr uint64 ReservedAudioObjectKeyBase =
    NumericLimits<uint64>::Max() - (ReservedAudioObjectKeyCount - 1);
// 엔진 리버브 버스(UE 마스터 리버브 submix)와 그 리버브 효과의 키다.
inline constexpr uint64 ReverbReturnBusKey = ReservedAudioObjectKeyBase + 1;
inline constexpr uint64 ReverbReturnPresetKey = ReservedAudioObjectKeyBase + 2;

inline bool IsReservedAudioObjectKey(uint64 key) noexcept {
    return key >= ReservedAudioObjectKeyBase;
}

inline uint64 AudioObjectKey(ObjectHandle handle) noexcept {
    uint64 key = Hash<ObjectHandle>{}(handle);
    if (IsReservedAudioObjectKey(key)) {
        key -= ReservedAudioObjectKeyCount;
    }

    return key != 0 ? key : 1;
}

} // namespace rocks
