#pragma once

namespace rocks::render {

struct ViewDesc;

} // namespace rocks::render

namespace rocks::editor {

// 후처리를 끈 미리보기 view다(Docs/Design/RocksStrata 48.10절 5). 색 보정과 렌즈 효과를 끈다. 노출,
// 톤매핑, 안티에일리어싱은 그대로다. bloom, SSAO, 화면 공간 반사는 장면의 세기가 끈다
// (EditorPreviewScene::SetPostProcessingEnabled).
void TurnOffPreviewPostProcessing(render::ViewDesc& view) noexcept;

} // namespace rocks::editor
