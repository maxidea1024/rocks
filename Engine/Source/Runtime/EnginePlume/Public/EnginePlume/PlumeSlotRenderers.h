#pragma once

#include <Core/Containers/Span.h>

namespace rocks {

class PlumeRendererProperties;

// 이미터 slot 하나의 풀린 렌더러다(PlumeSystemRuntimeInput::emitterRenderers — Docs/Design/Plume/
// 10-Renderers/10.12-Pu6SpriteRenderer.ko.md 10.12.5절). null은 없다. 실행 설정의 렌더러 번호
// (PlumeRuntimeSpriteRenderer::renderer)는 이 목록 안 번호다. 읽기는 판 renderers를 차례대로 풀어
// 넘기므로 판 번호와 같다. 직접 넘기는 쪽(시험·도구)은 순서를 스스로 맞춘다.
//
// 사용 예:
//   const PlumeRendererProperties* list[] = {&sprite};
//   PlumeSlotRenderers slots[] = {{Span<const PlumeRendererProperties* const>(list)}};
//   input.emitterRenderers = slots;
//
// 수명: 가리키는 렌더러는 MakePlumeSystemRuntimeData 호출 동안만 유효하면 된다(실행 설정은 필요한
// 값을 복사한다).
struct PlumeSlotRenderers {
    Span<const PlumeRendererProperties* const> renderers;
};

} // namespace rocks
