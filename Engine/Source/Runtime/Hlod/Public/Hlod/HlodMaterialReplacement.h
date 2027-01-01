#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class MaterialBase;

// 굽지 못하는 머티리얼 하나를 대신할 머티리얼이다(Docs/Design/Hlod 4.6.3절).
ROCKS_STRUCT()
struct HlodMaterialReplacement {
    ROCKS_GENERATED_BODY()

    explicit HlodMaterialReplacement(Allocator& allocator) noexcept
        : source(allocator), replacement(allocator) {
    }

    // 소스 물체가 쓰는 머티리얼이다.
    ROCKS_PROPERTY(Edit, Category = "Material", Help = "Material the source objects use.")
    SoftObjectRef<MaterialBase> source;
    // 굽기가 대신 평가할 머티리얼이다.
    ROCKS_PROPERTY(Edit, Category = "Material", Help = "Material that is baked instead.")
    SoftObjectRef<MaterialBase> replacement;
};

} // namespace rocks
