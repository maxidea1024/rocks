#include <Audio/AudioCapture.h>

// 마이크 입력 backend 계약이다(Docs/Design/AudioSystem 3.57.45.2절).
ROCKS_DEFINE_HOST_SERVICE(rocks::audio::AudioCaptureBackendRegistry)

namespace rocks::audio {

const char* AudioCapturePermissionName(AudioCapturePermission permission) noexcept {
    switch (permission) {
    case AudioCapturePermission::NotDetermined:
        return "NotDetermined";
    case AudioCapturePermission::Pending:
        return "Pending";
    case AudioCapturePermission::Granted:
        return "Granted";
    case AudioCapturePermission::Denied:
        return "Denied";
    }

    return "Unknown";
}

} // namespace rocks::audio
