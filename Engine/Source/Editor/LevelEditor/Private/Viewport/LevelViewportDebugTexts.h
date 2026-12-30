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

// 레벨 viewport에 편집 World의 디버그 글자를 보인다(Docs/Design/RocksStrata 37.19절 STD377 —
// EngineRuntime 45.3절의 화면 몫). 글자 Element는 패널이 viewport와 같은 자리에 놓는다.
//
// 창의 그리기 기록은 장면 프레임보다 먼저 끝난다. 그래서 글자는 창을 배치할 때 그때의 카메라로
// 놓는다. 장면을 그렸거나 카메라가 바뀌면 Request로 다음 배치를 걸어 둔다.
//
// 사용 예(패널):
//   void OnSceneViewDrawn() noexcept override { debugTexts_.Request(); }
//   Result<void> Arrange(...) noexcept override {
//       if (debugTexts_.IsRequested()) { debugTexts_.Show(world, camera, pixelSize, dpiScale); }
//       return debugTexts_.Layer()->ArrangeIfNeeded(geometry);
//   }
//   void OnWorldFrameStarting() noexcept override { debugTexts_.NoteShown(world); }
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

    // 다음 창 배치에서 글자를 다시 놓게 한다.
    void Request() noexcept;
    // Request 뒤에 아직 Show하지 않았는가다.
    bool IsRequested() const noexcept {
        return requested_;
    }

    // world의 글자를 camera로 놓는다. 글자 Element를 배치하기 바로 전에 부른다. pixelSize는
    // viewport의 물리 픽셀이고 dpiScale은 논리 픽셀 하나의 물리 픽셀이다. world가 없거나 카메라가
    // 잘못됐으면 글자를 지운다. 실패는 같은 오류가 이어지는 동안 한 번만 Warning이다.
    void Show(World* world, const EditorViewportCamera& camera, IntVec2 pixelSize,
              float dpiScale) noexcept;
    // 지난 Show가 보인 글자를 보인 것으로 센다(표시 시간이 흐른다). 보이지 못했으면 아무 일도 없다.
    // World 프레임을 갱신하기 전에 부른다. 그 갱신에서 생긴 글자는 아직 보이지 않은 것이다. 같은
    // 프레임에 여러 viewport가 불러도 된다.
    void NoteShown(World* world) noexcept;
    // 글자를 지운다(World가 바뀔 때).
    void Clear() noexcept;

private:
    void ReportFailure(ErrorCode error) noexcept;

    SharedPtr<ui::DebugTextLayer> layer_;
    bool requested_ = false;
    // 지난 Show가 글자를 보였고 아직 세지 않았는가다.
    bool shown_ = false;
    // 마지막으로 알린 오류다.
    ErrorCode reported_ = ErrorCode::None;
};

} // namespace rocks::editor
