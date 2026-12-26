#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::ui {

class DebugTextLayer;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

struct EditorViewportCamera;

// 레벨 viewport에 편집 World의 디버그 글자를 보인다(Docs/Design/RocksStrata 37.19절 STD349 —
// EngineRuntime 45.3절의 화면 몫). 글자 Element는 패널이 viewport와 같은 자리에 놓는다. 장면을 그린
// 뒤 창을 그리기 전에 Show를 부른다. 모든 viewport가 보인 다음 NoteShown을 부른다.
//
// 사용 예(패널):
//   void OnSceneViewDrawn() noexcept override {
//       debugTexts_.Show(session_.GetWorld(), camera, viewport_->PixelSize(), dpiScale);
//   }
//   void OnSceneFrameDrawn() noexcept override { debugTexts_.NoteShown(session_.GetWorld()); }
//
// 셸 UI 스레드 전용이다.
class LevelViewportDebugTexts {
public:
    LevelViewportDebugTexts() noexcept;
    ~LevelViewportDebugTexts() noexcept;

    LevelViewportDebugTexts(const LevelViewportDebugTexts&) = delete;
    LevelViewportDebugTexts& operator=(const LevelViewportDebugTexts&) = delete;

    // 글자 Element를 만든다. 오류: 두 번이면 AlreadyExists, 할당 실패.
    Result<void> Initialize(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // Initialize가 만든 Element다(그 전에는 null).
    const SharedPtr<ui::DebugTextLayer>& Layer() const noexcept {
        return layer_;
    }

    // world의 글자를 camera로 놓는다. pixelSize는 viewport의 물리 픽셀이고 dpiScale은 논리 픽셀
    // 하나의 물리 픽셀이다. world가 없거나 카메라가 잘못됐으면 글자를 지운다. 실패는 같은 오류가
    // 이어지는 동안 한 번만 Warning이다.
    void Show(World* world, const EditorViewportCamera& camera, IntVec2 pixelSize,
              float dpiScale) noexcept;
    // 지난 Show가 보인 글자를 보인 것으로 센다(표시 시간이 흐른다). 보이지 못했으면 아무 일도 없다.
    // 같은 프레임에 여러 viewport가 불러도 된다.
    void NoteShown(World* world) noexcept;
    // 글자를 지운다(World가 바뀔 때).
    void Clear() noexcept;

private:
    void ReportFailure(ErrorCode error) noexcept;

    SharedPtr<ui::DebugTextLayer> layer_;
    // 지난 Show가 글자를 보였고 아직 세지 않았는가다.
    bool shown_ = false;
    // 마지막으로 알린 오류다.
    ErrorCode reported_ = ErrorCode::None;
};

} // namespace rocks::editor
