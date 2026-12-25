#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks::editor {

class EditorViewportProjection;
class SceneViewElements;

// 미리보기 방향광을 돌리는 동안 빛의 방향을 보이는 화살표를 out에 더한다(Docs/Design/RocksStrata
// 48.4절 4 — UE UViewportLightRotationInteraction::Render). 커서 자리에서 원점까지의 거리만큼
// 떨어져 원점을 향하고, 커서가 멀수록 크다. 선 다섯(몸통 하나, 촉 넷)이다. pixel은 커서의 물리
// 픽셀, rotation은 방향광의 회전이다. 오류: 할당 실패.
Result<void> AppendPreviewLightArrow(const EditorViewportProjection& projection, const Vec2d& pixel,
                                     const Quatd& rotation, const Color& color,
                                     SceneViewElements& out) noexcept;

} // namespace rocks::editor
