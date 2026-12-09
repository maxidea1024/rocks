#pragma once

namespace rocks::editor {

// 셸 self-test가 확장 패널 검사(PanelSelfCheck)에 넘기는 문맥이다(Docs/Design/RocksStrata
// 23-AssetImport.ko.md 23.5절 세부 6).
//
// 사용 예(기능 모듈의 검사):
//   bool Check(ui::Element& content, const PanelSelfCheckContext& context) noexcept {
//       return CheckBrowse(content) && (!context.scratchProject || CheckImport(content));
//   }
struct PanelSelfCheckContext {
    // 참이면 열린 프로젝트가 self-test가 만든 버려도 되는 프로젝트다(23장 STD58 — 검사가 콘텐츠를
    // 만들고 지워도 된다). 거짓이면 사용자 프로젝트라 콘텐츠를 바꾸지 않는다.
    bool scratchProject = false;
};

} // namespace rocks::editor
