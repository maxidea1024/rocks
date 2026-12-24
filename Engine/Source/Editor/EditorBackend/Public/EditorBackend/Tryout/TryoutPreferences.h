#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// Tryout 사용자 설정이다(Docs/Design/AudioSystem 3.60c.3절 — UE ULevelEditorPlaySettings).
// Editor Preferences의 Tryout 절에 서고, 바꾼 값은 사용자 층에 저장된다. EditorFramework 모듈이
// 등록한다. 값은 Tryout을 시작할 때 읽으므로 바꾸면 다음 Tryout부터다.
//
// 사용 예:
//   const void* found = context.FindSettings(GeneratedType<TryoutPreferences>::Id());
//   const bool sound =
//       found == nullptr || static_cast<const TryoutPreferences*>(found)->enableGameSound;
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "Tryout"), DisplayName = "Tryout",
             Help = "How the editor runs the level in Tryout.")
struct TryoutPreferences {
    ROCKS_GENERATED_BODY()

    // Tryout의 게임 소리를 낸다(UE EnableGameSound). 끄면 게임은 그대로 돌고 소리만 나지 않는다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Game", DisplayName = "Enable Game Sound",
                   Help = "Whether the game plays sound in Tryout. Changes apply to the next "
                          "Tryout.")
    bool enableGameSound = true;
};

} // namespace rocks::editor
