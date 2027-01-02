#pragma once

#include "TryoutGameInput.h"
#include "TryoutGameUi.h"
#include "TryoutGameView.h"
#include "TryoutMouseHint.h"
#include "TryoutMouseLabel.h"
#include "TryoutStreamingView.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/Rendering/SceneViewProvider.h>
#include <EditorFramework/Rendering/SceneViewRegistration.h>
#include <EditorFramework/Shell/TryoutShownView.h>
#include <EditorFramework/Shell/TryoutViewports.h>
#include <Engine/Engine.h>
#include <Gameplay/Camera/PlayerCamera.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {

class GameInstanceClient;
class World;

} // namespace rocks

namespace rocks::editor {

class SceneViewRegistry;
class ShellSceneRendering;
class TryoutWorldSource;

// 게임 화면 재료다. 모두 화면보다 오래 산다.
struct TryoutGameScreenArgs {
    // 셸 장면 렌더 서비스다(null이면 검은 화면만 보인다 — 시험).
    ShellSceneRendering* scenes = nullptr;
    // view 등록부다(null이면 scenes의 것 — 시험이 따로 준다. 둘 다 없으면 걸지 않는다).
    SceneViewRegistry* views = nullptr;
    // 게임 화면을 끼울 자리다(null이면 화면 없이 돈다).
    TryoutViewports* viewports = nullptr;
    // 게임 World를 보이는 에디터 패널의 소스다(null이면 없다 — 시험). World가 끝나기 전에 놓게
    // 한다.
    TryoutWorldSource* worlds = nullptr;
    // StartEjected로 시작할 게임이다(54.6절 Simulate). 처음부터 편집 카메라 둘레의 셀을 읽는다.
    bool startsEjected = false;
    TryoutGameInputArgs input{};
    TryoutGameUiArgs ui{};
    // 셰이퍼가 없으면 안내 글을 두지 않는다.
    TryoutMouseHintArgs mouseHint{};
};

// Tryout 세션 하나의 게임 화면이다(Docs/Design/RocksStrata 53.3절 — UE StartPlayInEditorSession이
// viewport에 다는 게임 viewport 클라이언트 자리). 세션 Engine의 hook으로 렌더 연결을 붙이고,
// 프레임마다 지금 게임 World와 플레이어 카메라를 따라가 그 World의 장면 view를 채운다.
//
// 사용 예(셸 Tryout):
//   args.hooks = &screen;                       // 세션 Start 앞
//   (void)screen.Open();                        // Start가 성공한 뒤
//   screen.Update(*session.Client());           // Step마다(Tryout 설정 묶음 안)
//   screen.DrawUi(*session.Client(), buffer);   // 화면이 든 창의 배치 뒤마다(세션 안)
//   screen.Close();                             // Engine을 끝내기 전
//
// 수명: 세션 Engine보다 오래 산다(Engine이 hook을 가리킨다). 셸 UI 스레드 전용이다.
class TryoutGameScreen final : public EngineLoopHooks, private SceneViewProvider {
public:
    TryoutGameScreen(Allocator& allocator, const TryoutGameScreenArgs& args) noexcept;
    ~TryoutGameScreen() noexcept;

    TryoutGameScreen(const TryoutGameScreen&) = delete;
    TryoutGameScreen& operator=(const TryoutGameScreen&) = delete;

    // 기본 맵이 열리기 전에 셸의 렌더 장면 연결을 세션 Engine에 붙인다(EngineRuntime 16.9절).
    Result<void> OnSubsystemsReady(Engine& engine) noexcept override;
    // 게임 프레임의 첫 단계에서 모은 입력을 게임에 준다.
    void PumpEvents(Engine& engine) noexcept override;
    // 게임 UI를 World보다 먼저 뗀다.
    void BeginShutdown(Engine& engine) noexcept override;
    // 놓은 화면의 카메라를 World의 스트리밍 소스로 등록한다(STD397).
    void OnWorldCreated(Engine& engine, World& world) noexcept override;
    // 에디터 패널이 끝나는 World를 놓게 한다(54.3절).
    void OnWorldEnding(Engine& engine, World& world) noexcept override;

