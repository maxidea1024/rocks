#pragma once

#include <Object/AssetId.h>

// 메시 편집기가 쓰는 엔진 에셋의 고정 AssetId다(Docs/Design/MeshEditor 21.3절 5). 원본은
// Engine/SourceArt/Editor/Mesh이고 그 폴더의 make_mesh_editor.py가 이 값을 정한다(--ids).
// 에디터 전용이라 EngineContent.json5의 필수 목록에 넣지 않는다.
namespace rocks::editor {

// `/Engine/Editor/Mesh/M_MaterialMaskView` — 물리 재질 마스크를 메시에 그린다.
inline constexpr AssetId MaterialMaskViewId{Guid{0x6f516458f32f57b9ull, 0xa3dc690207d5463dull}};

} // namespace rocks::editor
