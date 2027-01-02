#include <MeshTools/StaticMeshScreenSizesBuild.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshBakeDisplacement.h>
#include <MeshTools/StaticMeshBakeInput.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshBoundsBuild.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <MeshTools/StaticMeshScreenSizes.h>
#include <Object/ObjectRegistry.h>
#include <TargetProfiles/TargetProfile.h>

#include "MeshCookCommon.h"
#include "MeshDisplacementInput.h"
#include "StaticMeshCookReference.h"
#include "StaticMeshLodInputs.h"

// 쿠킹하지 않고 구하는 LOD 화면 크기(Docs/Design/MeshAnimationAssets 5.5.2절 8).
namespace rocks {

namespace StaticMeshScreenSizesBuild_cpp {

namespace {

Result<void> Fail(const CookContext& context, AssetId mesh, AssetDiagnosticCode code,
                  ErrorCode error) noexcept {
    return mesh_cook::ReferencedAssetFail(context, mesh, code, error);
}

// 메시에서 읽은 것이다.
struct MeshSizes {
    explicit MeshSizes(Allocator& allocator) noexcept : inputs(allocator), build(allocator) {
    }

    Array<mesh_cook::LodInput> inputs;
    // 줄이는 LOD의 오차에서 구해야 하는지다.
    bool needsBuild = false;
    bool isAutomatic = false;
    bool isDisplaced = false;
    StaticMeshBakeInput build;
};

// 메시의 것은 메시 패키지에서, 높이 그림은 텍스처 패키지에서 읽는 원본이다.
class MeshBulks final : public PackageBulkSource {
public:
    MeshBulks(CookContext& context, Span<const StaticMeshBakeBulk> heights) noexcept
        : context_(context), heights_(heights) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        for (const StaticMeshBakeBulk& height : heights_) {
            if (height.ref == ref) {
                PackageBulkSource* bulk = context_.dependencies->BulkSource(height.package);
                return bulk != nullptr ? bulk->ReadBulk(ref)
                                       : Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
            }
        }

