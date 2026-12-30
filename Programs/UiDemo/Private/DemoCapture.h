#pragma once

#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

class Application;
class Element;
class FontText;
class VectorImageAtlas;

// 렌더 타깃 내용을 RGBA(위에서 아래 순서, 4 byte/픽셀)로 읽는다(읽기 요청 → lane 표지 대기 →
// 결과 — Docs/Design/UiToolkit 18.5절). 그 타깃을 그린 DrawWindows 뒤에 부른다.
Result<void> CaptureTarget(UiRenderer& renderer, UiTextureId target, Array<uint8>& rgba) noexcept;

// buffer에 쌓인 표면 pass를 닫아 batch를 target(오프스크린)에 그린 뒤 RGBA로 읽는다. buffer는
// 이 호출 안에서 그려지고 비워진다.
Result<void> DrawAndCapture(UiRenderer& renderer, UiDrawBuffer& buffer, UiTextureId target,
                            uint32 width, uint32 height, LinearColor clear, const DrawBatch& batch,
                            Array<uint8>& rgba) noexcept;

// 창 묶음 없이 그리는 캡처가 글꼴 언어를 기본 공급자의 언어로 맞춘다(Docs/Design/Localization
// 9.3절 LZ3f1 — UiWindowSet::SyncFontCulture와 같은 규칙). 언어가 바뀌어 셰이핑 세대가 오르면 app의
// 글자 셰이핑을 무효로 한다. 공급자가 없으면 아무것도 하지 않는다. 실패는 SetCulture의 오류다.
Result<void> SyncCaptureCulture(Application& app, FontText& font) noexcept;

// RecordAndCapture가 센 값이다(장면이 의도한 경로를 탔는지 보는 단언 — Docs/Design/UiToolkit
// 49.4절 UO3b·UO3c).
struct CaptureCounts {
    // 표면 기록이 쌓은 pass 수다(기록하지 않으면 0).
    usize surfacePasses = 0;
    // 묶음의 거리장 그리기 명령 수다(PaintDistanceFieldMode가 None이 아닌 명령).
    usize distanceFieldCommands = 0;
};

// 배치가 끝난 app의 root를 target(width × height 오프스크린)에 그려 RGBA로 읽는다(갤러리
// 스냅샷·픽셀 비교 공용 — Docs/Design/UiToolkit 49.4절 UO3a). 순서: 새 표면 기록기로 root 기록 →
// 배치된 그리기 cache → 묶음 → SVG atlas 업로드 → 거리장 생성 끝내고 업로드(명시 gate — 49.2절
// UO1b4) → 그려 읽기 → atlas 프레임 넘김. frame은 표면 기록 프레임 번호, clear는 바탕색이다.
// recordSurfaces가 거짓이면 보관 표면을 기록하지 않는다(표면이 없는 호스트 — OffscreenLayer가
// 자식을 창 목록에 바로 그리는 경로, 49.4절 UO3b). counts가 있으면 표면 pass 수와 거리장 그리기
// 명령 수를 쓴다(CaptureCounts). 실패는 그 단계의 오류다(atlas 프레임은 그리기 결과와 관계없이
// 넘긴다).
Result<void> RecordAndCapture(Allocator& allocator, UiRenderer& renderer, UiTextureId target,
                              Application& app, const SharedPtr<Element>& root,
                              VectorImageAtlas& icons, FontText& font, uint32 width, uint32 height,
                              uint64 frame, LinearColor clear, Array<uint8>& rgba,
                              bool recordSurfaces = true, CaptureCounts* counts = nullptr) noexcept;

} // namespace rocks::ui
