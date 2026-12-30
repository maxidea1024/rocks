#pragma once

#include <Audio/AudioOutput.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>

#include <miniaudio.h>

// 출력·입력 backend가 함께 쓰는 miniaudio context 도움 함수다(Docs/Design/AudioSystem 3.34.2·
// 3.57.45.7절). miniaudio 타입을 쓰므로 이 모듈 안에서만 본다.
namespace rocks::audio::miniaudio_support {

// 장치 id 문자열 칸 크기(NUL 포함)다.
inline constexpr usize DeviceIdTextBytes = MaxAudioDeviceIdBytes + 1;

// context backend 고르기다.
// - Device: 이 빌드에 켜진 장치 backend(WASAPI·Core Audio·AAudio·OpenSL ES) 가운데 첫 성공이다.
//   null backend는 넣지 않는다(장치가 없을 때 조용히 null로 가지 않게 — 실패를 돌려준다).
// - Null: miniaudio null backend 하나다(wall-clock 타이머 스레드 — 장치 없는 시험용).
enum class MiniaudioBackendChoice : uint8 {
    Device,
    Null
};

// choice의 backend 목록으로 context를 연다. 고를 backend가 없으면 MA_NO_BACKEND다.
ma_result InitMiniaudioContext(ma_context& context, const ma_context_config& config,
                               MiniaudioBackendChoice choice) noexcept;

// context를 여닫을 때 iOS 오디오 세션을 바꾸지 않게 한다. 세션은 MiniaudioSession.h가 다룬다. 다른
// 플랫폼에서는 하는 일이 없다.
void LeaveAudioSessionAlone(ma_context_config& config) noexcept;

// backend의 ma_device_id를 문자열로 옮긴다(3.34.3절 표). 길이(NUL 제외)이고, 칸에 다 들어가지
// 않거나 모르는 backend면 0이다.
usize EncodeMiniaudioDeviceId(ma_backend backend, const ma_device_id& id, Span<char> out) noexcept;

// type 목록(재생 또는 capture)에서 같은 id의 장치를 찾는다. ma_result를 돌려준다(목록 실패는 그
// 값, 없으면 MA_DOES_NOT_EXIST).
ma_result FindMiniaudioDevice(ma_context& context, ma_device_type type, const AudioDeviceId& wanted,
                              ma_device_id& found) noexcept;

} // namespace rocks::audio::miniaudio_support
