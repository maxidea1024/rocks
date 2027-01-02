#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <UiCore/Rendering/UiTexture.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

class Engine;
class GameInstanceClient;
class GameViewportUi;
class GameViewportUiSubsystem;
class World;
struct PlayerCamera;

} // namespace rocks

namespace rocks::ui {

class LaneUiRenderer;
class UiAssetResolver;
class UiDrawBuffer;
class UiRenderer;
class VectorImageResolver;
class WorldWidgetSubsystem;

} // namespace rocks::ui

namespace rocks::editor {

class ShellSceneConnection;
struct TryoutEjectedView;

// 게임 UI를 그릴 셸의 재료다. 모두 세션보다 오래 산다.
struct TryoutGameUiArgs {
    // null이면 게임 UI를 그리지 않는다. 입력은 그대로 받는다(시험).
    ui::UiRenderer* renderer = nullptr;
    // renderer가 LaneUiRenderer면 그것이다. 게임이 UI를 render target에 그릴 때 쓴다.
    ui::LaneUiRenderer* laneRenderer = nullptr;
    ui::VectorImageResolver* vectorImages = nullptr;
    // 게임 위젯이 쓰는 텍스처와 머티리얼을 푼다. null이면 그 그림은 비어 있다.
    ui::UiAssetResolver* assets = nullptr;
    // 게임의 글꼴 에셋을 푸는 연결이다. 있으면 세션마다 게임의 설정으로 셰이퍼를 만들어, 출시
    // 게임과 같은 기본 글꼴과 디버그 글꼴로 그린다. 서 있는 연결만 넣는다.
    const ShellSceneConnection* connection = nullptr;
    // connection이 null일 때 쓰는 게임 글자의 셰이퍼다. 셸의 글꼴로 그린다.
    SharedPtr<ui::TextShaper> shaper{};
};

// Tryout의 게임 UI 그림이다(Docs/Design/RocksStrata 53.5a절). 게임 화면 UI(GameViewportUi)를 자기
// 텍스처에 그리고, 게임 화면 요소가 그 텍스처를 장면 위에 합성한다. 화면 위젯, 화면에 놓이는 월드
// 위젯, 디버그 글자가 함께 담긴다. 월드 공간 위젯은 위젯마다 자기 텍스처에 그려 장면의 면에 입힌다.
//
// 사용 예(TryoutGameScreen):
//   (void)ui.Attach(engine, *input.Viewport());     // 게임을 시작하기 전
//   ... 창의 배치가 끝나고 그리기 목록을 만들기 전 ...
//   (void)ui.Record(client, camera, view->PixelSize(), buffer);
//   view->SetGameUi(ui.Texture());
//   ui.ReleaseWorld(world);                         // World가 끝나기 직전마다
//   ui.Detach();                                    // viewport를 놓기 전
//
// 스레드: 셸 UI 스레드 전용이다.
class TryoutGameUi final {
public:
    explicit TryoutGameUi(const TryoutGameUiArgs& args) noexcept;
    ~TryoutGameUi() noexcept;

    TryoutGameUi(const TryoutGameUi&) = delete;
    TryoutGameUi& operator=(const TryoutGameUi&) = delete;

    // 글꼴과 에셋 해석기, 렌더러를 viewport에 단다. 오류: 이미 달았으면 AlreadyExists, 다는 중의
    // 오류. 실패하면 아무것도 달지 않은 상태다.
    Result<void> Attach(Engine& engine, GameViewportUi& viewport) noexcept;
    // 단 것을 떼고 텍스처를 놓는다. viewport보다 먼저 부른다. 여러 번 불러도 된다.
    void Detach() noexcept;

    // 끝나는 World의 월드 위젯에서 렌더러를 뗀다. 면이 장면에서 빠지고 텍스처를 놓는다. World가
    // 부서지기 전에 부른다(EngineLoopHooks::OnWorldEnding). Detach한 뒤에 불러도 된다.
    void ReleaseWorld(World& world) noexcept;

    // size(물리 픽셀) 크기의 게임 UI를 buffer에 쌓는다. 같은 버퍼에 뒤이어 쌓는 창이 Texture()를
    // 샘플할 수 있다. camera가 null이면 월드에 묶인 글자와 위젯을 보이지 않는다. 크기가 0이거나
    // 달지 않았으면 아무 일도 없다. 게임 코드가 돌 수 있으므로 세션 안에서 부른다. 오류: 텍스처
    // 만들기, 배치와 그리기의 오류.
    Result<void> Record(GameInstanceClient& client, const PlayerCamera* camera, IntVec2 size,
                        ui::UiDrawBuffer& buffer) noexcept;

