#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/StaticMeshBakeInput.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshLodAdjustment.h>

#include "MeshBuildInternal.h"
#include "MeshDisplacementInput.h"
#include "RoundTexCoordsToHalf.h"
#include "StaticMeshBakeInputData.h"
#include "StaticMeshCookPolyte.h"
#include "StaticMeshLodBuild.h"

// 정적 메시 굽기 LOD 빌드(Docs/Design/Ignis 14.8.4절).
namespace rocks {

namespace {

namespace static_mesh_bake_lods {

// 민 LOD 0이다.
struct PushedLod {
    explicit PushedLod(Allocator& allocator) noexcept : finest(allocator), polyte(allocator) {
    }

    // 밀었는지다. 거짓이면 밀기 전 모양을 쓴다.
    bool IsPushed() const noexcept {
        return polyte.displaced && polyte.issue == mesh_cook::PolyteCookIssue::None;
    }

    // 계층의 잎을 펼친 메시다.
    StaticMeshBuildResult finest;
    // 대체 메시를 뒤 LOD가 줄인다.
    mesh_cook::MeshPolyteBuild polyte;
};

// 밀기 전의 LOD 0을 쿠킹처럼 민다. 상자는 밀기 전과 민 뒤를 모두 담는다.
Result<void> PushLod(const mesh_cook::StaticMeshBakeDisplacementData& displacement,
                     PackageBulkSource& bulk, const StaticMeshBakeBuildOptions& options,
                     StaticMeshBuildResult& lod, PushedLod& out) noexcept {
    AssetDiagnostic failure;
    CookContext context;
    context.allocator = &lod.positions.GetAllocator();
    context.bulkSource = &bulk;
    context.scheduler = options.scheduler;
    context.scratch = options.scratch;
    context.failure = &failure;
    if (auto built =
            mesh_cook::BuildStaticMeshShape(context, lod, displacement.settings,
                                            displacement.sources.View(), out.polyte, &out.finest);
        !built) {
        if (options.failure != nullptr) {
            *options.failure = MeshDiagnostic{};
            options.failure->code = failure.code;
            options.failure->error = built.Error();
        }

        return built;
    }

    if (out.IsPushed()) {
        out.finest.bounds = mesh_build::MergeBounds(lod.bounds, out.polyte.displacedBounds);
        out.finest.warnings = Move(lod.warnings);
        lod = Move(out.finest);
    }

    return Result<void>::Success();
}

// 원본 읽기만 다른 겹지정들의 몸이다. bulk는 MeshSource::Load가 받는 원본(Package 또는
// PackageBulkSource)이다. heights는 높이 그림의 원본이고, 밀지 않는 입력이면 보지 않는다.
template <class Bulk>
Result<void> Build(const mesh_cook::StaticMeshBakeInputData& data, Bulk& bulk,
                   PackageBulkSource* heights, NamePool& names, Array<StaticMeshBuildResult>& out,
                   const StaticMeshBakeBuildOptions& options) noexcept {
    Allocator& allocator = out.GetAllocator();
    Array<StringView> slots(allocator);
    for (const String& name : data.slotNames) {
        if (auto pushed = slots.TryPushBack(name.View()); !pushed) {
            return pushed;
        }
    }

    Array<StaticMeshBuildResult> results(allocator);
    if (auto reserved = results.TryReserve(data.lods.Size()); !reserved) {
        return reserved;
    }

    const bool isThreaded = options.scheduler != nullptr && options.scratch != nullptr;
    PushedLod first(allocator);
    for (usize index = 0; index < data.lods.Size(); ++index) {
        const mesh_cook::StaticMeshBakeLodInput& lod = data.lods[index];
        const auto fail = [&](Result<void> result) noexcept {
            if (options.failedLod != nullptr) {
                *options.failedLod = static_cast<uint32>(index);
            }

            return result;
        };

        MeshSource source(allocator);
        const uint32 reduceFrom = lod.input.reduceFrom;
        const bool reducesBase = reduceFrom != MeshNoIndex;
        // 앞 LOD를 줄이는 LOD는 원본을 읽지 않는다.
        if (!reducesBase && !lod.input.empty) {
            if (auto loaded = source.Load(lod.source, bulk, names, options.failure); !loaded) {
                return fail(Move(loaded));
            }
        }

        mesh_cook::LodBuildArgs buildArgs;
        buildArgs.input = &lod.input;
        buildArgs.source = &source;
        if (reducesBase) {
            buildArgs.base =
                reduceFrom == 0 && first.IsPushed() ? &first.polyte.fallback : &results[reduceFrom];
        }

        buildArgs.slotNames = slots.View();
        buildArgs.sectionInfo = lod.sections.View();
        buildArgs.scratch = isThreaded ? options.scratch : &allocator;
        buildArgs.scheduler = isThreaded ? options.scheduler : nullptr;
        StaticMeshBuildResult built(allocator);
        if (auto done = mesh_cook::BuildLodInput(buildArgs, built, options.failure); !done) {
            return fail(Move(done));
        }

        if (index == 0 && !data.displacement.sources.IsEmpty()) {
            if (auto pushed = PushLod(data.displacement, *heights, options, built, first);
                !pushed) {
                return fail(Move(pushed));
            }
        }

        (void)results.TryPushBack(Move(built));
    }

    // 뒤 LOD는 반올림하지 않은 결과를 줄여야 쿠킹과 같다. 그래서 다 만든 뒤에 반올림한다. 민 LOD
    // 0은 UV를 half보다 자세히 적는 Polyte의 것이고, 촘촘해서 반올림하면 넓이가 없는 삼각형이
    // 생긴다.
    for (usize index = first.IsPushed() ? 1 : 0; index < data.lods.Size(); ++index) {
        if (!data.lods[index].input.build.useFullPrecisionUVs) {
            mesh_cook::RoundTexCoordsToHalf(results[index]);
        }
    }

    if (options.reductionBase != nullptr && first.IsPushed()) {
        for (const mesh_cook::StaticMeshBakeLodInput& lod : data.lods) {
            if (lod.input.reduceFrom == 0) {
                *options.reductionBase = Move(first.polyte.fallback);
                break;
            }
        }
    }

    out = Move(results);
    return Result<void>::Success();
}

// 메시에서 읽어 바로 빌드한다.
template <class Bulk>
Result<void> ReadAndBuild(const StaticMesh& mesh, Bulk& bulk, NamePool& names,
                          const StaticMeshLodAdjustment& adjustment,
                          Array<StaticMeshBuildResult>& out, MeshDiagnostic* failure,
                          uint32* failedLod) noexcept {
    // 높이 텍스처는 메시를 놓고 따로 읽어야 한다. 밀기 전 모양을 대신 주지 않는다.
    if (mesh.assembly.IsEmpty() && mesh_cook::MayDisplace(mesh)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    StaticMeshBakeInput input(out.GetAllocator());
    if (auto read = ReadStaticMeshBakeInput(mesh, names, adjustment, input); !read) {
        return read;
    }

    StaticMeshBakeBuildOptions options;
    options.failure = failure;
    options.failedLod = failedLod;
    return Build(*input.Data(), bulk, nullptr, names, out, options);
}

} // namespace static_mesh_bake_lods

} // namespace

Result<void> BuildStaticMeshBakeLods(const StaticMesh& mesh, const Package& package,
                                     NamePool& names, const StaticMeshLodAdjustment& adjustment,
                                     Array<StaticMeshBuildResult>& out, MeshDiagnostic* failure,
                                     uint32* failedLod) noexcept {
    return static_mesh_bake_lods::ReadAndBuild(mesh, package, names, adjustment, out, failure,
                                               failedLod);
}

Result<void> BuildStaticMeshBakeLods(const StaticMesh& mesh, PackageBulkSource& bulk,
                                     NamePool& names, const StaticMeshLodAdjustment& adjustment,
                                     Array<StaticMeshBuildResult>& out, MeshDiagnostic* failure,
                                     uint32* failedLod) noexcept {
    return static_mesh_bake_lods::ReadAndBuild(mesh, bulk, names, adjustment, out, failure,
                                               failedLod);
}

Result<void> BuildStaticMeshBakeLods(const StaticMeshBakeInput& input, PackageBulkSource& bulk,
                                     NamePool& names, Array<StaticMeshBuildResult>& out,
                                     const StaticMeshBakeBuildOptions& options) noexcept {
    if (input.Data() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return static_mesh_bake_lods::Build(*input.Data(), bulk, &bulk, names, out, options);
}

} // namespace rocks
