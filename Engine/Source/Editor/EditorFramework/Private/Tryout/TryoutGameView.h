#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Core/Optional.h>
#include <EditorFramework/Rendering/SceneViewTarget.h>
#include <UiCore/Element.h>

namespace rocks::editor {

class ShellSceneRendering;

// 게임 화면 요소가 받은 입력을 처리하는 쪽이다(TryoutGameInput). 자리는 화면 왼쪽 위를 원점으로
// 하는 물리 픽셀이다(게임 UI와 InputState의 좌표).
class TryoutGameViewInput {
public:
    // 포인터 이벤트다. delta는 커서를 잠근 동안의 이동량이다(event.hasDelta일 때만 뜻이 있다).
    virtual ui::PointerReply OnViewPointer(const ui::PointerEvent& event, Vec2 pixel,
                                           Vec2 delta) noexcept = 0;
    // 키와 문자다. 처리했으면 참이다.
    virtual bool OnViewKey(const ui::KeyEvent& key) noexcept = 0;
    virtual void OnViewFocusChanged(bool focused) noexcept = 0;
    virtual void OnViewPointerCaptureLost(ui::PointerSource source, uint32 pointer) noexcept = 0;
    virtual void OnViewHoverChanged(bool hovered) noexcept = 0;
    // 화면이 초점을 쥔 동안 창의 IME 기록 마커가 왔다. 게임의 편집 칸이 받을 것이면 참이다
    // (Docs/Design/UiToolkit 53.19절).
    virtual bool OnViewTextInput(uint32 record) noexcept = 0;
    // 화면이 배치되었다. 자리나 크기가 바뀌었을 수 있다.
    virtual void OnViewArranged() noexcept = 0;

protected:
    ~TryoutGameViewInput() = default;
};

// Tryout 게임 화면 요소다(Docs/Design/RocksStrata 53.2절 STD379 — UE의 FSceneViewport 자리).
// TryoutGameScreen이 세션마다 만들고, 레벨 viewport가 편집 화면 자리에 끼운다. 배치 크기의 렌더
// 타깃을 쥐고 받은 자리를 다 채운다. 게임 장면이 아직 없으면 검은 화면이다.
//
// 사용 예:
//   auto view = SharedPtr<TryoutGameView>::TryMake(allocator, allocator, &scenes);
//   viewports.Show(view.Value());
//   ... view를 채울 때: view.outputTarget = view.Value()->TargetHandle();
//   ... 장면 프레임이 받아들여진 뒤: view.Value()->NoteDrawn();
//
// 수명: scenes는 이 요소보다 오래 산다. 셸 UI 스레드 전용이다.
class TryoutGameView final : public ui::Element {
    ROCKS_UI_ELEMENT(TryoutGameView, Element)

public:
    TryoutGameView(Allocator& allocator, ShellSceneRendering* scenes) noexcept;

    // 화면 크기(물리 픽셀)다. 배치 전이거나 접혔으면 0이다.
    IntVec2 PixelSize() const noexcept {
        return pixelSize_;
    }

    // 지금 화면 크기의 렌더 타깃 handle이다. 타깃이 없으면(장면 렌더가 없거나 만들지 못함) 빈
    // handle이다. 크기를 바꾸면 달라지므로 프레임마다 읽는다.
    render::RenderHandle TargetHandle() const noexcept {
        return target_.Handle(pixelSize_);
    }

    // 렌더 타깃의 UI 텍스처다(self-test 갈무리 — 없으면 빈 id).
    ui::UiTextureId Texture() const noexcept {
        return target_.Texture();
    }

    // 장면 프레임이 타깃을 그렸다. 그 뒤로 장면을 보인다.
    void NoteDrawn() noexcept;

    // 그린 장면을 버리고 검은 화면으로 돌아간다(World가 바뀔 때).
    void DropImage() noexcept;

    // 장면 위에 합성할 게임 UI 그림이다(TryoutGameUi::Texture). 빈 id면 게임 UI를 보이지 않는다.
    // texture는 화면 크기이고, 놓기 전에 빈 id로 바꾼다.
    void SetGameUi(ui::UiTextureId texture) noexcept;
    ui::UiTextureId GameUi() const noexcept {
        return gameUi_;
    }

    // 입력을 처리할 쪽을 단다. null이면 떼고, 그 뒤 입력은 받지 않는다. input은 뗄 때까지 산다.
    void SetInput(TryoutGameViewInput* input) noexcept {
        input_ = input;
    }

    // 화면 픽셀의 창 좌표다(커서를 놓을 자리).
    Vec2 WindowPointOf(Vec2 pixel) const noexcept;
    // 화면 픽셀 사각형을 감싸는 창 좌표의 사각형이다(IME 후보 창의 자리).
    Box2<float> WindowBoxOf(const Box2<float>& pixels) const noexcept;
    // 창 좌표의 화면 픽셀이다. 화면이 접혀 되돌릴 수 없으면 비어 있다.
    Optional<Vec2> PixelPointOf(Vec2 window) const noexcept;

    // 장면을 보이고 있는지다.
    bool HasImage() const noexcept {
        return image_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

    // 누르면 키보드 초점을 얻는다. Tab으로 옮겨 다니다 게임에 들어가지는 않는다.
    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    bool IsTabStop() const noexcept override {
        return false;
    }

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                              uint32 pointer) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    void OnFocusReceived(uint32 user) noexcept override;
    void OnFocusLost(uint32 user) noexcept override;
    bool OnTextInputRecord(uint32 user, uint32 record) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    SceneViewTarget target_;
    IntVec2 pixelSize_{};
    // 물리 픽셀 / 배치 단위다.
    float pixelScale_ = 1.0f;
    TryoutGameViewInput* input_ = nullptr;
    ui::UiTextureId gameUi_{};
    // 타깃에 지금 World의 장면이 그려졌다.
    bool image_ = false;
};

} // namespace rocks::editor
