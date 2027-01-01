#pragma once

#include <Audio/AudioOutputDevice.h>

// 출력 장치 로그에 쓰는 글이다(Docs/Design/AudioSystem 3.68.2절).
namespace rocks::audio {

// 연 장치의 이름이다. Null이면 "none", backend가 이름을 모르면 "unknown"이다.
inline const char* OutputDeviceLabel(const AudioOutputDeviceInfo& info) noexcept {
    if (info.usingNull) {
        return "none";
    }

    return info.deviceName[0] != '\0' ? info.deviceName : "unknown";
}

// 그 장치를 어떻게 골랐는지다: 설정이나 사용자가 고른 장치, 시스템 기본 장치, 장치 없음.
inline const char* OutputDeviceChoice(const AudioOutputDeviceInfo& info) noexcept {
    if (info.usingNull) {
        return "no output";
    }

    return info.device.IsDefault() ? "system default" : "selected";
}

} // namespace rocks::audio