    // 화면 요소를 만들어 지금 자리에 보이고 client의 플레이어에 입력을 단다. 오류: 이미 열림
    // AlreadyExists, 할당 실패 OutOfMemory.
    Result<void> Open(GameInstanceClient& client) noexcept;

    // RunFrame 뒤에 부른다. 게임 World가 바뀌었으면 view 등록을 옮기고, 플레이어 카메라를 읽어 그
    // 시점을 게임에도 준다. 열지 않았으면 무동작이다.
    void Update(GameInstanceClient& client) noexcept;

    // 게임 UI를 화면 크기로 buffer에 쌓고 화면이 그것을 장면 위에 보이게 한다. 조종을 놓은
    // 동안에는 장면의 월드 공간 위젯만 쌓는다. 장면을 보이는 요소(SceneElement)가 든 창의 배치가
    // 끝난 뒤, 그 창의 그리기 목록을 만들기 전에 세션 안에서 부른다. 열지 않았으면
    // 무동작이다. 실패는 같은 오류가 이어지는 동안 한 번 남긴다.
    void DrawUi(GameInstanceClient& client, ui::UiDrawBuffer& buffer) noexcept;

    // 셸 글꼴의 글리프 그림이 바뀌었다(TryoutGameUi::InvalidateGlyphs).
    void InvalidateUiGlyphs() noexcept {
        ui_.InvalidateGlyphs();
    }

    // 아직 읽는 게임 글꼴이 있는지다(TryoutGameUi::IsLoadingFonts).
    bool IsLoadingFonts() const noexcept {
        return ui_.IsLoadingFonts();
    }

    // 셸이 글리프와 아이콘을 올렸다(TryoutGameUi::NoteTexturesUploaded).
    void NoteTexturesUploaded(uint64 beforeUpload) noexcept {
        ui_.NoteTexturesUploaded(beforeUpload);
    }

    // 조종을 놓을 수 있는지다(54.5절 — 화면이 레벨 viewport에 보이고 아직 놓지 않았음).
    bool CanEject() const noexcept;
    // 조종을 놓은 상태인지다.
    bool IsEjected() const noexcept;
    // 조종을 놓는다: 입력을 에디터에 돌려주고 자리가 게임 World를 편집 화면으로 보이게 한다. 게임은
    // 계속 돌고 플레이어와 폰은 그대로다. 세션 밖에서 부른다. 오류: CanEject가 거짓이면 NotReady.
    Result<void> Eject() noexcept;
    // 처음부터 놓은 화면으로 시작한다(54.6절 Simulate): Eject와 같지만 카메라가 편집 카메라 자리에
    // 남는다. 실패하면 플레이어 둘레의 셀을 읽는다. 오류는 Eject와 같다.
    Result<void> StartEjected() noexcept;
    // 놓은 화면이 지금 보는 자리다(TryoutViewports::EjectedViewPoint).
    Optional<TryoutViewPoint> EjectedViewPoint() const noexcept;
    // 지금 게임 장면을 보이는 요소다: 게임 화면이거나, 조종을 놓았으면 자리의 편집 화면이다. 이
    // 요소가 든 창을 그릴 때 DrawUi를 부른다. 보이는 곳이 없으면 null이다.
    const ui::Element* SceneElement() const noexcept;
    // 다시 잡는다: 게임 화면을 되돌리고 키보드 초점을 준다. 마우스는 누를 때 잡는다. 놓지 않았으면
    // 무동작이다.
    void Possess() noexcept;
    // 놓은 화면이 게임 World를 놓고 편집 World로 돌아가게 한다. 세션이 Running인 동안
    // 세션 밖에서 불러야 열려 있던 끌기가 닫힌다(끝내기를 요청한 뒤여도 된다). 놓지 않았으면
    // 무동작이다.
    void LeaveEjected() noexcept;

