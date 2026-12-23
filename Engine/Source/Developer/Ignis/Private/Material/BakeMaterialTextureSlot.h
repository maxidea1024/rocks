#pragma once

#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::bake_material {

// Texture 값의 slot 번호다(IrModule::Textures 순 — 즉시값 [3]).
inline uint32 BakeTextureSlotOf(const material::IrValue& texture) noexcept {
    constexpr usize SlotImmediate = 3;
    return static_cast<uint32>(texture.immediate[SlotImmediate]);
}

} // namespace rocks::bake_material
