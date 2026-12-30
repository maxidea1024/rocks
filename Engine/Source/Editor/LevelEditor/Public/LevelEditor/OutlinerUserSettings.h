#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// Outliner 보기 사용자 설정이다(Docs/Design/RocksStrata 46.6절 — UE FActorBrowsingModeConfig).
// Editor branch의 설정 struct이고 바꾼 값은 사용자 층(`<UserData>/<Project>/Config/Editor.json`)에
// 저장된다. 설정 화면에는 나오지 않는다(Outliner의 설정 단추가 바꾼다 — UE와 같다). LevelEditor
// 모듈이 RegisterSettings로 등록하고 OutlinerPreferences가 읽고 쓴다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "Outliner"), DisplayName = "Outliner",
             Help = "What the Outliner shows.")
struct OutlinerUserSettings {
    ROCKS_GENERATED_BODY()

    // 안에 Actor가 하나도 없는 폴더를 감춘다(UE bHideEmptyFolders — 기본 꺼짐).
    ROCKS_PROPERTY(UserConfig) bool hideEmptyFolders = false;
};

} // namespace rocks::editor
