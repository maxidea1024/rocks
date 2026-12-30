#pragma once

#include <AbilityCues/CueAttach.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>

namespace rocks {

// CuePlacement의 실행 값이다(Docs/Design/Abilities 8.4절).
struct CuePlacementTemplate {
    explicit CuePlacementTemplate(Allocator& allocator) noexcept : socket(allocator) {
    }

    // 비면 대상 컴포넌트의 자리다.
    String socket;
    CueAttach attach = CueAttach::None;
    // 있으면 대상을 따르지 않는 값이다.
    Optional<Quatd> rotation{};
    Optional<Vec3d> scale{};
};

} // namespace rocks
