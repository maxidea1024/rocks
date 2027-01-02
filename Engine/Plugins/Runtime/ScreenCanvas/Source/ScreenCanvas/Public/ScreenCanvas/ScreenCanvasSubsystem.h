#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <UiWorld/PlayerScreenDrawer.h>
#include <World/World.h>

namespace rocks {

class AssetManager;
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
                                                           private ui::PlayerScreenDrawer {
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

private:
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
    Result<PlayerScreen*> EnsureScreen(const ui::ScreenDrawContext& context) noexcept;

    // screen_canvas.show_hit_areas가 영역의 테두리와 이름을 그린다.
    void DrawHitAreas(const ScreenCanvasTarget& target, ScreenHitList& areas) const noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    AssetManager* assets_ = nullptr;
    Array<SourceEntry> sources_;
    Array<UniquePtr<PlayerScreen>> screens_;
    // Initialize부터 Deinitialize까지 있다.
    UniquePtr<ScreenCanvasHits> hits_;
    bool drawing_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ScreenCanvasSubsystem, ROCKS_SCREENCANVAS_API)
