#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <World/Camera/Lens/PlateCropSettings.h>

namespace rocks {

// 이름 붙은 프리셋이다(UE FNamedPlateCropPreset — 37.11.2절, 표시 이름은 편집기 때 — 37.7절 25항).
ROCKS_STRUCT()
struct NamedPlateCropPreset {
    ROCKS_GENERATED_BODY()

    explicit NamedPlateCropPreset(Allocator& allocator) noexcept : name(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Preset", Help = "Name of the preset.") String name;
    ROCKS_PROPERTY(Edit, Category = "Preset") PlateCropSettings cropSettings;
};

} // namespace rocks
