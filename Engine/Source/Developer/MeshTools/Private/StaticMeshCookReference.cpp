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

#include "MeshBuildInternal.h"
#include "MeshBuildSettingsKey.h"
#include "MeshCookCommon.h"
#include "MeshSourceCopy.h"
#include "ReferencedMeshBuild.h"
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

// 대상 때문에 실패했는데 원인 에셋이 없으면 대상을 적는다.
Result<void> NameTarget(const CookContext& context, const ReferencedMeshInput& target,
                        Result<void> result) noexcept {
    if (!result && context.failure != nullptr && context.failure->related.IsNull()) {
        context.failure->related = target.asset;
    }

    return result;
}

// 대상의 모양을 정하는 입력을 읽는다. 오류의 진단은 context.failure에 있다.
Result<void> CollectShape(CookContext& context, NamePool& names, Name profileName,
                          const ReferencedMeshInput& target) noexcept {
    ReferencedMeshBuild& build = *target.build;
    if (target.assembly) {
        if (auto collected =
                CollectMeshAssembly(context, names, profileName, target.mesh, build.assembly);
            !collected) {
            return collected;
        }
    }

    if (!build.settings.enabled) {
        return Result<void>::Success();
    }

    // 높이 그림의 경고는 대상을 쿠킹할 때 나온다.
    CookContext quiet = context;
    quiet.warnings = nullptr;
    return CollectMeshDisplacement(quiet, target.mesh, build.settings, build.displacement);
}

// 대상의 모양을 정하는 입력을 읽고 키에 더한다.
Result<void> AddShape(CookContext& context, NamePool& names, Name profileName,
                      ReferencedMeshInput& out) noexcept {
    if (auto collected = CollectShape(context, names, profileName, out); !collected) {
        return NameTarget(context, out, Move(collected));
    }

    const ReferencedMeshBuild& build = *out.build;
    NuggetKeyWriter writer;
    writer.WriteDigest(out.key);
    WriteStaticMeshShapeKey(writer, build.settings, build.displacement.View(), build.assembly);
    auto key = writer.Finish();
    if (!key) {
        return ReferencedAssetFail(context, out.asset, AssetDiagnosticCode::None, key.Error());
    }

    out.key = key.Value();
    return Result<void>::Success();
}

// 바탕의 빌드 결과를 쿠킹한 LOD 0의 모양(부품까지 펼친 메시, 민 대체 메시)으로 바꾼다.
Result<void> ShapeTarget(CookContext& context, NamePool& names, const ReferencedMeshInput& target,
                         StaticMeshBuildResult& mesh) noexcept {
    const ReferencedMeshBuild& build = *target.build;
    if (!build.assembly.IsEmpty()) {
        StaticMeshBuildResult expanded(*context.allocator);
        if (auto built =
                ExpandStaticMeshAssembly(context, names, mesh, build.settings,
                                         build.displacement.View(), build.assembly, expanded);
            !built) {
            return built;
        }

        mesh = Move(expanded);
        return Result<void>::Success();
    }

    if (build.displacement.IsEmpty()) {
        return Result<void>::Success();
    }

    MeshPolyteBuild polyte(*context.allocator);
    if (auto built =
            BuildStaticMeshShape(context, mesh, build.settings, build.displacement.View(), polyte);
        !built) {
        return built;
    }

    // 계층을 만들지 못한 메시는 밀기 전 모양으로 쿠킹한다. 그 경고도 대상을 쿠킹할 때 나온다.
    if (polyte.issue != PolyteCookIssue::None || !polyte.displaced) {
        return Result<void>::Success();
    }

    const MeshBuildBounds bounds =
        target.wantsCookedBounds ? mesh_build::MergeBounds(mesh.bounds, polyte.displacedBounds)
                                 : mesh.bounds;
    if (target.displaced && polyte.hasFallback) {
        mesh = Move(polyte.fallback);
    }

    if (target.wantsCookedBounds) {
        mesh.bounds = bounds;
    }

    return Result<void>::Success();
}

