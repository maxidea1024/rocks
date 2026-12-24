#pragma once

#include <AudioAssets/SoundSourceRef.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace sandbox {

// 공중 항모 데모의 소리다(Docs/Design/SkyCarrierDemo.ko.md "소리"). SoundGraph를 C++로 조립하므로
// 음원 파일이 없다. 모두 끝나지 않는 반복 재생이다.
struct SkyCarrierSounds {
    // 배의 부양 팬(3D)이다.
    rocks::SoundSourceRef fan;
    // 드론 로터와 강습기 날개 팬(3D)이다.
    rocks::SoundSourceRef rotor;
    // 제트 기관(3D)이다. 파라미터는 SkyCarrierJetPower·SkyCarrierJetBehind다.
    rocks::SoundSourceRef jet;
    // 바람(2D 스테레오)이다. 파라미터는 SkyCarrierWindStrength·SkyCarrierWindCloud다.
    rocks::SoundSourceRef wind;
    // 강습기 조종석 안(2D 스테레오)이다.
    rocks::SoundSourceRef cockpit;
    // 링을 뚫고 지나는 굉음(2D 스테레오)이다: 충격음, 공기를 찢는 소리, 일그러진 화음, 종처럼 맑은
    // 가락 한 음. 파라미터는
    // SkyCarrierBlastHit·SkyCarrierBlastTail·SkyCarrierBlastStep·SkyCarrierBlastNote다.
    rocks::SoundSourceRef blast;
};

// 그래프 입력 이름이다(AudioEngineSubsystem::SetFloatParameter). 값은 모두 0–1이다.
// 추력이다.
inline constexpr rocks::StringView SkyCarrierJetPower = "Power";
// 듣는 쪽이 노즐 뒤에 있는 정도다. 뒤는 울림과 파열음, 앞은 터빈 고음이 크다.
inline constexpr rocks::StringView SkyCarrierJetBehind = "Behind";
inline constexpr rocks::StringView SkyCarrierWindStrength = "Strength";
// 구름에 잠긴 정도다. 1이면 높은 소리가 사라진다.
inline constexpr rocks::StringView SkyCarrierWindCloud = "Cloud";

// 굉음의 충격과 여운의 세기다. 부르는 쪽이 지나는 순간 1로 올리고 내린다.
inline constexpr rocks::StringView SkyCarrierBlastHit = "Hit";
inline constexpr rocks::StringView SkyCarrierBlastTail = "Tail";
// 화음의 으뜸음과 가락의 음(레에서 잰 반음)이다. 이 둘은 0–1이 아니다.
inline constexpr rocks::StringView SkyCarrierBlastStep = "Step";
inline constexpr rocks::StringView SkyCarrierBlastNote = "Note";

// 여섯 소리를 만든다. 오류: 그래프 조립 InvalidArgument(위치는 Error 로그), 할당 실패.
rocks::Result<SkyCarrierSounds> MakeSkyCarrierSounds(rocks::Allocator& allocator) noexcept;

} // namespace sandbox