    // 조종을 놓은 편집 화면이 장면에 보일 월드 공간 위젯만 buffer에 쌓는다. 화면에 놓이는 UI는
    // 그리지 않고 Texture()도 그대로다. camera와 size는 Record의 것이고 게임은 계속 이 시점을
    // 쓴다(크기가 0이면 앞 시점을 둔다). 세션 안에서 부른다. 오류: 시점과 그리기의 오류.
    Result<void> RecordEjected(GameInstanceClient& client, const PlayerCamera* camera, IntVec2 size,
                               const TryoutEjectedView& ejected, ui::UiDrawBuffer& buffer) noexcept;

    // 같은 글꼴의 글리프 그림이 바뀌었다(UiWindowSet::FontContentRevision). 다음 Record가 보관
    // 표면까지 다시 그린다.
    void InvalidateGlyphs() noexcept;

    // 셸이 글리프와 아이콘을 올렸다(UiWindowSetListener::OnTexturesUploaded). 이미 그린 그림을 다시
    // 그리지 않게 한다.
    void NoteTexturesUploaded(uint64 beforeUpload) noexcept;

    // 아직 읽는 게임 글꼴이 있는지다. 있으면 그 글꼴의 글자는 비어 있다.
    bool IsLoadingFonts() const noexcept;

    // 마지막으로 그린 텍스처다. 그린 적이 없거나 마지막 Record가 실패했으면 빈 id다.
    ui::UiTextureId Texture() const noexcept {
        return drawn_ ? texture_ : ui::UiTextureId{};
    }

private:
    // 글꼴 설정이 바뀌었거나 글리프 cache를 비웠으면 화면과 월드 위젯의 글자를 다시 셰이핑한다.
    void SyncFont(World* world) noexcept;
    Result<void> FitTexture(uint32 width, uint32 height) noexcept;
    // 월드 공간 위젯 가운데 다시 그릴 것을 buffer에 쌓는다. 시점을 정한 뒤에 부른다.
    Result<void> DrawWorldWidgets(World* world, ui::UiDrawBuffer& buffer) noexcept;
    // 게임의 World가 바뀌었으면 그 월드 위젯을 게임 화면에 단다.
    Result<void> FollowWorld(World* world) noexcept;
    // 첫 플레이어의 시점을 camera로 정한다. camera가 null이면 지운다.
    static Result<void> SetPlayerView(ui::WorldWidgetSubsystem& widgets, const PlayerCamera* camera,
                                      IntVec2 size) noexcept;
    // 월드에 묶인 위젯과 디버그 글자를 이 프레임의 시점에 놓는다.
    Result<void> PlaceWorldContent(World* world, const PlayerCamera* camera, IntVec2 size) noexcept;

    TryoutGameUiArgs args_;
    // 이 세션의 게임 글자가 쓰는 셰이퍼와, 디버그 글자의 글꼴이다.
    SharedPtr<ui::TextShaper> shaper_;
    ui::FontStyle debugFont_{};
    // 세션 동안 쥔 게임의 기본 글꼴이다.
    ui::UiAssetKey heldFont_{};
    GameViewportUiSubsystem* viewports_ = nullptr;
    GameViewportUi* viewport_ = nullptr;
    ui::UiTextureId texture_{};
    uint32 width_ = 0;
    uint32 height_ = 0;
    uint64 fontGeneration_ = 0;
    // 글자를 다시 셰이핑하라고 월드 위젯에 아직 전하지 못했다.
    bool worldTextStale_ = false;
    // 글리프 그림이 바뀐 것을 월드 위젯에 아직 전하지 못했다.
    bool worldGlyphsStale_ = false;
    // 월드 위젯을 그린 횟수다. 보관 표면이 프레임을 가른다.
    uint64 worldFrame_ = 0;
    // 월드 위젯을 단 World다. World가 끝나면 비운다(ReleaseWorld).
    World* world_ = nullptr;
    ContextId worldContext_{};
    bool drawn_ = false;
};

} // namespace rocks::editor
