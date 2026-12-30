#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 즐겨 찾는 머티리얼 노드다(Docs/Design/MaterialEditor 13.4절 MED69 — UE
// UMaterialEditorOptions::FavoriteExpressions). 사용자 층에 저장하고 설정 화면에는 나오지 않는다
// (Edit 아님). 노드 메뉴에서 바꾸고 MaterialNodeFavorites가 읽고 쓴다. EditorMaterial 모듈이
// 등록한다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "MaterialFavorites"),
             DisplayName = "Material Favorites",
             Help = "The favorite nodes of the material editor.")
struct MaterialFavoriteSettings {
    ROCKS_GENERATED_BODY()

    explicit MaterialFavoriteSettings(Allocator& allocator) noexcept : nodes(allocator) {
    }

    // 노드 종류 이름이다("Material.Multiply"). 더한 차례이고 겹치지 않는다. 지금 없는 종류의
    // 이름도 남는다(플러그인을 끈 동안 지워지지 않게).
    ROCKS_PROPERTY(UserConfig) Array<String> nodes;
};

} // namespace rocks::editor
