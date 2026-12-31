#pragma once

#include <Base/Types.h>

namespace rocks {

// 시스템 그리기 순서 목록의 원소 하나다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md
// 10.18.5절, PUD425 — UE RendererDrawOrder). 켜진 이미터의 켜진 렌더러(모든 종류)를
// sortOrderHint 오름차순, 같으면 emitter·renderer 순으로 늘어놓는다.
// - emitter: 이미터 slot 번호, renderer: 그 slot의 렌더러 목록 안 번호.
//
// 사용 예:
//   for (uint32 order = 0; order < data.rendererDrawOrder.Size(); ++order) { ... }
//
// 수명: 값 타입이다.
struct PlumeRendererDrawSlot {
    uint32 emitter = 0;
    uint32 renderer = 0;
    int32 sortOrderHint = 0;
};

} // namespace rocks
