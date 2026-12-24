#pragma once

#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Tryout 설정의 콘솔 이름 영역이다.
inline constexpr StringView TryoutSettingRegion = "tryout";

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
};

} // namespace rocks::editor
