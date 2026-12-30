#include "../MiniaudioDeviceWatcher.h"

// Windows 밖에는 Rocks 장치 감시자가 없다(Docs/Design/AudioSystem 3.50.8절 — macOS Core Audio는
// 기본 장치로 열면 miniaudio가 따라가고, AAudio는 miniaudio rerouted 알림, 그 밖은 상태 확인이다).
namespace rocks::audio::miniaudio_support {

UniquePtr<MiniaudioDeviceWatcher> CreateMiniaudioDeviceWatcher(Allocator& allocator,
                                                               const char16_t* openedEndpointId,
                                                               bool followDefault) noexcept {
    (void)allocator;
    (void)openedEndpointId;
    (void)followDefault;
    return {};
}

} // namespace rocks::audio::miniaudio_support