// 높이 그림으로 밀 수 있는 메시인지다. CollectMeshDisplacement가 높이 그림을 주는 조건과 같다.
bool MayDisplace(const StaticMesh& mesh) noexcept {
    if (!mesh.virtualGeometry.enabled || !(mesh.virtualGeometry.trimRelativeError > 0.0f)) {
        return false;
    }

    for (usize slot = 0; slot < mesh.displacementMaps.Size(); ++slot) {
        const MeshDisplacementMap& map = mesh.displacementMaps[slot];
        if (!map.texture.Handle().IsNull() && map.magnitude != 0.0f) {
            return true;
        }
    }

    return false;
}

// 만든 메시의 모양을 정하는 값만의 키다. 섹션의 그림자와 충돌은 모양을 바꾸지 않는다.
Result<ContentHash> ModelKey(CookContext& context, NamePool& names, const LodInput& input,
                             const ReferencedMeshBuild& build) noexcept {
    NuggetKeyWriter writer;
    writer.WriteBool(input.baked);
    writer.WriteBool(input.empty);
    if (!input.empty) {
        if (auto written = WriteSourceKey(writer, names, build.source); !written) {
            return Result<ContentHash>::Failure(written.Error());
        }
    }

    if (auto written = WriteBuildSettingsKey(*context.registry, context.access, *context.allocator,
                                             writer, input.build);
        !written) {
        return Result<ContentHash>::Failure(written.Error());
    }

    if (input.reduces) {
        WriteReductionKey(writer, input);
    }

    // 슬롯이 높이 그림을 고르고 섹션의 경계를 정한다.
    const Array<MeshBuildSectionInfo>& sections = build.sections[0];
    writer.WriteList(sections.Size());
    for (const MeshBuildSectionInfo& section : sections) {
        writer.WriteU32(section.materialIndex);
    }

    writer.WriteList(build.slotNames.Size());
    for (const String& name : build.slotNames) {
        writer.WriteString(name.View());
    }

    return writer.Finish();
}

// chain을 빌드하는 데 드는 값을 메시에서 옮긴다.
Result<void> CopyBuild(NamePool& names, const StaticMesh& mesh, Span<const LodInput> chain,
                       ReferencedMeshBuild& out) noexcept {
    // chain의 첫 입력만 원본을 빌드한다. 나머지는 바로 앞 결과를 줄인다.
    if (!chain[0].empty) {
        if (auto copied = CopyMeshSource(InputData(mesh, chain[0]), out.source); !copied) {
            return copied;
        }
    }

    if (auto copied = CopySlotNames(mesh, names, out.slotNames); !copied) {
        return copied;
    }

    for (const LodInput& input : chain) {
        Array<MeshBuildSectionInfo> sections(out.sections.GetAllocator());
        // 마지막 LOD의 것만 남는다.
        out.pack.Clear();
        if (auto chosen = ChooseSections(mesh.sectionInfo.View(), input.sectionLod,
                                         InputGroupCount(mesh, input), sections, out.pack);
            !chosen) {
            return chosen;
        }

        if (auto pushed = out.sections.TryPushBack(Move(sections)); !pushed) {
            return pushed;
        }
    }

    out.settings = mesh.virtualGeometry;
    out.usesLodGroup = !mesh.lodGroup.IsNone();
    return Result<void>::Success();
}

