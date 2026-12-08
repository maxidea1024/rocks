#include <World/Camera/Lens/CinematicCameraSettings.h>

namespace rocks {

namespace {

template <typename Preset, typename Value, typename Member>
const Value* FindByName(const Array<Preset>& presets, StringView name, Member member) noexcept {
    for (const Preset& preset : presets) {
        if (preset.name.View() == name) {
            return &(preset.*member);
        }
    }

    return nullptr;
}

template <typename Preset, typename Value, typename Member>
StringView FindByValue(const Array<Preset>& presets, const Value& value, Member member) noexcept {
    for (const Preset& preset : presets) {
        if (preset.*member == value) {
            return preset.name.View();
        }
    }

    return {};
}

} // namespace

const CameraFilmbackSettings* FindFilmbackPreset(const CinematicCameraSettings& settings,
                                                 StringView name) noexcept {
    return FindByName<NamedFilmbackPreset, CameraFilmbackSettings>(
        settings.filmbackPresets, name, &NamedFilmbackPreset::filmbackSettings);
}

const CameraLensSettings* FindLensPreset(const CinematicCameraSettings& settings,
                                         StringView name) noexcept {
    return FindByName<NamedLensPreset, CameraLensSettings>(settings.lensPresets, name,
                                                           &NamedLensPreset::lensSettings);
}

const PlateCropSettings* FindCropPreset(const CinematicCameraSettings& settings,
                                        StringView name) noexcept {
    return FindByName<NamedPlateCropPreset, PlateCropSettings>(settings.cropPresets, name,
                                                               &NamedPlateCropPreset::cropSettings);
}

StringView FilmbackPresetNameOf(const CinematicCameraSettings& settings,
                                const CameraFilmbackSettings& filmback) noexcept {
    return FindByValue(settings.filmbackPresets, filmback, &NamedFilmbackPreset::filmbackSettings);
}

StringView LensPresetNameOf(const CinematicCameraSettings& settings,
                            const CameraLensSettings& lens) noexcept {
    return FindByValue(settings.lensPresets, lens, &NamedLensPreset::lensSettings);
}

StringView CropPresetNameOf(const CinematicCameraSettings& settings,
                            const PlateCropSettings& crop) noexcept {
    return FindByValue(settings.cropPresets, crop, &NamedPlateCropPreset::cropSettings);
}

} // namespace rocks
