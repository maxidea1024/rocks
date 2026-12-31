#include "EditorPackageSetInternal.h"

#include <AssetDatabase/DerivedAssetBuildContext.h>
#include <AssetDatabase/DerivedAssetGenerator.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/DerivedAssetRecipe.h>
#include <AssetRuntime/Package.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ConstructionContext.h>

// 색인의 가상 항목(파생 에셋)을 만들어 여는 구현이다(Docs/Design/AssetSystem 24.6절).
namespace rocks {

namespace {

constexpr LogCategory LogDerivedPackages{"DerivedAssets"};

} // namespace

Result<ObjectHandle> EditorPackageSet::CreateDerivedShell(AssetId id, TypeId type,
                                                          AssetMount mount) noexcept {
    using Out = Result<ObjectHandle>;
    ConstructionContext transaction(*registry_, Access());
    auto package = NewPackage(transaction, id, PackageKind::Editor);
    if (!package) {
        return package;
    }

    if (auto asset = NewRepresentativeAsset(transaction, package.Value(), type); !asset) {
        return Out::Failure(asset.Error());
    }

    EditorPackageInfo info(*allocator_);
    info.id = id;
    info.mount = mount;
    info.derived = true;
    info.unfilled = true;
    if (auto published = PublishNew(transaction, package.Value(), Move(info)); !published) {
        return Out::Failure(published.Error());
    }

    return Out::Success(package.Value());
}

Result<ObjectHandle> EditorPackageSet::OpenForReference(AssetId id, Array<EditorWarning>* warnings,
                                                        AssetDiagnostic* failure) noexcept {
    if (registry_.Get() == nullptr || id.IsNull()) {
        return Open(id, warnings, failure);
    }

    if (const EditorPackageInfo* open = Find(id)) {
        return Result<ObjectHandle>::Success(open->package);
    }

    auto entry = config_.index->FindById(id);
    if (!entry || !entry.Value()->derived) {
        return Open(id, warnings, failure);
    }

    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        return editor_package_detail::EditorFail<ObjectHandle>(
            failure, editor_package_detail::EditorDiagnostic(code, error, id));
    };
    if (derivedGenerators_ == nullptr) {
        return fail(AssetDiagnosticCode::None, ErrorCode::PermissionDenied);
    }

    const DerivedAssetRecipe* recipe = config_.index->FindDerivedRecipe(id);
    ROCKS_ASSERT(recipe != nullptr);
    if (derivedGenerators_->Find(recipe->generator.View()) == nullptr) {
        return fail(AssetDiagnosticCode::UnsupportedVersion, ErrorCode::NotFound);
    }

    // 여는 길이 모두 하는 일이다(OpenEntry의 설명).
    if (auto synced = SyncReferences(); !synced) {
        return fail(AssetDiagnosticCode::None, synced.Error());
    }

    auto shell = CreateDerivedShell(id, entry.Value()->type, entry.Value()->mount);
    if (!shell) {
        return fail(AssetDiagnosticCode::None, shell.Error());
    }

    return shell;
}

