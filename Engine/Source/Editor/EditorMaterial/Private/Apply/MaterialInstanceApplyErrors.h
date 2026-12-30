#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AssetIndex;
class EditorPackageSet;
class MaterialCookCatalog;

} // namespace rocks

namespace rocks::nodegraph {

struct GraphDiagnosticList;

} // namespace rocks::nodegraph

namespace rocks::editor {

class AppliedAssetReader;
class MaterialAssetTitles;
struct MaterialApplyErrors;

// 적용하기 전에 번역해 볼 인스턴스 수의 상한이다. 적용을 오래 붙들지 않게 한다.
inline constexpr usize MaterialApplyInstanceLimit = 10;

struct MaterialInstanceApplySources {
    EditorPackageSet& packages;
    const AssetIndex& index;
    const MaterialCookCatalog& catalog;
    // 적용할 머티리얼이다. 열린 판을 읽는다.
    AssetId asset{};
    ObjectHandle material{};
    material::MaterialTranslationTarget target{};
    // 없으면 문서의 이름만 쓴다.
    const MaterialAssetTitles* titles = nullptr;
    // 다른 창이 적용하지 않은 에셋을 적용한 판으로 읽는다(없으면 열린 판).
    AppliedAssetReader* applied = nullptr;
};

// 셰이더를 따로 갖는 파생 인스턴스를 지금 그래프로 번역해 보고, 그 인스턴스에만 있는 오류를 out에
// 더한다(Docs/Design/MaterialEditor MED117 — UE FMaterialEditor::UpdateOriginalMaterial). 줄은
// "인스턴스 — 노드: 까닭"이다. known은 머티리얼 자신의 진단이고 거기 있는 오류는 빼고 센다.
//
// 번역이 같은 인스턴스는 하나로 보고, MaterialApplyInstanceLimit개까지만 번역한다. 보지 못한 수는
// out.uncheckedInstances다. 셰이더 컴파일은 기다리지 않는다. 읽지 못한 인스턴스는 로그를 남기고
// 건너뛴다. 오류: 할당 실패.
//
// 사용 예:
//   (void)ReadMaterialInstanceApplyErrors(allocator, sources, diagnosis.Diagnostics(), errors);
Result<void> ReadMaterialInstanceApplyErrors(Allocator& allocator,
                                             const MaterialInstanceApplySources& sources,
                                             const nodegraph::GraphDiagnosticList& known,
                                             MaterialApplyErrors& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
