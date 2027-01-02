#pragma once

#include <Core/Containers/Array.h>
#include <Core/Function.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Traits.h>
#include <Core/TypeKey.h>
#include <ScreenCanvasBase/ScreenTargetPainter.h>
#include <UiWorld/PlayerScreenDrawer.h>
#include <World/Textures/RenderTargetRef.h>
#include <World/World.h>

namespace rocks {

class AssetManager;
class ScreenCanvas;
class ScreenCanvasComponentSource;
class ScreenCanvasHits;
class ScreenCanvasSource;
class ScreenHitList;
struct ScreenCanvasTarget;

// World의 게임 화면에 바로 그리는 소스의 목록이다(Docs/Design/ScreenCanvas 3장). 게임과 Tryout
// World에 있다. 호스트가 프레임마다 장면의 시점을 정한 뒤 그리므로, 투영한 표시가 물체에서 밀리지
// 않는다.
//
// 사용 예:
//   auto* canvases = world.GetSubsystem<ScreenCanvasSubsystem>();
//   if (canvases != nullptr) {
//       (void)canvases->AddSource(crosshair_);
//   }
//   ... EndPlay에서 ...
//   (void)canvases->RemoveSource(crosshair_);
//
// 화면에서는 디버그 글자 위, 화면 공간 월드 위젯과 플레이어 위젯 아래다.
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_SCREENCANVAS_API ScreenCanvasSubsystem final : public WorldSubsystem,
                                                           private ui::PlayerScreenDrawer,
                                                           private ScreenTargetPainter {
public:
    explicit ScreenCanvasSubsystem(Allocator& allocator) noexcept;
    ~ScreenCanvasSubsystem() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "ScreenCanvas").
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    // priority가 작은 것부터, 같으면 더한 차례로 그린다. 뒤에 그린 것이 위다. source는
    // RemoveSource나 World가 끝날 때까지 살아 있어야 한다. 오류: 이미 있음(AlreadyExists), 그리는
    // 중(WrongContext), 할당 실패(OutOfMemory).
    Result<void> AddSource(ScreenCanvasSource& source, int32 priority = 0) noexcept;
    // 오류: 없음(NotFound), 그리는 중(WrongContext).
    Result<void> RemoveSource(ScreenCanvasSource& source) noexcept;

