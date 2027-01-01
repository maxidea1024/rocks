#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 사용자가 무엇인지 물은 화면 요소다(Docs/Design/RocksStrata 20.13절 9). 문자열은 지금 언어로 푼
// 것이고 묻는 호출 동안만 산다.
struct ElementHelpSubject {
    // 요소의 이름이다(단추와 메뉴의 글자, 칸의 이름).
    StringView name{};
    StringView toolTip{};
    // 요소를 품은 것들의 이름이다(가까운 것부터 — 패널과 묶음의 이름).
    Span<const StringView> owners{};
    // 창 제목이다.
    StringView window{};
};

// F1로 커서 밑의 요소를 물으면 답하는 쪽이다. 처음 등록한 것 하나가 받는다.
//
// - owner: 등록한 쪽 이름이다(등록을 놓을 때까지 산다 — 모듈 상수).
// - lease: 등록한 모듈의 코드 lease다.
//
// 사용 예(기능 모듈 Startup):
//   auto token = shell->Extensions().RegisterElementHelp(
//       {.owner = "EditorAgent",
//        .explain = Delegate<void(const ElementHelpSubject&)>::CreateRaw(this, &Module::Explain),
//        .lease = context.Lease()});
struct ElementHelpExtension {
    StringView owner{};
    Delegate<void(const ElementHelpSubject&)> explain{};
    ModuleLease lease{};
};

} // namespace rocks::editor
