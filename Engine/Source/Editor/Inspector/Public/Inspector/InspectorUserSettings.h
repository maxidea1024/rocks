#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// Inspector 사용자 설정이다(Docs/Design/RocksStrata 29장 ST6d2c2·31장 STD137 — UE는 보기마다가
// 아니라 편집기 설정 하나). Editor branch의 설정 struct라 Editor Preferences의 Inspector 절에 서고,
// 바꾼 값은 사용자 층(`<UserData>/<Project>/Config/Editor.json`)에 저장된다. Inspector 모듈이
// RegisterSettings로 등록하고, 보기·원본은 이 값을 InspectorPreferences로 읽고 쓴다(config가 없을
// 때는 InspectorPreferences가 자기 값을 쓴다).
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "Inspector"), DisplayName = "Inspector",
             Help = "How the Inspector shows and edits properties.")
struct InspectorUserSettings {
    ROCKS_GENERATED_BODY()

    // 배율 잠금이다(UE SelectionDetails.PreserveScaleRatio — 기본 꺼짐). 켜면 비율 행(Actor
    // Transform의 Scale 행)의 한 축을 바꿀 때 대상마다 다른 축을 같은 비율로 맞춘다(새 값 / 옛 값 —
    // 옛 값이 0 근처면 다른 축은 그대로). 이름 칸 잠금 버튼이 바꾼다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Transform", DisplayName = "Preserve Scale Ratio",
                   Help = "Changing one scale axis scales the other axes by the same ratio.")
    bool preserveScaleRatio = false;

    // 컴포넌트 트리가 차지하는 높이의 몫이다(47장 47.4.1절 6 — UE SActorDetails splitter 처음 값
    // 0.2). 트리와 속성 사이 손잡이를 끌면 바뀐다. 읽는 쪽이 0.05–0.95로 자른다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Layout", DisplayName = "Component Tree Height",
                   Help = "The share of the Inspector height that the component tree takes.")
    float componentTreeRatio = 0.2f;
};

} // namespace rocks::editor
