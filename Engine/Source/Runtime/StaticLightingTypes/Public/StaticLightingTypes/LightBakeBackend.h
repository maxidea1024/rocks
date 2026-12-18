#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 굽기 계산 백엔드다(Docs/Design/Ignis 3.3·4.2절). Auto는 GPU 조건(8.4절)을 만족하면 Gpu, 아니면
// Cpu를 고른다. LevelLightingData 헤더의 bakedBackend는 실제로 쓴 Cpu·Gpu만 담는다(Auto는
// Validate가 CorruptData로 거부한다 — 14.8.1절).
ROCKS_ENUM()
enum class LightBakeBackend : uint8 {
    Auto,
    Cpu,
    Gpu
};

} // namespace rocks
