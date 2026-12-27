#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Tryout 설정의 콘솔 이름 영역이다.
inline constexpr StringView TryoutSettingRegion = "tryout";

// 게임 화면의 마우스 안내 글이 놓이는 자리다(UE ELabelAnchorMode). 값은 위에서 아래로 세 줄, 줄마다
// 왼쪽에서 오른쪽으로 세 칸이다.
ROCKS_ENUM()
enum class TryoutMouseHintPosition : uint8 {
    TopLeft ROCKS_ENUMERATOR(DisplayName = "Top Left") = 0,
    TopCenter ROCKS_ENUMERATOR(DisplayName = "Top Center") = 1,
    TopRight ROCKS_ENUMERATOR(DisplayName = "Top Right") = 2,
    CenterLeft ROCKS_ENUMERATOR(DisplayName = "Center Left") = 3,
    Centered ROCKS_ENUMERATOR(DisplayName = "Centered") = 4,
    CenterRight ROCKS_ENUMERATOR(DisplayName = "Center Right") = 5,
    BottomLeft ROCKS_ENUMERATOR(DisplayName = "Bottom Left") = 6,
    BottomCenter ROCKS_ENUMERATOR(DisplayName = "Bottom Center") = 7,
    BottomRight ROCKS_ENUMERATOR(DisplayName = "Bottom Right") = 8
};

// 한 번에 띄우는 플레이어 수의 상한이다(UE MAX_PIE_INSTANCES - 1).
inline constexpr int32 TryoutMaxPlayers = 10;

// 게임을 어디에 띄우는지다(UE EPlayModeType).
ROCKS_ENUM()
enum class TryoutPlayMode : uint8 {
    // 지금 레벨 viewport 안이다.
    SelectedViewport ROCKS_ENUMERATOR(DisplayName = "Selected Viewport") = 0,
    // 게임만 보이는 새 창이다.
    NewWindow ROCKS_ENUMERATOR(DisplayName = "New Editor Window") = 1
};

// Tryout을 시작하는 방식의 설정이다(UE ULevelEditorPlaySettings). Editor branch의 설정 struct라
// Editor Preferences의 Tryout 절에 서고, 바꾼 값은 사용자 층에 저장된다. EditorFramework 모듈이
// 등록하고 셸이 Tryout을 시작할 때 읽는다. 바꾸면 다음 Tryout부터 따른다. Tryout 절의 설정은 모두
// 이 타입의 필드로 둔다(절 하나에 설정 타입은 하나다. 둘을 등록하면 AlreadyExists로 에디터가
// 시작하지 못한다).
//
// 사용 예:
//   const void* found = context.FindSettings(GeneratedType<TryoutPlaySettings>::Id());
//   const bool streams =
//       found == nullptr || static_cast<const TryoutPlaySettings*>(found)->worldStreaming;
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "Tryout"), DisplayName = "Tryout",
             Help = "How the editor plays the open level.")
struct TryoutPlaySettings {
    ROCKS_GENERATED_BODY()