Result<ObjectHandle> EditorPackageSet::OpenDerived(const AssetIndexEntry& entry,
                                                   Array<EditorWarning>* warnings,
                                                   AssetDiagnostic* failure) noexcept {
    using Out = Result<ObjectHandle>;
    Allocator& allocator = *allocator_;
    const AssetId id = entry.id;
    const TypeId type = entry.type;
    const AssetMount mount = entry.mount;
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        return editor_package_detail::EditorFail<ObjectHandle>(
            failure, editor_package_detail::EditorDiagnostic(code, error, id));
    };
    if (derivedGenerators_ == nullptr) {
        return fail(AssetDiagnosticCode::None, ErrorCode::PermissionDenied);
    }

    // 의존을 여는 동안 색인이 바뀔 수 있으므로 쓸 것을 모두 복사한다.
    DerivedAssetRecipe recipe(allocator);
    const DerivedAssetRecipe* stored = config_.index->FindDerivedRecipe(id);
    ROCKS_ASSERT(stored != nullptr);
    if (auto copied = recipe.TryAssign(stored->View()); !copied) {
        return fail(AssetDiagnosticCode::None, copied.Error());
    }

    Array<AssetId> dependencies(allocator);
    for (const PackageDependencyEntry& dependency : entry.dependencies) {
        if (dependency.kind != PackageDependencyKind::Hard &&
            dependency.kind != PackageDependencyKind::Build) {
            continue;
        }

        if (auto pushed = dependencies.TryPushBack(dependency.asset); !pushed) {
            return fail(AssetDiagnosticCode::None, pushed.Error());
        }
    }

    // 원본은 생성기가 의존에 적지 않았어도 연다(Build가 받는다).
    if (auto pushed = dependencies.TryPushBack(recipe.source); !pushed) {
        return fail(AssetDiagnosticCode::None, pushed.Error());
    }

    const DerivedAssetGenerator* generator = derivedGenerators_->Find(recipe.generator.View());
    if (generator == nullptr) {
        return fail(AssetDiagnosticCode::UnsupportedVersion, ErrorCode::NotFound);
    }

    // 지금 열린 id(id 순)다. 어디서 실패하든 여기에 없는 패키지를 모두 닫는다. 참조만 하려고 먼저
    // 연 id 자신은 여기에 있어 닫히지 않는다.
    Array<AssetId> before(allocator);
    if (auto reserved = before.TryReserve(open_.Size()); !reserved) {
        return fail(AssetDiagnosticCode::None, reserved.Error());
    }

    for (const EditorPackageInfo& info : open_) {
        (void)before.TryPushBack(info.id);
    }

    const usize warningsBefore = warnings != nullptr ? warnings->Size() : 0;
    auto abandon = [&](const AssetDiagnostic& diagnostic) noexcept {
        Log::Error(LogDerivedPackages,
                   "The derived asset {Id} (generator {Generator}, source {Source}) cannot be "
                   "built: {Error} ({Code} {Asset})",
                   id.value, recipe.generator.View(), recipe.source.value,
                   ErrorCodeName(diagnostic.error), AssetDiagnosticName(diagnostic.code),
                   diagnostic.asset);
        // 닫기가 실패하면 그 오류가 우선이다(남은 패키지가 열린 채다 — CloseOpened 설명).
        if (auto closed = CloseNotIn(before.View(), false); !closed) {
            return fail(AssetDiagnosticCode::None, closed.Error());
        }

        if (warnings != nullptr) {
            // 축소는 실패하지 않는다.
            (void)warnings->TryResize(warningsBefore);
        }

        return editor_package_detail::EditorFail<ObjectHandle>(failure, diagnostic);
    };
    auto abandonWith = [&](ErrorCode error) noexcept {
        return abandon(
            editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None, error, id));
    };
    for (AssetId dependency : dependencies) {
        AssetDiagnostic diagnostic;
        if (auto opened = Open(dependency, warnings, &diagnostic); !opened) {
            (void)editor_package_detail::EditorComplete(diagnostic, opened.Error(), dependency);
            // 색인에 없는 의존이다(디스크 패키지의 의존과 같은 진단).
            if (diagnostic.code == AssetDiagnosticCode::None &&
                diagnostic.error == ErrorCode::NotFound) {
                diagnostic.code = AssetDiagnosticCode::MissingDependency;
            }

            diagnostic.related = id;
            return abandon(diagnostic);
        }
    }

    const ObjectAccessContext access = Access();
    const EditorPackageInfo* sourceInfo = Find(recipe.source);
    ROCKS_ASSERT(sourceInfo != nullptr);
    auto source = registry_->FindChild(access, sourceInfo->package, StringView());
    if (!source) {
        return abandonWith(source.Error());
    }

    // 빈 대표 에셋을 먼저 공개한다. 생성기는 편집기가 에셋을 고치는 것과 같은 방법으로 채운다.
    if (Find(id) == nullptr) {
        if (auto created = CreateDerivedShell(id, type, mount); !created) {
            return abandonWith(created.Error());
        }
    }

    const ObjectHandle package = Find(id)->package;
    auto asset = registry_->FindChild(access, package, StringView());
    if (!asset) {
        return abandonWith(asset.Error());
    }

    // 생성기 안의 만들기·저장은 거부한다(다른 만들기의 초기화 안에서 불렸을 수 있어 되돌려 놓는다).
    // Build가 다른 패키지를 열면 테이블이 옮겨지므로 정보는 id로 다시 찾는다. 채우는 동안 같은 id를
    // 여는 쪽은 만들고 있는 패키지를 받는다.
    const bool creating = creating_;
    creating_ = true;
    open_[LowerBound(id)].unfilled = false;
    auto built = generator->Build(
        DerivedAssetBuildContext{allocator, *this, source.Value(), asset.Value(), recipe.View()});
    creating_ = creating;
    if (!built) {
        open_[LowerBound(id)].unfilled = true;
        return abandonWith(built.Error());
    }

    return Out::Success(package);
}

} // namespace rocks