    // view 등록을 풀고 화면을 자리에서 뗀다(여러 번 불러도 된다).
    void Close() noexcept;

    // 화면 요소다(열지 않았으면 null — self-test·시험).
    const SharedPtr<TryoutGameView>& View() const noexcept {
        return view_;
    }

    // 지금 보이는 그림이다(ShellTryoutState::ShownView).
    Optional<TryoutShownView> ShownView() const noexcept;

    // 마우스 안내 글이다(두지 않았으면 null — self-test·시험).
    const TryoutMouseHint* MouseHint() const noexcept {
        return hint_.Get();
    }

    // viewport 툴바의 마우스 안내다(두지 않았으면 null — self-test·시험). 게임이 마우스를 잡은
    // 동안만 보인다.
    const TryoutMouseLabel* ToolBarHint() const noexcept {
        return toolBarHint_.Get();
    }

    TryoutGameInput& Input() noexcept {
        return input_;
    }
    const TryoutGameInput& Input() const noexcept {
        return input_;
    }

    // 지금 플레이어 카메라다(찾지 못했으면 null). 다음 Update까지 유효하다.
    const PlayerCamera* Camera() const noexcept {
        return hasCamera_ ? &camera_ : nullptr;
    }

    // 플레이어 카메라를 찾았는지다(시험).
    bool HasCamera() const noexcept {
        return hasCamera_;
    }

private:
    bool FillSceneView(render::ViewDesc& view, render::ViewId id) noexcept override;
    Span<const PostProcessLayer> CameraPostProcessLayers() const noexcept override;
    void OnSceneViewDrawn() noexcept override;
    void OnSceneChanged() noexcept override;

    // 입력을 에디터에 돌려주고 화면을 놓는다(point가 비면 카메라는 그대로다).
    Result<void> EjectAt(const Optional<TryoutViewPoint>& point) noexcept;
    // 자리에 끼울 요소를 만든다: 안내 글이 있으면 화면과 글을 겹친 것, 없으면 화면이다.
    Result<SharedPtr<ui::Element>> MakeContent() noexcept;
    // viewport 툴바의 마우스 안내를 만든다. 실패하면 Warning 뒤 없이 간다.
    void MakeToolBarHint() noexcept;
    // world에 view를 건다(이미 건 World면 무동작, null이면 떼기만 한다).
    void FollowWorld(World* world) noexcept;
    void ReadCamera(GameInstanceClient& client) noexcept;
    // 플레이어가 보는 시점을 게임에 준다(Docs/Design/TouchInput.ko.md 5.5절). 게임은 다음 프레임의
    // 입력을 이 시점으로 판정한다(마우스와 터치가 가리키는 Actor, 화면과 World 자리 바꾸기).
    void ShareSceneView(GameInstanceClient& client) noexcept;

    Allocator& allocator_;
    TryoutGameScreenArgs args_;
    SceneViewRegistry* views_ = nullptr;
    SharedPtr<TryoutGameView> view_;
    SharedPtr<TryoutMouseHint> hint_;
    SharedPtr<TryoutMouseLabel> toolBarHint_;
    TryoutGameInput input_;
    TryoutGameUi ui_;
    TryoutStreamingView streamingView_;
    SceneViewRegistration registration_;
    // view를 건 World다. 맵을 옮기면 새 World가 같은 주소를 쓸 수 있어 문맥 id도 함께 본다.
    World* world_ = nullptr;
    ContextId worldContext_{};
    PlayerCamera camera_;
    Array<PostProcessLayer> postLayers_;
    bool hasCamera_ = false;
    // 아직 그리지 않은 카메라 끊김이다(버린 장면 프레임이 끊김을 잃지 않게 그릴 때까지 남긴다).
    bool cutPending_ = false;
    uint32 frameIndex_ = 0;
    ErrorCode reportedCameraError_ = ErrorCode::None;
    ErrorCode reportedUiError_ = ErrorCode::None;
};

} // namespace rocks::editor
