#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <World/Camera/Lens/NamedFilmbackPreset.h>
#include <World/Camera/Lens/NamedLensPreset.h>
#include <World/Camera/Lens/NamedPlateCropPreset.h>

namespace rocks {

// 시네마틱 카메라 프리셋 설정 섹션이다(branch Engine, 섹션 CinematicCamera — UE
// UCineCameraSettings, 37.11.2절). 값은 Engine/Config/Engine.json5(UE BaseEngine.ini와 같은
// 프리셋)이고 등록은 World 모듈 진입점의 RegisterSettings가 한다.
//
// 사용 예:
//   const auto& settings = context.Get<CinematicCameraSettings>();
//   if (const CameraLensSettings* lens = FindLensPreset(settings, settings.defaultLensPresetName))
//   {
//       ...
//   }
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "CinematicCamera"),
             DisplayName = "Cinematic Camera")
struct CinematicCameraSettings {
    ROCKS_GENERATED_BODY()

    static constexpr double DefaultLensFocalLength = 35.0;
    static constexpr double DefaultLensFStop = 2.8;

    explicit CinematicCameraSettings(Allocator& allocator) noexcept
        : filmbackPresets(allocator), defaultFilmbackPreset(allocator), lensPresets(allocator),
          defaultLensPresetName(allocator), cropPresets(allocator),
          defaultCropPresetName(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Filmback", ElementTitle = "name")
    Array<NamedFilmbackPreset> filmbackPresets;
    ROCKS_PROPERTY(Edit, Category = "Filmback",
                   Help = "Filmback preset a new cinematic camera starts with.")
    String defaultFilmbackPreset;
    ROCKS_PROPERTY(Edit, Category = "Lens", ElementTitle = "name")
    Array<NamedLensPreset> lensPresets;
    ROCKS_PROPERTY(Edit, Category = "Lens",
                   Help = "Lens preset a new cinematic camera starts with.")
    String defaultLensPresetName;
    ROCKS_PROPERTY(Edit, Category = "Crop", ElementTitle = "name")
    Array<NamedPlateCropPreset> cropPresets;
    ROCKS_PROPERTY(Edit, Category = "Crop",
                   Help = "Crop preset a new cinematic camera starts with.")
    String defaultCropPresetName;
    ROCKS_PROPERTY(Edit, Category = "Lens",
                   Help = "Focal length a new cinematic camera starts with, in mm.")
    double defaultLensFocalLength = DefaultLensFocalLength;
    ROCKS_PROPERTY(Edit, Category = "Lens", Help = "Aperture a new cinematic camera starts with.")
    double defaultLensFStop = DefaultLensFStop;
};

// 이름이 name인 첫 프리셋 값이다(없으면 null — UE SetFilmbackPresetByNameInternal). 포인터는
// settings가 바뀌거나 사라질 때까지 유효하다.
ROCKS_WORLD_API const CameraFilmbackSettings*
FindFilmbackPreset(const CinematicCameraSettings& settings, StringView name) noexcept;
ROCKS_WORLD_API const CameraLensSettings* FindLensPreset(const CinematicCameraSettings& settings,
                                                         StringView name) noexcept;
ROCKS_WORLD_API const PlateCropSettings* FindCropPreset(const CinematicCameraSettings& settings,
                                                        StringView name) noexcept;

// 값이 같은 첫 프리셋 이름이다(없으면 빈 뷰 — UE GetFilmbackPresetName). 뷰는 settings가 바뀌거나
// 사라질 때까지 유효하다.
ROCKS_WORLD_API StringView FilmbackPresetNameOf(const CinematicCameraSettings& settings,
                                                const CameraFilmbackSettings& filmback) noexcept;
ROCKS_WORLD_API StringView LensPresetNameOf(const CinematicCameraSettings& settings,
                                            const CameraLensSettings& lens) noexcept;
ROCKS_WORLD_API StringView CropPresetNameOf(const CinematicCameraSettings& settings,
                                            const PlateCropSettings& crop) noexcept;

} // namespace rocks