    // 스트리밍을 켠 레벨을 쿠킹한 게임처럼 셀로 나눠 읽는다. 끄면 레벨 전체를 한 번에 편입한다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "World Streaming", DisplayName = "Stream Cells",
                   Help = "Load the cells of a streaming level around the player, as the cooked "
                          "game does. When off, Tryout loads the whole level at once.",
                   ConsoleName = "tryout.world_streaming")
    bool worldStreaming = true;

    // Tryout의 게임 소리를 낸다(UE EnableGameSound — Docs/Design/AudioSystem 3.60c.3절). 끄면
    // 게임은 그대로 돌고 소리만 나지 않는다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Game", DisplayName = "Enable Game Sound",
                   Help = "Whether the game plays sound in Tryout. Changes apply to the next "
                          "Tryout.")
    bool enableGameSound = true;

    // 시작할 때 게임 화면에 키보드 초점을 준다(UE GameGetsMouseControl). 끄면 초점은 에디터에 남고
    // 게임 화면을 눌러야 게임이 입력을 받는다. 켜도 마우스는 누르거나 게임이 청할 때 잡는다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Game", DisplayName = "Game Gets Mouse Control",
                   Help = "Give the game view the keyboard focus when Tryout starts. When off, "
                          "click the game view first.")
    bool gameGetsMouseControl = false;

    // 게임 화면에 마우스를 잡고 돌려받는 방법을 알리는 글을 보인다(UE ShowMouseControlLabel).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Game", DisplayName = "Show Mouse Control Label",
                   Help = "Show how to give the mouse to the game and how to get it back over the "
                          "game view.")
    bool showMouseControlLabel = true;

    // 그 글의 자리다(UE MouseControlLabelPosition).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Game",
                   DisplayName = "Mouse Control Label Position",
                   Help = "Where the mouse control label sits in the game view.")
    TryoutMouseHintPosition mouseControlLabelPosition = TryoutMouseHintPosition::TopLeft;

    // 마지막으로 고른 Play 방식이다(UE LastExecutedPlayModeType). 툴바의 Play와 Alt+P가 이 방식으로
    // 시작한다. Play Options 메뉴가 바꾸므로 설정 화면에는 보이지 않는다.
    ROCKS_PROPERTY(UserConfig)
    TryoutPlayMode lastPlayMode = TryoutPlayMode::SelectedViewport;

    // 새 창의 게임 화면 크기(물리 픽셀)다(UE NewWindowWidth·NewWindowHeight). 0이면 작업 영역의
    // 4분의 3이다. 창을 닫을 때 마지막 크기를 적는다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Game Viewport Settings",
                   DisplayName = "New Viewport Width", Min = 0,
                   Help =
                       "Width of the game view in a new window, in pixels. 0 uses three quarters "
                       "of the work area.")
    int32 newWindowWidth = 1280;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Game Viewport Settings",
                   DisplayName = "New Viewport Height", Min = 0,
                   Help = "Height of the game view in a new window, in pixels. 0 uses three "
                          "quarters of the work area.")
    int32 newWindowHeight = 720;

    // 새 창의 게임 화면 왼쪽 위의 바탕 화면 좌표다(UE NewWindowPosition). (-1, -1)이면 가운데다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Game Viewport Settings",
                   DisplayName = "New Window Position",
                   Help = "Where the game view of a new window goes on the desktop, in pixels. "
                          "(-1, -1) centers the window.")
    IntVec2 newWindowPosition{-1, -1};

    // 새 창을 늘 화면 가운데에 연다(UE CenterNewWindow). 켜면 닫을 때 자리를 적지 않는다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Game Viewport Settings",
                   DisplayName = "Always Center Window to Screen",
                   Help = "Always open the new window at the center of the screen.")
    bool centerNewWindow = false;

    // 새 창을 에디터 주 창 위에 둔다(UE PIEAlwaysOnTop).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Play in New Window", DisplayName = "Always On Top",
                   Help = "Keep the new window above the editor window.")
    bool newWindowAlwaysOnTop = false;

    // 함께 띄우는 플레이어 수다(UE PlayNumberOfClients). 첫 플레이어는 Play 방식을 따르고 나머지는
    // 새 창에서 돈다. 플레이어마다 따로 도는 게임이다(Docs/Design/RocksStrata 57장).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Multiplayer Options",
                   DisplayName = "Number of Players", Min = 1, Max = 10,
                   Help = "How many games to run at once. The first one follows the play mode, the "
                          "others open in their own windows.")
    int32 numberOfPlayers = 1;

    // 두 번째 플레이어부터의 새 창 크기(물리 픽셀)다(UE ClientWindowWidth·ClientWindowHeight).
    // 0이면 작업 영역의 4분의 3이다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Multiplayer Options",
                   DisplayName = "Player Viewport Width", Min = 0,
                   Help = "Width of the game view of the additional players, in pixels. 0 uses "
                          "three quarters of the work area.")
    int32 playerWindowWidth = 640;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Multiplayer Options",
                   DisplayName = "Player Viewport Height", Min = 0,
                   Help = "Height of the game view of the additional players, in pixels. 0 uses "
                          "three quarters of the work area.")
    int32 playerWindowHeight = 480;

    // 게임패드의 입력을 초점이 있는 게임의 다음 게임에 준다(UE RouteGamepadToSecondWindow). 한
    // 사람은 키보드와 마우스로, 다른 사람은 게임패드로 시험할 때 쓴다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Multiplayer Options",
                   DisplayName = "Route 1st Gamepad to 2nd Player",
                   Help = "Send gamepad input to the game after the focused one, so that one "
                          "person can play with the keyboard and mouse and another with a "
                          "gamepad.")
    bool routeGamepadToSecondPlayer = false;

    // 첫 플레이어의 게임만 소리를 낸다(UE SoloAudioInFirstPIEClient).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Multiplayer Options",
                   DisplayName = "Solo Audio in First Player",
                   Help = "Only the first player's game plays sound. Changes apply to the next "
                          "Tryout.")
    bool soloAudioInFirstPlayer = false;
};

} // namespace rocks::editor
