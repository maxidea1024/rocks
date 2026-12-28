#pragma once

#include <Base/Types.h>

// 번역 대상(MaterialTranslationTarget)의 항목 하나다(Docs/Design/MaterialSystem 6.9절 MS2b3).
// 번역은 실제로 읽은 항목을 비트로 기록하고, 쿠킹은 그 항목만 번역 키에 넣는다(19.3.4절). 비트
// 번호는 번역 키에 들어가므로 끝에만 더한다.
namespace rocks::material {

enum class MaterialTargetField : uint8 {
    Quality = 0,
    IsMobile = 1,
    IsPc = 2,
    IsConsole = 3,
    MaxSamplers = 4,
    Bindless = 5,
    DistanceFields = 6,
    VirtualTexturing = 7,
    RayTracing = 8,
    VirtualizedGeometry = 9,
    ProxyBake = 10,
    LightBake = 11,
    SimulateMobileForLowQuality = 12,
    // 표면 예산이다(6.11절 LS-G3 — 표면 번역은 늘 저장 방식을 읽고, Adaptive면 byte·closure도).
    SurfaceStorage = 13,
    SurfaceBytesPerPixel = 14,
    SurfaceClosuresPerPixel = 15,
    // ClearCoat 아래 법선이다(Renderer 32.4절 RS9a2 — ClearCoat를 내는 번역만 읽는다).
    ClearCoatBottomNormal = 16,
    // Eye 홍채 법선이다(Renderer 32.10.4절 RS9b5b — Eye를 내는 번역만 읽는다).
    IrisNormal = 17,
    // 형식의 dual-source 블렌드다(Renderer 32.12절 RS9d2 — ThinTranslucent를 내는 번역만 읽는다).
    DualSourceBlending = 18,
    // Forward+ screen-space 반사다(Renderer 34.2절 RS10d — Surface 불투명·masked, fully rough가
    // 아니고 Unlit 밖 모델을 내는 번역만 읽는다).
    ForwardScreenSpaceReflections = 19,
    // 런타임 가상 텍스처를 읽을 수 있는 형식인가다(Docs/Design/VirtualTexture 7.6절 — 읽는 노드와
    // Virtual Texture Feature Switch만 읽는다).
    RuntimeVirtualTextures = 20
};

// 항목 비트 집합이다(비트 i = 항목 i).
using MaterialTargetFieldMask = uint32;

inline constexpr MaterialTargetFieldMask NoMaterialTargetFields = 0;

constexpr MaterialTargetFieldMask ToMask(MaterialTargetField field) noexcept {
    return MaterialTargetFieldMask{1} << static_cast<uint32>(field);
}

} // namespace rocks::material