        return context_.bulkSource->ReadBulk(ref);
    }

private:
    CookContext& context_;
    Span<const StaticMeshBakeBulk> heights_;
};

// 메시를 빌려 fn을 부른다.
template <typename Fn>
Result<void> WithMesh(const CookContext& context, AssetId id, ObjectHandle asset,
                      Fn&& fn) noexcept {
    auto borrowed = context.registry->Resolve<StaticMesh>(context.access, asset);
    auto value = borrowed ? borrowed.Value().Get() : Result<StaticMesh*>::Failure(borrowed.Error());
    if (!value) {
        return Fail(context, id,
                    value.Error() == ErrorCode::TypeMismatch ? AssetDiagnosticCode::TypeMismatch
                                                             : AssetDiagnosticCode::None,
                    value.Error());
    }

    auto done = fn(static_cast<const StaticMesh&>(*value.Value()));
    if (!done) {
        return Fail(context, id,
                    done.Error() == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None
                                                           : AssetDiagnosticCode::InvalidSource,
                    done.Error());
    }

    return done;
}

// 쿠킹과 같은 LOD 입력을 고른다.
Result<void> ReadInputs(const CookContext& context, NamePool& names, const StaticMesh& mesh,
                        MeshSizes& out) noexcept {
    auto adjustment = FindStaticMeshLodAdjustment(*context.profile, names, mesh);
    if (!adjustment) {
        return Result<void>::Failure(adjustment.Error());
    }

    auto found = names.TryFind(context.profile->id.View());
    if (auto selected = mesh_cook::SelectLodInputs(mesh, found ? found.Value() : Name{},
                                                   adjustment.Value(), out.inputs, nullptr);
        !selected) {
        return selected;
    }

    // 원본 LOD가 없는 메시는 LOD 없이 쿠킹하지만, 있는데 쓸 것이 없으면 쿠킹이 실패한다.
    if (out.inputs.IsEmpty() && !mesh.sourceLods.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.isAutomatic = mesh.autoComputeLodScreenSize;
    out.isDisplaced = mesh.assembly.IsEmpty() && mesh_cook::MayDisplace(mesh);
    // LOD 0의 크기는 오차와 상관없다.
    for (usize lod = 1; out.isAutomatic && lod < out.inputs.Size(); ++lod) {
        out.needsBuild |= out.inputs[lod].reduces;
    }

    return Result<void>::Success();
}

// LOD를 모두 빌드해 줄인 오차를 얻는다.
Result<void> BuildErrors(CookContext& context, NamePool& names, AssetId id, ObjectHandle asset,
                         MeshSizes& sizes, Span<StaticMeshLodScreenError> errors) noexcept {
    Allocator& allocator = *context.allocator;
    StaticMeshBakeDisplacement displacement(allocator);
    Array<StaticMeshBakeBulk> heights(allocator);
    if (sizes.isDisplaced) {
        Array<AssetId> textures(allocator);
        if (auto read = ReadStaticMeshBakeDisplacement(context, asset, displacement, textures);
            !read) {
            return read;
        }

        if (auto listed = displacement.ListBulks(heights); !listed) {
            return Fail(context, id, AssetDiagnosticCode::None, listed.Error());
        }
    }

    auto read = WithMesh(context, id, asset, [&](const StaticMesh& mesh) noexcept {
        auto adjustment = FindStaticMeshLodAdjustment(*context.profile, names, mesh);
        return adjustment ? ReadStaticMeshBakeInput(mesh, names, adjustment.Value(), sizes.build,
                                                    &displacement)
                          : Result<void>::Failure(adjustment.Error());
    });
    if (!read) {
        return read;
    }

    MeshBulks bulks(context, heights.View());
    MeshDiagnostic failure;
    StaticMeshBakeBuildOptions options;
    options.scheduler = context.scheduler;
    options.scratch = context.scratch;
    options.failure = &failure;
    Array<StaticMeshBuildResult> lods(allocator);
    if (auto built = BuildStaticMeshBakeLods(sizes.build, bulks, names, lods, options); !built) {
        return Fail(context, id, failure.code, built.Error());
    }

    for (usize lod = 0; lod < lods.Size(); ++lod) {
        errors[lod].maxDeviation = lods[lod].maxDeviation;
        errors[lod].pixelError = sizes.inputs[lod].reduction.pixelError;
    }

    return Result<void>::Success();
}

// context는 메시 패키지를 가리킨다(package와 bulkSource가 메시 것).
Result<void> Build(CookContext& context, AssetId id, Array<float>& out) noexcept {
    NamePool* names = context.registry->Names();
    if (names == nullptr || context.profile == nullptr) {
        return Fail(context, id, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    auto asset = context.registry->FindChild(context.access, context.package, "");
    if (!asset) {
        return Fail(context, id, AssetDiagnosticCode::None, asset.Error());
    }

    MeshSizes sizes(*context.allocator);
    auto read = WithMesh(context, id, asset.Value(), [&](const StaticMesh& mesh) noexcept {
        return ReadInputs(context, *names, mesh, sizes);
    });
    if (!read) {
        return read;
    }

    const usize count = sizes.inputs.Size();
    if (count > StaticMeshMaxLods) {
        return Fail(context, id, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument);
    }

    StaticMeshLodScreenError errors[StaticMeshMaxLods] = {};
    double radius = 0.0;
    if (sizes.needsBuild) {
        if (auto built = BuildErrors(context, *names, id, asset.Value(), sizes,
                                     Span<StaticMeshLodScreenError>(errors, count));
            !built) {
            return built;
        }

        auto bounds = BuildStaticMeshBounds(context, id);
        if (!bounds) {
            return Result<void>::Failure(bounds.Error());
        }

        radius = bounds.Value().sphereRadius;
    }

    if (auto sized = out.TryResize(count); !sized) {
        return Fail(context, id, AssetDiagnosticCode::None, sized.Error());
    }

    if (sizes.isAutomatic) {
        StaticMeshAutoScreenSizes(Span<const StaticMeshLodScreenError>(errors, count), radius,
                                  Span<float>(out.Data(), count));
        return Result<void>::Success();
    }

    for (usize lod = 0; lod < count; ++lod) {
        out[lod] = sizes.inputs[lod].screenSize;
    }

    return Result<void>::Success();
}

} // namespace

} // namespace StaticMeshScreenSizesBuild_cpp

Result<void> BuildStaticMeshScreenSizes(CookContext& context, AssetId mesh,
                                        Array<float>& out) noexcept {
    using namespace StaticMeshScreenSizesBuild_cpp;
    if (context.dependencies == nullptr) {
        return Fail(context, mesh, AssetDiagnosticCode::MissingDependency,
                    ErrorCode::InvalidArgument);
    }

    ObjectAccessScope scope(context.access);
    AssetDiagnostic opening;
    auto package = context.dependencies->Open(mesh, &opening);
    if (!package) {
        return Fail(context, mesh, AssetDiagnosticCode::MissingDependency, package.Error());
    }

    PackageBulkSource* bulk = context.dependencies->BulkSource(mesh);
    if (bulk == nullptr) {
        return Fail(context, mesh, AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound);
    }

    CookContext meshContext = context;
    meshContext.package = package.Value();
    meshContext.bulkSource = bulk;
    auto built = Build(meshContext, mesh, out);
    if (!built && context.failure != nullptr && context.failure->related.IsNull()) {
        context.failure->related = mesh;
    }

    return built;
}

} // namespace rocks
