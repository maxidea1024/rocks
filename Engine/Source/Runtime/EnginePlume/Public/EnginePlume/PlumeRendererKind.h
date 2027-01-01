#pragma once

#include <Base/Types.h>

namespace rocks {

// 실행 설정 렌더러의 종류다(Docs/Design/Plume/10-Renderers/10.21-Pu7eRenderConnection.ko.md
// 10.21.2절 — 종류별 목록 PlumeSystemRuntimeData::spriteRenderers·ribbonRenderers·meshRenderers·
// lightRenderers 가운데 어느 것인가).
//
// 사용 예:
//   if (slot.kind == PlumeRendererKind::Sprite) { const auto& sprite =
//   data.spriteRenderers[slot.index]; }
enum class PlumeRendererKind : uint8 {
    Sprite = 0,
    Ribbon = 1,
    Mesh = 2,
    Light = 3,
};

// 경고 문구에 쓰는 종류 이름이다(소문자 영어 — "sprite"·"ribbon"·"mesh"·"light").
inline const char* PlumeRendererKindName(PlumeRendererKind kind) noexcept {
    switch (kind) {
    case PlumeRendererKind::Sprite:
        return "sprite";
    case PlumeRendererKind::Ribbon:
        return "ribbon";
    case PlumeRendererKind::Mesh:
        return "mesh";
    case PlumeRendererKind::Light:
        return "light";
    }

    return "unknown";
}

} // namespace rocks