    // render target에 canvas로 그린다(Docs/Design/ScreenCanvas 7장, UE
    // BeginDrawCanvasToRenderTarget). draw(ScreenCanvas&)는 이 호출 안에서 한 번 불리고, 그린 것은
    // 사본으로 남아 뒤의 프레임에 그려진다. 있던 내용 위에 그린다. 지우고 그리려면 먼저
    // RenderTargetScene::Clear를 부른다. 같은 대상의 다른 쓰기와 부른 순서를 지킨다.
    //
    // 사용 예:
    //   auto& targets = world.GetSubsystem<RenderSceneSubsystem>()->RenderTargets();
    //   (void)targets.Clear(sign_, LinearColor{0, 0, 0, 1});
    //   auto drawn = canvases->DrawToRenderTarget(sign_, [&](ScreenCanvas& canvas) noexcept {
    //       canvas.DrawText("Gate 7", canvas.Size() * 0.5f, {.centerX = true, .centerY = true});
    //   });
    //
    // Clear와 따로 나가므로, 글꼴이나 그림을 기다리는 동안에는 지운 바탕이 보일 수 있다. 계속
    // 바뀌는 그림은 지우지 않고 canvas.FillRect로 바탕부터 덮는다.
    //
    // 좌표는 부른 때의 대상 크기의 픽셀이고 DpiScale은 1이다. 글꼴과 그림을 읽는 중이면 다 읽은
    // 뒤에 그리고, 그동안 이 World의 뒤 render target 쓰기도 기다린다. MeasureText는 글꼴을 읽는
    // 중이면 0이므로 그 값으로 자리를 정하지 않는다(가운데 맞춤은 centerX를 쓴다). 시점과
    // 플레이어가 없어 Project는 늘 화면 뒤이고, Deproject, SelectActorsInRectangle, AddHitArea는
    // WrongContext다. DrawBrush에 준 brush의 그림은 done까지 부른 쪽이 쥔다.
    //
    // 돌려주는 번호와 done, 취소(RenderTargetScene::CancelDraw)는 RenderTargetScene::DrawMaterial과
    // 같다. 오류: 화면과 달리 잘못된 그림이 하나라도 있으면 아무것도 그리지 않고 그 오류(잘못된 값
    // InvalidArgument, 너무 많음 CapacityExceeded, 읽지 못한 에셋 DependencyFailed). 대상을
    // 그림으로 그리면 InvalidArgument, 렌더 장면이 없으면 Unsupported, 그 밖은 DrawMaterial의 대상
    // 오류. 크기를 알아야 그리므로 대상 에셋은 다 읽은 뒤에 부른다. DrawMaterial과 달리 사용자가
    // 없는 에셋은 NotFound, 읽는 중이면 NotReady이고 줄에 서지 않는다(RenderTargetScene::AddUser로
    // 잡고 FindShape가 성공한 뒤에 부른다). 화면에 글꼴 서비스나 에셋을 읽는 곳이 끝내 없으면
    // done이 Unsupported를 받는다.
    template <typename Drawer>
    Result<uint64> DrawToRenderTarget(const RenderTargetRef& target, Drawer&& draw,
                                      Function<void(Result<void>)> done = {}) noexcept {
        using Stored = RemoveReferenceT<Drawer>;
        return DrawRecorded(
            target,
            [](void* context, ScreenCanvas& canvas) noexcept {
                (*static_cast<Stored*>(context))(canvas);
                return Result<void>::Success();
            },
            const_cast<void*>(static_cast<const void*>(&draw)), Move(done));
    }

private:
    // 오류를 돌려주면 아무것도 그리지 않는다.
    using Painter = Result<void> (*)(void* context, ScreenCanvas& canvas) noexcept;

    struct SourceEntry {
        ScreenCanvasSource* source = nullptr;
        int32 priority = 0;
        // 잘못된 그림을 한 번 알렸다.
        bool warned = false;
    };
    struct PlayerScreen;

    Result<SharedPtr<ui::Element>>
    DrawPlayerScreen(const ui::ScreenDrawContext& context) noexcept override;
    void HidePlayerScreen(ObjectHandle player) noexcept override;
    Result<void> PaintTarget(ScreenCanvasComponent& component,
                             const RenderTargetRef& target) noexcept override;
    // 켜진 ScreenCanvasComponent와 그것을 부르는 소스를 맞춘다(Docs/Design/ScreenCanvas 12.2절).
    // 스크립트를 부르지 않는다. 오류: OutOfMemory.
    Result<void> SyncComponents() noexcept;
    Result<void> AddComponentSource(ObjectHandle component) noexcept;
    // 누르고 있는 영역을 그대로 두고 차례만 옮긴다.
    void MoveSource(const ScreenCanvasSource& source, int32 priority) noexcept;
    Result<PlayerScreen*> EnsureScreen(const ui::ScreenDrawContext& context) noexcept;

    Result<uint64> DrawRecorded(const RenderTargetRef& target, Painter painter, void* context,
                                Function<void(Result<void>)> done) noexcept;

    // screen_canvas.show_hit_areas가 영역의 테두리와 이름을 그린다.
    void DrawHitAreas(const ScreenCanvasTarget& target, ScreenHitList& areas) const noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    AssetManager* assets_ = nullptr;
    Array<SourceEntry> sources_;
    // ScreenCanvasComponentList와 같은 차례다. sources_에도 든다.
    Array<UniquePtr<ScreenCanvasComponentSource>> components_;
    Array<UniquePtr<PlayerScreen>> screens_;
    // Initialize부터 Deinitialize까지 있다.
    UniquePtr<ScreenCanvasHits> hits_;
    bool drawing_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ScreenCanvasSubsystem, ROCKS_SCREENCANVAS_API)
