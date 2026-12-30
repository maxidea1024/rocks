#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>

namespace rocks {
class ModuleLoader;
} // namespace rocks

namespace sandbox {

// 마이크 loopback 길이 상한(초)이다.
inline constexpr rocks::uint32 MaxMicrophoneSeconds = 60;
inline constexpr rocks::uint32 DefaultMicrophoneSeconds = 10;

// 마이크 → 출력 loopback 확인이다(Docs/Design/AudioSystem 3.57.45.7절 — 사람 확인 경로). 출력·입력
// backend 레지스트리를 호스트 서비스로 올리고 엔진 모듈 묶음을 시작해(AudioMiniaudio가 factory와
// 권한 API를 넣는다), 런타임 권한 창이 있는 플랫폼은 권한을 요청해 답을 기다린 뒤, 기본 마이크를
// 기본 출력 장치로 seconds초 재생하고 계수(받은 frame·넘침·모자람·drift 버림)를 로그로 남긴다.
// 스피커로 들으면 하울링이 나므로 헤드폰으로 확인한다.
//
// 종료 코드: 0 = 마이크를 열었고 PCM을 받았음, 1 = 실패(권한 거부·열기 실패·받은 PCM 없음), 2 =
// 마이크·backend가 없어 판정 불가(원래 오류를 로그에 남긴다).
int RunMicrophoneLoopback(rocks::Allocator& allocator, rocks::ModuleLoader& modules,
                          rocks::uint32 seconds) noexcept;

} // namespace sandbox
