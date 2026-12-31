// 대상 메시 쿠킹 입력이다(StaticMeshCookReference.h).
#include "StaticMeshCookReference.h"

#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <MeshTools/StaticMeshVertexOrder.h>
#include <Object/ObjectRegistry.h>

#include "MeshBuildSettingsKey.h"
#include "MeshCookCommon.h"
#include "StaticMeshLodBuild.h"

namespace rocks::mesh_cook {

namespace {

namespace static_mesh_cook_reference {

// 고른 입력과 그것이 차례로 줄이는 기준을 기준이 앞에 오게 chain에 담는다.
void ChooseChain(Span<const LodInput> inputs, uint32 selected, bool lightmapUvs,
                 ReferencedMeshInput& out) noexcept {
    out.chainCount = 1;
    for (uint32 at = selected; inputs[at].reduceFrom != MeshNoIndex; at = inputs[at].reduceFrom) {
        ++out.chainCount;
    }

    uint32 at = selected;
    for (uint32 place = out.chainCount; place-- > 0;) {
        LodInput& input = out.chain[place];
        input = inputs[at];
        // 기하만 쓰는 빌드에는 라이트맵 UV가 필요 없다(그 경고가 이 메시 쿠킹에 섞이지 않게 —
        // Docs/Design/Ignis 14.7.2절).
        input.build.generateLightmapUVs = lightmapUvs && input.build.generateLightmapUVs;
        at = input.reduceFrom;
        input.reduceFrom = place == 0 ? MeshNoIndex : place - 1;
    }
}

} // namespace static_mesh_cook_reference

} // namespace

Result<void> ReferencedAssetFail(const CookContext& context, AssetId target,
                                 AssetDiagnosticCode code, ErrorCode error,
                                 uint64 detail) noexcept {
    auto failed = CookFail(context, code, error, detail);
    if (context.failure != nullptr) {
        context.failure->related = target;
    }

    return failed;
}

Result<ReferencedAsset> OpenReferencedAsset(CookContext& context, ObjectHandle other) noexcept {
    using AssetResult = Result<ReferencedAsset>;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto id = OutermostPackageId(registry, access, other);
    if (!id || id.Value().IsNull()) {
        const ErrorCode error = id ? ErrorCode::InvalidArgument : id.Error();
        (void)CookFail(context, AssetDiagnosticCode::MissingDependency, error);
        return AssetResult::Failure(error);
    }

    ReferencedAsset out;
    out.asset = id.Value();
    const auto fail = [&](ErrorCode error) noexcept {
        (void)ReferencedAssetFail(context, out.asset, AssetDiagnosticCode::MissingDependency,
                                  error);
        return AssetResult::Failure(error);
    };
    auto outermost = registry.GetOutermost(access, other);
    if (!outermost) {
        return fail(outermost.Error());
    }

    if (outermost.Value() == context.package) {
        out.bulk = context.bulkSource;
    } else if (context.dependencies == nullptr) {
        return fail(ErrorCode::InvalidArgument);
    } else {
        out.bulk = context.dependencies->BulkSource(out.asset);
        if (out.bulk == nullptr) {
            AssetDiagnostic failure;
            if (auto opened = context.dependencies->Open(out.asset, &failure); !opened) {
                return fail(opened.Error());
            }

            out.bulk = context.dependencies->BulkSource(out.asset);
        }
    }

    return out.bulk != nullptr ? AssetResult::Success(out) : fail(ErrorCode::NotFound);
}

Result<void> ResolveReferencedMesh(CookContext& context, NamePool& names, Name profileName,
                                   ObjectHandle self, ObjectHandle other, ReferencedMeshLod lod,
                                   ReferencedMeshInput& out) noexcept {
    out = ReferencedMeshInput{};
    const bool own = lod == ReferencedMeshLod::Own;
    if (other.IsNull() || (other == self && !own)) {
        return Result<void>::Success();
    }

    auto opened = OpenReferencedAsset(context, other);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    const AssetId target = opened.Value().asset;
    auto type = registry.AcquireType(access, other);
    if (!type || type.Value().Id() != TypeIdOf<StaticMesh>()) {
        return ReferencedAssetFail(context, target, AssetDiagnosticCode::MissingDependency,
                                   type ? ErrorCode::TypeMismatch : type.Error());
    }

    auto borrowed = registry.Resolve<StaticMesh>(access, other);
    if (!borrowed) {
        return ReferencedAssetFail(context, target, AssetDiagnosticCode::MissingDependency,
                                   borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return ReferencedAssetFail(context, target, AssetDiagnosticCode::None, value.Error());
    }

    const StaticMesh& mesh = *value.Value();
    Array<LodInput> inputs(*context.allocator);
    if (mesh.sourceLods.Size() > StaticMeshMaxLods) {
        return ReferencedAssetFail(context, target, AssetDiagnosticCode::InvalidSetting,
                                   ErrorCode::InvalidArgument, mesh.sourceLods.Size());
    }

    auto adjustment = FindStaticMeshLodAdjustment(*context.profile, names, mesh);
    if (!adjustment) {
        return ReferencedAssetFail(context, target, AssetDiagnosticCode::None, adjustment.Error());
    }

    if (auto chosen = SelectLodInputs(mesh, profileName, adjustment.Value(), inputs, nullptr);
        !chosen) {
        return ReferencedAssetFail(context, target, AssetDiagnosticCode::None, chosen.Error());
    }

    if (inputs.IsEmpty()) {
        return ReferencedAssetFail(context, target, AssetDiagnosticCode::InvalidSource,
                                   ErrorCode::InvalidArgument);
    }

    const uint32 selected =
        lod == ReferencedMeshLod::Collision
            ? StaticMeshCollisionLod(MapLod(inputs.View(), mesh.lodForCollision), inputs.Size())
            : 0;
    static_mesh_cook_reference::ChooseChain(inputs.View(), selected, own, out);
    NuggetKeyWriter writer;
    writer.WriteGuid(target.value);
    for (const LodInput& input : Span<const LodInput>(out.chain, out.chainCount)) {
        writer.WriteBool(input.baked);
        const MeshSourceData& data = InputData(mesh, input);
        if (auto written = WriteSourceKey(writer, names, data); !written) {
            return ReferencedAssetFail(context, target, AssetDiagnosticCode::None, written.Error());
        }

        if (auto written = WriteBuildSettingsKey(*context.registry, context.access,
                                                 *context.allocator, writer, input.build);
            !written) {
            return ReferencedAssetFail(context, target, AssetDiagnosticCode::None, written.Error());
        }

        WriteSectionKey(writer, mesh.sectionInfo.View(), input.sectionLod, data.polygonGroupCount);
        WriteReductionKey(writer, input);
    }

    writer.WriteI64(lod == ReferencedMeshLod::Collision ? mesh.lodForCollision : 0);
    auto key = writer.Finish();
    if (!key) {
        return ReferencedAssetFail(context, target, AssetDiagnosticCode::None, key.Error());
    }

    out.mesh = other;
    out.asset = target;
    out.bulk = opened.Value().bulk;
    out.key = key.Value();
    return Result<void>::Success();
}

Result<void> BuildReferencedLod(CookContext& context, NamePool& names,
                                const ReferencedMeshInput& target, StaticMeshBuildResult& out,
                                Array<MeshSectionInfo>& pack) noexcept {
    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    const Span<const LodInput> chain(target.chain, target.chainCount);
    MeshSource source(allocator);
    Array<Array<MeshBuildSectionInfo>> builds(allocator);
    Array<NameLease> leases(allocator);
    Array<StringView> slots(allocator);
    {
        auto borrowed = registry.Resolve<StaticMesh>(access, target.mesh);
        if (!borrowed) {
            return ReferencedAssetFail(context, target.asset,
                                       AssetDiagnosticCode::MissingDependency, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return ReferencedAssetFail(context, target.asset, AssetDiagnosticCode::None,
                                       value.Error());
        }

        const StaticMesh& mesh = *value.Value();
        // chain의 첫 입력만 원본을 빌드한다. 나머지는 바로 앞 결과를 줄인다.
        MeshDiagnostic failure;
        if (auto loaded = source.Load(InputData(mesh, chain[0]), *target.bulk, names, &failure);
            !loaded) {
            return ReferencedAssetFail(context, target.asset, AssetDiagnosticCode::InvalidSource,
                                       loaded.Error(), chain[0].sourceLod);
        }

        if (auto acquired = AcquireSlotNames(names, mesh.materialSlots, leases, slots); !acquired) {
            return CookFail(context, AssetDiagnosticCode::None, acquired.Error());
        }

        for (const LodInput& input : chain) {
            Array<MeshBuildSectionInfo> build(allocator);
            // 마지막 LOD의 것만 남는다.
            pack.Clear();
            if (auto chosen = ChooseSections(mesh.sectionInfo.View(), input.sectionLod,
                                             InputData(mesh, input).polygonGroupCount, build, pack);
                !chosen) {
                return CookFail(context, AssetDiagnosticCode::None, chosen.Error());
            }

            if (auto pushed = builds.TryPushBack(Move(build)); !pushed) {
                return CookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    StaticMeshBuildResult built(allocator);
    for (usize index = 0; index < chain.Size(); ++index) {
        LodBuildArgs args;
        args.input = &chain[index];
        args.source = &source;
        args.base = &built;
        args.slotNames = slots.View();
        args.sectionInfo = builds[index].View();
        args.scratch = &allocator;
        if (context.scheduler != nullptr && context.scratch != nullptr) {
            args.scheduler = context.scheduler;
            args.scratch = context.scratch;
        }

        StaticMeshBuildResult next(allocator);
        MeshDiagnostic failure;
        if (auto done = BuildLodInput(args, next, &failure); !done) {
            return ReferencedAssetFail(context, target.asset, failure.code, done.Error(),
                                       chain[index].sourceLod);
        }

        built = Move(next);
    }

    out = Move(built);
    return Result<void>::Success();
}

Result<void> BuildReferencedMesh(CookContext& context, NamePool& names,
                                 const ReferencedMeshInput& target, MeshColorFormat color,
                                 StaticMeshRenderLod& lod, Array<uint8>& bytes,
                                 MeshBuildBounds& bounds) noexcept {
    Allocator& allocator = *context.allocator;
    StaticMeshBuildResult built(allocator);
    Array<MeshSectionInfo> pack(allocator);
    if (auto done = BuildReferencedLod(context, names, target, built, pack); !done) {
        return done;
    }

    // 대상 메시를 쿠킹한 LOD와 삼각형·정점 순서가 같다.
    if (auto ordered = OptimizeStaticMeshOrder(built, allocator); !ordered) {
        return CookFail(context, AssetDiagnosticCode::None, ordered.Error());
    }

    const LodInput& last = target.chain[target.chainCount - 1];
    if (auto made = PackStaticMeshLod(built, last.build, pack.View(), color, bytes, lod); !made) {
        return CookFail(context, AssetDiagnosticCode::None, made.Error());
    }

    bounds = built.bounds;
    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
