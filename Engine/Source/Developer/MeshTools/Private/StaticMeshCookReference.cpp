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
#include "StaticMeshCookAssembly.h"
#include "StaticMeshCookPolyte.h"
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

// 대상이 조립 메시면 부품과 붙임을 읽는다. 변위는 그 바탕의 것이다. 오류의 진단은
// context.failure에 있다.
Result<void> CollectTargetAssembly(CookContext& context, NamePool& names, Name profileName,
                                   ObjectHandle mesh, VirtualGeometrySettings& settings,
                                   Array<MeshDisplacementSource>& displacement,
                                   MeshAssemblyInput& assembly) noexcept {
    {
        auto borrowed = context.registry->Resolve<StaticMesh>(context.access, mesh);
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        settings = value.Value()->virtualGeometry;
    }

    if (auto collected = CollectMeshAssembly(context, names, profileName, mesh, assembly);
        !collected) {
        return collected;
    }

    return CollectMeshDisplacement(context, mesh, settings, displacement);
}

// 대상의 키에 조립 메시의 입력을 더한다.
Result<void> AddAssemblyKey(CookContext& context, NamePool& names, Name profileName,
                            ReferencedMeshInput& out) noexcept {
    VirtualGeometrySettings settings;
    Array<MeshDisplacementSource> displacement(*context.allocator);
    MeshAssemblyInput assembly(*context.allocator);
    if (auto collected = CollectTargetAssembly(context, names, profileName, out.mesh, settings,
                                               displacement, assembly);
        !collected) {
        return collected;
    }

    NuggetKeyWriter writer;
    writer.WriteDigest(out.key);
    WriteStaticMeshShapeKey(writer, settings, displacement.View(), assembly);
    auto key = writer.Finish();
    if (!key) {
        return ReferencedAssetFail(context, out.asset, AssetDiagnosticCode::None, key.Error());
    }

    out.key = key.Value();
    return Result<void>::Success();
}

// 바탕의 빌드 결과를 부품까지 펼친 메시로 바꾼다.
Result<void> ExpandTarget(CookContext& context, NamePool& names, const ReferencedMeshInput& target,
                          StaticMeshBuildResult& mesh) noexcept {
    VirtualGeometrySettings settings;
    Array<MeshDisplacementSource> displacement(*context.allocator);
    MeshAssemblyInput assembly(*context.allocator);
    if (auto collected = CollectTargetAssembly(context, names, target.profileName, target.mesh,
                                               settings, displacement, assembly);
        !collected || assembly.IsEmpty()) {
        return collected;
    }

    MeshPolyteBuild polyte(*context.allocator);
    StaticMeshBuildResult expanded(*context.allocator);
    if (auto built = BuildStaticMeshAssembly(context, names, mesh, settings, displacement.View(),
                                             assembly, polyte, expanded);
        !built) {
        return built;
    }

    mesh = Move(expanded);
    return Result<void>::Success();
}

// 대상을 푼다. 조립 메시의 키만 빠져 있다(out.assembly).
Result<void> ReadTarget(CookContext& context, NamePool& names, Name profileName, ObjectHandle self,
                        ObjectHandle other, ReferencedMeshLod lod,
                        ReferencedMeshInput& out) noexcept {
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

    if (lod == ReferencedMeshLod::Part && !inputs.IsEmpty() && inputs[0].empty) {
        return Result<void>::Success();
    }

    if (inputs.IsEmpty()) {
        return ReferencedAssetFail(context, target, AssetDiagnosticCode::InvalidSource,
                                   ErrorCode::InvalidArgument);
    }

    const uint32 selected =
        lod == ReferencedMeshLod::Collision
            ? StaticMeshCollisionLod(MapLod(inputs.View(), mesh.lodForCollision), inputs.Size())
            : 0;
    ChooseChain(inputs.View(), selected, own, out);
    NuggetKeyWriter writer;
    writer.WriteGuid(target.value);
    for (const LodInput& input : Span<const LodInput>(out.chain, out.chainCount)) {
        writer.WriteBool(input.baked);
        if (auto written = input.empty ? Result<void>::Success()
                                       : WriteSourceKey(writer, names, InputData(mesh, input));
            !written) {
            return ReferencedAssetFail(context, target, AssetDiagnosticCode::None, written.Error());
        }

        if (auto written = WriteBuildSettingsKey(*context.registry, context.access,
                                                 *context.allocator, writer, input.build);
            !written) {
            return ReferencedAssetFail(context, target, AssetDiagnosticCode::None, written.Error());
        }

        WriteSectionKey(writer, mesh.sectionInfo.View(), input.sectionLod,
                        InputGroupCount(mesh, input));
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
    out.profileName = profileName;
    out.assembly = (lod == ReferencedMeshLod::Collision || lod == ReferencedMeshLod::First) &&
                   !mesh.assembly.IsEmpty() && out.chain[0].sourceLod == inputs[0].sourceLod;
    return Result<void>::Success();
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
    if (auto read = static_mesh_cook_reference::ReadTarget(context, names, profileName, self, other,
                                                           lod, out);
        !read || !out.assembly) {
        return read;
    }

    return static_mesh_cook_reference::AddAssemblyKey(context, names, profileName, out);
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
        if (auto loaded = chain[0].empty ? Result<void>::Success()
                                         : source.Load(InputData(mesh, chain[0]), *target.bulk,
                                                       names, &failure);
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
                                             InputGroupCount(mesh, input), build, pack);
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
        if (index == 0 && target.assembly) {
            if (auto expanded =
                    static_mesh_cook_reference::ExpandTarget(context, names, target, built);
                !expanded) {
                return expanded;
            }
        }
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
