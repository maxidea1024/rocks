#pragma once

#include <EditorBackend/WorldEditing/PrefabPivot.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 고른 Actor로 prefab을 만들 때의 사용자 설정이다(Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md — UE
// ULevelInstanceEditorPerProjectUserSettings). Editor branch의 설정 struct이고 값은 사용자 층에
// 저장된다. LevelEditor 모듈이 등록하고, 만들기 창이 마지막에 쓴 값으로 바꾼다.
//
// 사용 예:
//   const auto* options = static_cast<const MakePrefabUserSettings*>(
//       config.FindSettings(GeneratedType<MakePrefabUserSettings>::Id()));
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "MakePrefab"), DisplayName = "Create Prefab",
             Help = "How the editor makes a prefab from the selected actors.")
struct MakePrefabUserSettings {
    ROCKS_GENERATED_BODY()

    // 끄면 만들 때 창을 띄우지 않고 pivot을 그대로 쓴다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Create", DisplayName = "Always Show Dialog",
                   Help = "Whether the options dialog opens every time a prefab is made from the "
                          "selected actors. If this is off, the last options are used.")
    bool alwaysShowDialog = true;

    // 새 prefab의 원점이다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Create", DisplayName = "Pivot Type",
                   Help = "Where the origin of the new prefab is.")
    PrefabPivotKind pivot = PrefabPivotKind::BottomCenter;
};

} // namespace rocks::editor
