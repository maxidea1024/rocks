#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 천 편집의 프로젝트 설정이다(Docs/Design/MeshEditor 15.4절 3 — UE 에디터 ini `[ClothSettings]`).
// 팀이 함께 쓰는 값이라 사용자 층이 아니라 프로젝트 층에 저장한다. EditorMesh 모듈이 등록한다.
//
// 사용 예(섹션에서 천을 만들 때):
//   const auto* settings = static_cast<const ClothEditSettings*>(
//       config.FindSettings(GeneratedType<ClothEditSettings>::Id()));
//   const int32 budget = settings != nullptr ? settings->lodVertexBudget : 0;
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "ClothEditing"), DisplayName = "Cloth Editing",
             Help = "Limits of the clothing data that is made in the skeletal mesh editor.")
struct ClothEditSettings {
    ROCKS_GENERATED_BODY()

    // 천 LOD 하나의 시뮬레이션 정점 예산이다. 넘으면 경고만 한다. 0이면 검사하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Budget", DisplayName = "LOD Vertex Budget", Min = 0,
                   Help = "Warn when a cloth LOD that is made from a section has more simulation "
                          "vertices than this. 0 turns the check off.")
    int32 lodVertexBudget = 0;
};

} // namespace rocks::editor
