#include "BakeMaterialTranslation.h"

#include "BakeContextTable.h"

#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialTranslationPrepared.h>

namespace rocks::bake_material {

namespace bake_material_translation {

namespace {

Result<void> AddFailure(const material::MaterialTranslation& translation,
                        Array<BakeTranslationProblem>& problems) noexcept {
    BakeTranslationProblem problem;
    for (const nodegraph::GraphDiagnostic& item : translation.diagnostics.items) {
        if (item.severity == nodegraph::GraphDiagnosticSeverity::Error) {
            problem.code = item.code;
            problem.site.node = item.node;
            break;
        }
    }

    return problems.TryPushBack(problem);
}

Result<void> AddVirtualTextures(const material::MaterialTranslation& translation,
                                Array<BakeTranslationProblem>& problems) noexcept {
    constexpr uint32 Code =
        material::ToDiagnosticCode(material::MaterialDiagnosticCode::VirtualTextureUnavailable);
    for (const nodegraph::GraphDiagnostic& item : translation.diagnostics.items) {
        if (item.code != Code) {
            continue;
        }

        BakeTranslationProblem problem;
        problem.kind = BakeTranslationProblemKind::VirtualTextureUnavailable;
        problem.code = item.code;
        problem.site.op = material::IrOp::VirtualTextureLoad;
        problem.site.node = item.node;
        if (auto pushed = problems.TryPushBack(problem); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 번역 의존은 모은 참조 안이어야 한다(쿠킹 MaterialDependencyUndeclared와 같은 검사).
bool DeclaresEveryDependency(const material::MaterialTranslation& translation,
                             const MaterialCookSources& sources) noexcept {
    for (const material::MaterialTranslationDependency& dependency : translation.dependencies) {
        bool declared = false;
        for (const MaterialCookReference& reference : sources.References()) {
            declared = declared || reference.asset.value == dependency.asset;
        }

        if (!declared) {
            return false;
        }
    }

    return true;
}

Result<void> AddScanned(const BakeMaterialScan& scan,
                        Array<BakeTranslationProblem>& problems) noexcept {
    for (const BakeScanSite& site : scan.unsupported) {
        if (auto pushed = problems.TryPushBack(BakeTranslationProblem{
                .kind = BakeTranslationProblemKind::Unsupported, .site = site});
            !pushed) {
            return pushed;
        }
    }

    if (!scan.contract.HasValue()) {
        return Result<void>::Success();
    }

    return problems.TryPushBack(BakeTranslationProblem{.kind = BakeTranslationProblemKind::Contract,
                                                       .site = scan.contract.Value()});
}

} // namespace

} // namespace bake_material_translation

Result<void> TranslateBakeMaterial(Allocator& allocator, const BakeTranslationInputs& inputs,
                                   BakeMaterialTranslation& out) noexcept {
    namespace steps = bake_material_translation;
    if (inputs.prepared == nullptr || inputs.catalog == nullptr || inputs.names == nullptr ||
        inputs.target == nullptr || inputs.table == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto translated = material::TranslateMaterial(
            allocator,
            inputs.prepared->Input(*inputs.catalog, *inputs.names, nullptr, *inputs.target),
            out.translation);
        !translated) {
        return translated;
    }

    if (!out.translation.succeeded) {
        return steps::AddFailure(out.translation, out.problems);
    }

    if (auto added = steps::AddVirtualTextures(out.translation, out.problems); !added) {
        return added;
    }

    if (!steps::DeclaresEveryDependency(out.translation, inputs.prepared->Sources())) {
        BakeTranslationProblem problem;
        problem.kind = BakeTranslationProblemKind::UndeclaredDependency;
        return out.problems.TryPushBack(problem);
    }

    if (auto scanned = ScanBakeMaterial(out.translation.module, inputs.prepared->Traits(),
                                        *inputs.table, out.scan);
        !scanned) {
        return scanned;
    }

    out.usable = out.scan.unsupported.IsEmpty() && !out.scan.contract.HasValue();
    return steps::AddScanned(out.scan, out.problems);
}

} // namespace rocks::bake_material
