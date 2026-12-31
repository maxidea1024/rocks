#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// 머티리얼 static switch 값 하나다(파생 에셋 PlumeStaticSwitchMaterial 레시피 목록의 원소 —
// Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.5절). name은 머티리얼
// 매개변수 이름의 글이다.
struct PlumeStaticSwitchValue {
    explicit PlumeStaticSwitchValue(Allocator& allocator) noexcept : name(allocator) {
    }

    PlumeStaticSwitchValue(PlumeStaticSwitchValue&&) noexcept = default;
    PlumeStaticSwitchValue& operator=(PlumeStaticSwitchValue&&) noexcept = default;

    String name;
    bool value = false;
};

} // namespace rocks
