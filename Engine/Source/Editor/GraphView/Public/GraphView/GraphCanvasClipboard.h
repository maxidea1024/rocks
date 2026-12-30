#pragma once

#include <Base/Guid.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::nodegraph {

struct GraphTextContext;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 그래프 캔버스 복사·붙여넣기 문맥이다(Docs/Design/NodeGraph 11.4.8절 GD-V62 — UE
// FPlatformApplicationMisc 클립보드와 FEdGraphUtilities 텍스트 들여오기). 캔버스가 값으로 쥔다.
//
// - text: 조각 JSON codec의 Name pool·리플렉션 Registry다(null이면 Copy·Cut·Paste·Duplicate가
//   꺼진다). 호스트가 쥐고, 캔버스보다 오래 살거나 SetClipboard로 바꾸기 전까지 산다.
// - sourceAsset: 지금 문서의 에셋 id다. 복사한 조각의 출처이자 붙여넣기 대상이고, 같은 id끼리면
//   바깥 간선을 다시 잇는다(0이면 출처 없음 — 바깥 간선을 잇지 않는다).
// - platform: 클립보드 글 읽기·쓰기 함수다. 함수가 null이면 OS 클립보드다(시험·자가 검사는 메모리
//   대역을 준다). 함수는 소유 스레드에서 불린다.
//
// 사용 예(에셋 편집기):
//   canvas->SetClipboard({.text = &textContext, .sourceAsset = document.AssetId()});
struct GraphCanvasClipboard {
    nodegraph::GraphTextContext* text = nullptr;
    Guid sourceAsset{};
    ui::Platform platform{};
};

} // namespace rocks::editor
