#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class MaterialCookCatalog;
struct MaterialLayerStackView;

} // namespace rocks

namespace rocks::ui {

class ComboButton;
class Element;

} // namespace rocks::ui

namespace rocks::editor {

class EditorAssetSession;

// self-test가 레이어 화면에서 쓰는 함수들이다(Docs/Design/MaterialEditor 15.8절).
struct MaterialCheckLayers {
    // 바위와 이끼의 레이어, 스칼라 하나로 섞는 혼합이다.
    AssetId rock{};
    AssetId moss{};
    AssetId coverage{};
};

// 이끼 레이어의 이름과, 세 함수의 파라미터가 든 묶음, 혼합의 파라미터다.
inline constexpr StringView MaterialCheckMossName = "Moss";
inline constexpr StringView MaterialCheckLayerGroup = "Surface";
inline constexpr StringView MaterialCheckCoverageName = "Coverage";

// 함수 셋을 /Game/SelfTest에 만든다. 이미 있으면(다른 창의 검사가 만듦) 그것을 준다.
// 오류: 에셋 만들기의 오류.
Result<MaterialCheckLayers> MakeMaterialCheckLayers(Allocator& allocator,
                                                    EditorAssetSession& assets,
                                                    const MaterialCookCatalog& catalog) noexcept;

// 배경에 바위를, 그 위에 이끼를 놓는다. stack은 비었거나 배경만 있어야 한다. 오류: 할당 실패.
Result<void> FillMaterialCheckStack(const MaterialCheckLayers& layers,
                                    MaterialLayerStackView& stack) noexcept;

// root 아래의 첫 ComboButton이다. 없으면 null이다.
ui::ComboButton* FindCheckCombo(ui::Element& root) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