// 대상을 푼다. 모양을 정하는 입력과 그 키만 빠져 있다(out.assembly, out.displaced).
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
    // 라이트맵 UV의 이음매는 정점을 나눠 축소의 결과와 삼각형 순서를 바꾸고, 높이 그림의 UV 채널은
    // 만든 라이트맵 UV일 수도 있다. 삼각형이 쿠킹한 LOD와 같아야 하거나 미는 메시면 그것까지
    // 만든다.
    const bool cooksTriangles =
        lod == ReferencedMeshLod::Collision || lod == ReferencedMeshLod::Cooked;
    const bool cooksShape = cooksTriangles || lod == ReferencedMeshLod::Bounds;
    const bool assembled =
        (cooksShape || lod == ReferencedMeshLod::First) && !mesh.assembly.IsEmpty();
    const bool pushes = (cooksShape || assembled) && MayDisplace(mesh);
    ChooseChain(inputs.View(), selected, own || cooksTriangles || pushes, out);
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
    if (cooksTriangles) {
        writer.WriteU32(ReferencedMeshVersion);
    }

    auto key = writer.Finish();
    if (!key) {
        return ReferencedAssetFail(context, target, AssetDiagnosticCode::None, key.Error());
    }

    auto build = UniquePtr<ReferencedMeshBuild>::TryMake(*context.allocator, *context.allocator);
    if (!build) {
        return CookFail(context, AssetDiagnosticCode::None, build.Error());
    }

    if (auto copied =
            CopyBuild(names, mesh, Span<const LodInput>(out.chain, out.chainCount), *build.Value());
        !copied) {
        return ReferencedAssetFail(context, target, AssetDiagnosticCode::None, copied.Error());
    }

    if (lod == ReferencedMeshLod::First || lod == ReferencedMeshLod::Part) {
        auto model = ModelKey(context, names, out.chain[0], *build.Value());
        if (!model) {
            return ReferencedAssetFail(context, target, AssetDiagnosticCode::None, model.Error());
        }

        build.Value()->modelKey = model.Value();
    }

    out.mesh = other;
    out.asset = target;
    out.bulk = opened.Value().bulk;
    out.key = key.Value();
    out.build = Move(build.Value());
    const bool fromFirst = out.chain[0].sourceLod == inputs[0].sourceLod;
    out.assembly = assembled && fromFirst;
    out.displaced = pushes && !assembled && fromFirst;
    out.wantsCookedBounds = lod == ReferencedMeshLod::Cooked || lod == ReferencedMeshLod::Bounds;
    return Result<void>::Success();
}

} // namespace static_mesh_cook_reference

} // namespace

ReferencedMeshInput::ReferencedMeshInput() noexcept = default;
ReferencedMeshInput::~ReferencedMeshInput() = default;
ReferencedMeshInput::ReferencedMeshInput(ReferencedMeshInput&& other) noexcept = default;
ReferencedMeshInput& ReferencedMeshInput::operator=(ReferencedMeshInput&& other) noexcept = default;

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
        !read || !(out.assembly || out.displaced)) {
        return read;
    }

    return static_mesh_cook_reference::AddShape(context, names, profileName, out);
}

void DetachBulk(ReferencedMeshInput& target) noexcept {
    target.bulk = nullptr;
    if (target.build.Get() == nullptr) {
        return;
    }

    for (MeshDisplacementSource& source : target.build->displacement) {
        source.bulk = nullptr;
    }

    for (MeshAssemblyPartInput& part : target.build->assembly.parts) {
        DetachBulk(part.staticMesh);
        for (MeshDisplacementSource& source : part.displacement) {
            source.bulk = nullptr;
        }
    }
}

Result<void> BuildReferencedLod(CookContext& context, NamePool& names,
                                const ReferencedMeshInput& target, StaticMeshBuildResult& out,
                                Array<MeshSectionInfo>& pack) noexcept {
    Allocator& allocator = *context.allocator;
    const ReferencedMeshBuild& build = *target.build;
    const Span<const LodInput> chain(target.chain, target.chainCount);
    MeshSource source(allocator);
    if (!chain[0].empty) {
        PackageBulkSource& bulk = target.bulk != nullptr ? *target.bulk : *context.bulkSource;
        MeshDiagnostic failure;
        if (auto loaded = source.Load(build.source, bulk, names, &failure); !loaded) {
            return ReferencedAssetFail(context, target.asset, AssetDiagnosticCode::InvalidSource,
                                       loaded.Error(), chain[0].sourceLod);
        }
    }

    Array<StringView> slots(allocator);
    if (auto reserved = slots.TryReserve(build.slotNames.Size()); !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    for (const String& name : build.slotNames) {
        (void)slots.TryPushBack(name.View());
    }

    pack.Clear();
    if (auto copied = pack.TryAppend(build.pack.View()); !copied) {
        return CookFail(context, AssetDiagnosticCode::None, copied.Error());
    }

    StaticMeshBuildResult built(allocator);
    for (usize index = 0; index < chain.Size(); ++index) {
        LodBuildArgs args;
        args.input = &chain[index];
        args.source = &source;
        args.base = &built;
        args.slotNames = slots.View();
        args.sectionInfo = build.sections[index].View();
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
        if (index == 0 && (target.assembly || target.displaced)) {
            if (auto shaped =
                    static_mesh_cook_reference::ShapeTarget(context, names, target, built);
                !shaped) {
                return static_mesh_cook_reference::NameTarget(context, target, Move(shaped));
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
