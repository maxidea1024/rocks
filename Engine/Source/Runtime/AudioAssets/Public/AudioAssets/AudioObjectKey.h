#pragma once

#include <AssetRuntime/Package.h>
#include <Base/NumericLimits.h>
#include <Core/Hash/TypeHash.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

// 재생 스냅숏의 키(Docs/Design/AudioSystem 3.41.2절)다. 만드는 길이 둘이다.
// - 객체 handle(Registry·slot·generation)의 해시: World·Registry 사이에도 겹치지 않는다(UE
//   UObject::GetUniqueID 대응). 분류, 버스, 감쇠, 동시 발음 그룹이 쓴다.
// - 에셋 id의 해시: 같은 에셋이면 다시 읽은 객체나 다른 Registry의 객체도 키가 같다. 모듈레이터,
//   믹스, 신호 버스가 쓴다(3.60c.4절).
// 0은 "키 없음"이라 피하고, 맨 위 ReservedAudioObjectKeyCount개는 엔진 키로 남긴다(3.48.3절).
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

// 해시 값을 쓸 수 있는 키로 옮긴다(0과 예약 구간을 피한다).
inline uint64 AudioKeyFromHash(uint64 hash) noexcept {
    const uint64 key = IsReservedAudioObjectKey(hash) ? hash - ReservedAudioObjectKeyCount : hash;
    return key != 0 ? key : 1;
}

inline uint64 AudioObjectKey(ObjectHandle handle) noexcept {
    return AudioKeyFromHash(Hash<ObjectHandle>{}(handle));
}

// 객체를 읽지 않고 키만 필요할 때 쓴다. id는 null이 아니어야 한다.
inline uint64 AudioObjectKey(AssetId id) noexcept {
    return AudioKeyFromHash(Hash<Guid>{}(id.value));
}

// 에셋 id의 키다. 실행 중에 만든 객체처럼 id가 없으면 handle의 키다.
inline uint64 AudioObjectKey(const Asset& asset) noexcept {
    return asset.Id().IsNull() ? AudioObjectKey(asset.Handle()) : AudioObjectKey(asset.Id());
}

} // namespace rocks
