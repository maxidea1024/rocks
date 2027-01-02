#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiWorld/ShapedLabelPool.h>
#include <UiWorld/WorldWidgetPlayerView.h>
#include <WorldIntegration/Rendering/RenderTargetPassSource.h>

#include "ScreenCanvasDrawing.h"
#include "ScreenCanvasFonts.h"
#include "ScreenCanvasImages.h"
#include "ScreenCanvasMaterialCopies.h"

namespace rocks {

class AssetManager;
class World;

namespace ui {

class Application;
class TextShaper;

} // namespace ui

// canvas 요청이 그리는 데 쓰는 게임 화면의 것들이다. 아직 없는 것은 null이다.
struct ScreenCanvasServices {
    // world의 게임 화면에서 지금 찾는다.
    static ScreenCanvasServices Find(World& world) noexcept;

    const ui::Application* app = nullptr;
    // 화면의 렌더러가 render target에도 그린다(ui::CanRecordUiTargetPasses).
    bool canDraw = false;
    AssetManager* assets = nullptr;
    SharedPtr<ui::TextShaper> shaper;
};

// canvas로 render target에 그리는 요청 하나다(Docs/Design/ScreenCanvas 7장). 부른 그리기의 사본과
// 그 글꼴, 그림의 사용, 머티리얼 값의 사본을 요청이 끝날 때까지 쥔다. 게임 스레드 전용이다.
class ROCKS_SCREENCANVAS_API ScreenCanvasTargetDraw final : public RenderTargetPassSource {
public:
    // 그리는 함수와 그 값이다. 오류를 돌려주면 아무것도 그리지 않는다.
    using Painter = Result<void> (*)(void* context, ScreenCanvas& canvas) noexcept;

    // 게임 화면과 그 글꼴 서비스가 생기기를 기다리는 프레임 수다. 없는 World가 뒤 요청을 막지 않게
    // 한다.
    static constexpr uint32 MaxScreenWaits = 120;
    // 이 그림의 글리프를 만들고 올리기를 기다리는 프레임 수다. 올리기가 계속 실패해도 뒤 요청을
    // 막지 않게 한다.
    static constexpr uint32 MaxGlyphWaits = 1800;

    // size는 대상의 픽셀 크기다. world는 이 요청보다 오래 산다.
    ScreenCanvasTargetDraw(Allocator& allocator, World& world, Vec2 size) noexcept;
    ~ScreenCanvasTargetDraw() noexcept override;

    // painter를 한 번 부르며 적는다. 화면이 아직 없어도 된다. 오류: 그리기의 첫 오류
    // (ScreenCanvas::FirstError), 없으면 painter의 오류.
    Result<void> Draw(const ScreenCanvasServices& services, Painter painter,
                      void* context) noexcept;
    // 적은 것을 새로 기록한다. 오류: 에셋을 읽는 중이거나 글리프를 아직 올리지 않았으면 NotReady,
    // 화면이나 그리는 데 쓰는 서비스가 끝내 없으면 Unsupported, 글리프를 끝내 올리지 못하면
    // DependencyFailed, 그 밖은 그리기의 첫 오류.
    Result<void> Repaint(const ScreenCanvasServices& services) noexcept;

    const ui::PaintList& List() const noexcept {
        return list_;
    }

    bool ReadsTarget(const RenderTargetRef& target) const noexcept override;
    void Preload() noexcept override;
    Result<void> Prepare() noexcept override;
    Result<const render::RenderTargetPasses*> Record(FrameArena& arena) noexcept override;

private:
    Result<void> Paint(const ScreenCanvasServices& services, Painter painter,
                       void* context) noexcept;
    // 화면을 한 프레임 더 기다린다.
    Result<void> WaitForScreen() noexcept;

    World& world_;
    ui::WorldWidgetPlayerView view_;
    ui::ShapedLabelPool labels_;
    // images_가 사본의 사용을 먼저 놓는다.
    ScreenCanvasMaterialCopies materials_;
    ScreenCanvasImages images_;
    ScreenCanvasFonts fonts_;
    ScreenCanvasDrawing drawing_;
    ui::PaintList list_;
    ui::DrawBatch batch_;
    uint32 screenWaits_ = 0;
    uint32 glyphWaits_ = 0;
};

} // namespace rocks
