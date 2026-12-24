#include "MiniaudioContext.h"

#include "MiniaudioSupport.h"

#include <Platform/Memory.h>

namespace rocks::audio::miniaudio_support {

ma_result InitMiniaudioContext(ma_context& context, const ma_context_config& config,
                               MiniaudioBackendChoice choice) noexcept {
    ma_backend enabled[MA_BACKEND_COUNT];
    size_t enabledCount = 0;
    const ma_result listed = ma_get_enabled_backends(enabled, MA_BACKEND_COUNT, &enabledCount);
    if (listed != MA_SUCCESS) {
        return listed;
    }

    const bool wantNull = choice == MiniaudioBackendChoice::Null;
    ma_backend chosen[MA_BACKEND_COUNT];
    ma_uint32 chosenCount = 0;
    for (size_t index = 0; index < enabledCount; ++index) {
        if ((enabled[index] == ma_backend_null) == wantNull) {
            chosen[chosenCount++] = enabled[index];
        }
    }

    if (chosenCount == 0) {
        return MA_NO_BACKEND;
    }

    return ma_context_init(chosen, chosenCount, &config, &context);
}

void LeaveAudioSessionAlone(ma_context_config& config) noexcept {
    config.coreaudio.sessionCategory = ma_ios_session_category_none;
    config.coreaudio.noAudioSessionActivate = MA_TRUE;
    config.coreaudio.noAudioSessionDeactivate = MA_TRUE;
}

usize EncodeMiniaudioDeviceId(ma_backend backend, const ma_device_id& id, Span<char> out) noexcept {
    switch (backend) {
    case ma_backend_wasapi: {
        // ma_wchar_win32는 Windows에서 wchar_t(UTF-16), 그 밖에서는 ma_uint16이다. 단위별로 옮긴다.
        constexpr usize Units = sizeof(id.wasapi) / sizeof(id.wasapi[0]);
        char16_t units[Units];
        for (usize index = 0; index < Units; ++index) {
            units[index] = static_cast<char16_t>(id.wasapi[index]);
        }

        return EncodeUtf16DeviceId(units, Units, out);
    }
    case ma_backend_coreaudio:
        return EncodeTextDeviceId(id.coreaudio, sizeof(id.coreaudio), out);
    case ma_backend_aaudio:
        return EncodeIntegerDeviceId(id.aaudio, out);
    case ma_backend_opensl:
        return EncodeIntegerDeviceId(id.opensl, out);
    case ma_backend_null:
        return EncodeIntegerDeviceId(id.nullbackend, out);
    default:
        return EncodeTextDeviceId(nullptr, 0, out);
    }
}

ma_result FindMiniaudioDevice(ma_context& context, ma_device_type type, const AudioDeviceId& wanted,
                              ma_device_id& found) noexcept {
    ma_device_info* playback = nullptr;
    ma_uint32 playbackCount = 0;
    ma_device_info* capture = nullptr;
    ma_uint32 captureCount = 0;
    const ma_result listed =
        ma_context_get_devices(&context, &playback, &playbackCount, &capture, &captureCount);
    if (listed != MA_SUCCESS) {
        return listed;
    }

    const bool wantCapture = type == ma_device_type_capture;
    const ma_device_info* devices = wantCapture ? capture : playback;
    const ma_uint32 count = wantCapture ? captureCount : playbackCount;
    char text[DeviceIdTextBytes];
    for (ma_uint32 index = 0; index < count; ++index) {
        const usize length =
            EncodeMiniaudioDeviceId(context.backend, devices[index].id, Span<char>(text));
        if (length != 0 && platform::MemoryCompare(text, wanted.text, length + 1) == 0) {
            found = devices[index].id;
            return MA_SUCCESS;
        }
    }

    return MA_DOES_NOT_EXIST;
}

} // namespace rocks::audio::miniaudio_support
