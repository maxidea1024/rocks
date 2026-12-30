#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 천 편집의 프로젝트 설정이다(Docs/Design/MeshEditor 15.4절 3 — UE 에디터 ini `[ClothSettings]`).
// 팀이 함께 쓰는 값이라 프로젝트의 Config/Editor.json5에 직접 적는다. UE처럼 설정 화면에는 없다.
// EditorMesh 모듈이 등록한다.
//
// 파일 예(<Project>/Config/Editor.json5):
//   { "ClothEditing": { "lodVertexBudget": 2000 } }
//
// 사용 예(섹션에서 천을 만들 때):
//   const auto* settings = static_cast<const ClothEditSettings*>(
//       config.FindSettings(GeneratedType<ClothEditSettings>::Id()));
//   const int32 budget = settings != nullptr ? settings->lodVertexBudget : 0;
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "ClothEditing"))
struct ClothEditSettings {
    ROCKS_GENERATED_BODY()

    // 천 LOD 하나의 시뮬레이션 정점 예산이다. 넘으면 경고만 한다. 0 이하면 검사하지 않는다.
    ROCKS_PROPERTY()
    int32 lodVertexBudget = 0;
};

} // namespace rocks::editor
