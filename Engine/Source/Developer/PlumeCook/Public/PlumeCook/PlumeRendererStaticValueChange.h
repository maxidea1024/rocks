#pragma once

#include <Base/Types.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 저장 칸 resolvedStaticEnabled 하나의 바뀜이다(PlumeRefreshRendererStaticValues —
// Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.4.4절).
// - slot: 시스템 emitters 번호다.
// - renderer: 고른 판 renderers 번호다.
// - handle: 렌더러 객체다.
// - before·after: 바꾸기 전 저장 값과 컴파일 값(비면 풀리지 않음 — 칸을 비운다)이다.
struct PlumeRendererStaticValueChange {
    uint32 slot = 0;
    uint32 renderer = 0;
    ObjectHandle handle{};
    Optional<bool> before;
    Optional<bool> after;
};

} // namespace rocks
