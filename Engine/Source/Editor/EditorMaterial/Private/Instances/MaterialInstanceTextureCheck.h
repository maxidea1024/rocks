#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Material/FontPageIssue.h>
#include <MaterialCompiler/MaterialIrType.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::editor {

struct MaterialInstanceRow;

enum class MaterialTextureProblem : uint8 {
    None,
    // 에셋이 없거나, 열지 못하거나, 머티리얼이 읽을 수 있는 텍스처가 아니다.
    Unusable,
    // 텍스처의 종류(2D, 큐브 등)가 노드의 것과 다르다.
    WrongKind,
    // 가상 텍스처를 읽는 노드에 보통 텍스처를 주었거나 그 반대다.
    NeedsVirtual,
    NeedsNonVirtual,
    // 노드가 다른 종류의 데이터로 읽는다(예: 노멀 맵을 Color로).
    SamplerType,
    // Normal이나 Masks로 읽는데 텍스처의 sRGB가 켜져 있다.
    Srgb,
    // 글꼴을 열지 못하거나 고른 페이지가 없다(fontIssue). 인스턴스의 값은 쓰이지 않는다.
    FontPage
};

// 텍스처나 글꼴 줄 하나를 검사한 결과다. 글꼴은 고른 페이지의 텍스처를 본다. problem이 쓰지 않는
// 칸은 기본값이다.
struct MaterialTextureFinding {
    MaterialTextureProblem problem = MaterialTextureProblem::None;
    // WrongKind에서 텍스처의 종류와 노드가 읽는 종류다.
    material::IrTextureKind kind = material::IrTextureKind::None;
    material::IrTextureKind neededKind = material::IrTextureKind::None;
    // SamplerType·Srgb에서 노드의 샘플러 종류와 텍스처에 맞는 종류다.
    material::SamplerType sampler = material::SamplerType::Color;
    material::SamplerType textureSampler = material::SamplerType::Color;
    // FontPage에서 까닭, 고른 페이지, 글꼴의 페이지 수다.
    FontPageIssue fontIssue = FontPageIssue::None;
    int32 fontPage = 0;
    int32 fontPageCount = 0;

    // 텍스처를 쓸 수 없는가다. 나머지는 색이 틀릴 수 있다는 경고다(UE와 같다).
    bool IsError() const noexcept {
        return problem == MaterialTextureProblem::Unusable ||
               problem == MaterialTextureProblem::WrongKind ||
               problem == MaterialTextureProblem::NeedsVirtual ||
               problem == MaterialTextureProblem::NeedsNonVirtual ||
               problem == MaterialTextureProblem::FontPage;
    }

    friend bool operator==(const MaterialTextureFinding&,
                           const MaterialTextureFinding&) noexcept = default;
};

// row의 지금 텍스처를 파라미터 노드가 읽을 수 있는지 본다(Docs/Design/MaterialEditor 15.5c절 — UE
// FMaterialInstanceEditor::RefreshOnScreenTextureWarnings). 텍스처나 글꼴 칸이 아니거나, 비었거나,
// 노드를 읽지 못하면 None이다. 글꼴 노드에는 샘플러 종류가 없으므로 기본 페이지의 것과 견준다
// (Docs/Design/MaterialSystem 6.15절 6항). 닫힌 에셋은 연다. 읽은 에셋은 used 뒤에 더한다(바뀌면
// 다시 본다). 오류: 할당 실패.
//
// 사용 예:
//   auto found = CheckMaterialInstanceTexture(packages, catalog, row, used);
//   if (found && found.Value().problem != MaterialTextureProblem::None) {
//       Show(DescribeMaterialTextureFinding(found.Value()));
//   }
//
// 스레드: 에셋 Registry의 소유 스레드 전용이다.
Result<MaterialTextureFinding>
CheckMaterialInstanceTexture(EditorPackageSet& packages,
                             const material::MaterialNodeCatalog& catalog,
                             const MaterialInstanceRow& row, Array<AssetId>& used) noexcept;

// finding을 고치는 방법까지 담은 한 문장이다. None이면 빈 글이다.
Text DescribeMaterialTextureFinding(const MaterialTextureFinding& finding) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
