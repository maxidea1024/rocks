#include "MaterialCookLog.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/Containers/Array.h>
#include <MaterialCook/MaterialEditorShaderSetRebuilder.h>

// 셰이더 묶음 Record 다시 만들기 hook 구현이다(Docs/Design/MaterialSystem 12.8절 MS3d4b).
namespace rocks {

Result<bool> MaterialEditorShaderSetRebuilder::Rebuild(const CookArtifactRequest& request,
                                                       const CookedManifestEntry& package,
                                                       MaterialShaderBundleRecord& out) noexcept {
    if (request.editorPackages == nullptr || request.allocator == nullptr ||
        request.profile == nullptr) {
        Log::Error(
            LogMaterialCook,
            "The shader bundle of material {Asset} cannot be rebuilt: the artifact stage has "
            "no editor package set",
            package.asset);
        return Result<bool>::Success(false);
    }

    // 부분 쿠킹이 이전 매니페스트에서 옮긴 패키지는 cookKey가 지금 원천과 맞는지 모른다 — 다시
    // 만들면 패키지가 가리키지 않는 집합이 될 수 있으므로 만들지 않는다.
    usize low = 0;
    usize high = request.mergedPackages.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(request.mergedPackages[middle].value, package.asset.value)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < request.mergedPackages.Size() && request.mergedPackages[low] == package.asset) {
        Log::Error(LogMaterialCook,
                   "The shader bundle of material {Asset} cannot be rebuilt: the package was "
                   "carried over from the previous manifest by a partial cook — cook the material "
                   "again",
                   package.asset);
        return Result<bool>::Success(false);
    }

    Allocator& allocator = *request.allocator;
    EditorPackageSet& packages = *request.editorPackages;
    // 이번에 연 패키지만 닫도록 지금 열린 id를 적어 둔다.
    Array<AssetId> before(allocator);
    if (auto reserved = before.TryReserve(packages.Count()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (usize index = 0; index < packages.Count(); ++index) {
        (void)before.TryPushBack(packages.At(index).id);
    }

    uint64 opens = 0;
    EditorDependencyOpener dependencies(packages, opens);
    AssetDiagnostic failure;
    auto opened = dependencies.Open(package.asset, &failure);
    Result<void> built = Result<void>::Success();
    if (opened) {
        AssetIndexEntry entry(allocator);
        entry.id = package.asset;
        MemoryPackageSink sink(allocator);
        Array<CookDiagnostic> warnings(allocator);
        CookContext context;
        context.allocator = &allocator;
        context.registry = &packages.Registry();
        context.access = packages.Access();
        context.package = opened.Value();
        context.entry = &entry;
        // Cook과 같은 사용 대상 유도다(12.8절 MS3g — 없으면 선언만이라 다른 Record가 된다).
        context.index = request.index;
        context.cookKey = package.cookKey;
        context.profile = request.profile;
        context.bulkSource = dependencies.BulkSource(package.asset);
        // 너겟 없음 — 늘 새로 번역한다(Record가 없거나 손상됐거나 verify의 기준값이다).
        context.nuggets = nullptr;
        context.sink = &sink;
        context.failure = &failure;
        context.warnings = &warnings;
        context.dependencies = &dependencies;
        built = processor_->BuildBundles(context, out);
        // 처리기 경고는 Log만 남긴다(병합·재사용 항목은 이번 실행에서 보고되지 않았을 수 있다).
        for (const CookDiagnostic& warning : warnings) {
            Log::Warning(LogMaterialCook,
                         "Rebuilding the shader bundle of material {Asset} warned {Code} "
                         "(related {Related}, setting {Setting})",
                         package.asset, warning.code, warning.related, warning.setting);
        }
    }

    const Result<void> closed = packages.CloseOpened(before.View());
    if (!opened) {
        if (opened.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(opened.Error());
        }

        Log::Error(LogMaterialCook,
                   "The shader bundle of material {Asset} cannot be rebuilt: the editor package "
                   "does not open ({Code}, {Error})",
                   package.asset, failure.code, opened.Error());
        return closed ? Result<bool>::Success(false) : Result<bool>::Failure(closed.Error());
    }

    if (!built) {
        if (built.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(built.Error());
        }

        Log::Error(LogMaterialCook,
                   "The shader bundle of material {Asset} cannot be rebuilt: the material cook "
                   "failed ({Code}, {Error})",
                   package.asset, failure.code, built.Error());
        return closed ? Result<bool>::Success(false) : Result<bool>::Failure(closed.Error());
    }

    if (!closed) {
        return Result<bool>::Failure(closed.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
