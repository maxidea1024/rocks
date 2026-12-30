#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>

// 플랫폼 장치 알림 감시자다(Docs/Design/AudioSystem 3.50.8절 AU9b). miniaudio는 자동 reroute를 끈
// 설정에서 재생 장치 상태 변경을 보지 않으므로(Windows) Rocks가 OS 알림을 직접 받아 원자 표지로
// 남긴다. Windows는 IMMNotificationClient(Win64/MiniaudioWindowsWatcher.cpp), 그 밖은 감시자가
// 없다(Generic — 상태 확인과 miniaudio 알림만).
namespace rocks::audio::miniaudio_support {

class MiniaudioDeviceWatcher {
public:
    virtual ~MiniaudioDeviceWatcher() = default;

    // 쌓인 AudioDeviceEvent* bit를 읽고 지운다(아무 스레드).
    virtual uint32 TakeEvents() noexcept = 0;
};

// 감시자를 만든다. openedEndpointId는 열린 WASAPI endpoint id(NUL로 끝나는 UTF-16 — 그 장치의 제거·
// 비활성을 Lost로 본다), followDefault는 기본 장치로 열었는지(기본 재생 장치 변경을
// DefaultChanged로 본다)다. 플랫폼에 감시자가 없거나 등록하지 못하면 빈 값이다(상태 확인만 남는다 —
// 실패 원인은 감시자 구현이 로그로 남긴다).
UniquePtr<MiniaudioDeviceWatcher> CreateMiniaudioDeviceWatcher(Allocator& allocator,
                                                               const char16_t* openedEndpointId,
                                                               bool followDefault) noexcept;

} // namespace rocks::audio::miniaudio_support
