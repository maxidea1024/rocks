#pragma once

#include "MeshEditorWindow.h"

#include <Core/Result.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 메시 편집기 CVar 둘(UE `SkeletalMesh.FeatureFlags.UI.ShowMaterialSlotOverlayMaterial`·
// `StaticMesh.FeatureFlags.UI.ShowMaterialSlotOverlayMaterial` — Docs/Design/MeshEditor 8.3절 5)을
// 등록한다. EditorMesh 모듈의 RegisterSettings가 부른다. 오류: 문맥 등록 오류.
Result<void> RegisterMeshEditorCVars(config::ConfigContext& context) noexcept;

// kind 편집기의 덧씌움 줄 CVar 값이다. 설정 문맥이 묶이지 않은 스레드(시험·문맥 없는 호스트)는
// 기본값(거짓 — UE 기본)이다.
bool MeshOverlayCVarOn(MeshEditorKind kind) noexcept;

} // namespace rocks::editor
