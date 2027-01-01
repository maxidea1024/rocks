#include "LoadMeshes.h"

#include "../Bulk/BakeBulk.h"
#include "../Bulk/BakeBulkSource.h"
#include "../ReadMeshShape.h"
#include "../Validity/PassingFailure.h"
#include "Cache/BakeExtractCache.h"
#include "Cache/NoteRead.h"
#include "CopyUnsavedBulks.h"
#include "ExtractGameLane.h"
#include "ExtractParallel.h"
#include "ExtractState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <MeshTools/StaticMeshBakeDisplacement.h>
#include <MeshTools/StaticMeshBakeInput.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshBakeOccluder.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLightmapRules.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Object/ObjectRegistry.h>
#include <Progress/ProgressBindingSuspend.h>

namespace rocks::bake_extract {

namespace LoadMeshes_cpp {

namespace {

// 메시에서 읽은 것이다. 빌드가 끝나면 MeshAsset에 넣는다.
struct MeshRead {
    explicit MeshRead(Allocator& allocator) noexcept
        : input(allocator), displacement(allocator), assembly(allocator), bulks(allocator),
          slotMaterials(allocator) {
    }

    MeshRead(MeshRead&&) noexcept = default;
    MeshRead& operator=(MeshRead&&) noexcept = default;

    // ExtractState::meshes 번호다.
    uint32 mesh = 0;
    // 읽었다. 거짓이면 빌드하지 않는다.
    bool isRead = false;
    // 조립 메시(MeshBuild::isAssembly)는 assembly에, 그 밖은 input과 displacement에 읽는다.
    StaticMeshBakeInput input;
    StaticMeshBakeDisplacement displacement;
    StaticMeshBakeOccluderInput assembly;
    Array<bake_bulk::BakeBulk> bulks;
    // 메시를 담은 Registry의 이름 저장소다. 아무 스레드에서나 읽을 수 있다.
    NamePool* names = nullptr;
    // 지문의 오류는 빌드한 메시에서만 추출의 실패다.
    ContentHash shapeKey{};
    ContentHash uvKey{};
    ErrorCode shapeKeyError = ErrorCode::None;
    Array<AssetId> slotMaterials;
    int32 lightMapResolution = 0;
    int32 lightMapCoordinateIndex = 0;
    bool shareLods = true;
    // 에셋의 bounds 확장이다(StaticMesh::positiveBoundsExtension, negativeBoundsExtension).
    Vec3d positiveExtension{};
    Vec3d negativeExtension{};
};

// 진단이 아니라 실패로 돌려줄 오류다. 나머지 열기·빌드 오류는 IGN032로 바꾼다.
bool IsHardFailure(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::Cancelled;
}

// 읽거나 빌드하지 못한 메시로 둔다. detail은 IGN032 detail이다.
void SetFailure(MeshAsset& asset, uint64 detail, ErrorCode error) noexcept {
    asset.failure = detail;
    asset.isPassing = bake_validity::IsPassingFailure(error);
}

// 에디터 객체가 담긴 패키지의 에셋 id다(없거나 찾을 수 없으면 빈 값).
AssetId AssetOfObject(EditorPackageSet& packages, ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return AssetId{};
    }

    auto outermost = packages.Registry().GetOutermost(packages.Access(), object);
    if (!outermost) {
        return AssetId{};
    }

    const EditorPackageInfo* info = packages.FindByPackage(outermost.Value());
    return info != nullptr ? info->id : AssetId{};
}

// package 안에서 빌드가 읽을 원본 하나의 자리를 찾는다.
Result<void> LocateBulk(const EditorPackageSet& packages, AssetId package, const BulkDataRef& ref,
                        Array<bake_bulk::BakeBulk>& out) noexcept {
    bake_bulk::BakeBulk bulk(out.GetAllocator());
    bulk.package = package;
    bulk.ref = ref;
    if (auto located = bake_bulk::LocateBakeBulk(packages, bulk); !located) {
        return located;
    }

    return out.TryPushBack(Move(bulk));
}

// input이 ListBulks로 알린 원본의 자리를 찾는다. 부품과 높이 텍스처의 패키지에서도 읽는다.
template <typename Input>
Result<void> LocateBulks(const EditorPackageSet& packages, const Input& input,
                         Array<bake_bulk::BakeBulk>& out) noexcept {
    Array<StaticMeshBakeBulk> listed(out.GetAllocator());
    if (auto added = input.ListBulks(listed); !added) {
        return added;
    }

    for (const StaticMeshBakeBulk& bulk : listed) {
        if (auto located = LocateBulk(packages, bulk.package, bulk.ref, out); !located) {
            return located;
        }
    }

    return Result<void>::Success();
}

// 보통 메시의 원본은 메시의 패키지에, 높이 그림의 원본은 텍스처의 패키지에 있다.
Result<void> LocatePlainBulks(const EditorPackageSet& packages, AssetId asset,
                              MeshRead& out) noexcept {
    Array<BulkDataRef> refs(out.bulks.GetAllocator());
    if (auto listed = out.input.ListBulks(refs); !listed) {
        return listed;
    }

    for (const BulkDataRef& ref : refs) {
        if (auto located = LocateBulk(packages, asset, ref, out.bulks); !located) {
            return located;
        }
    }

    return LocateBulks(packages, out.displacement, out.bulks);
}

// 슬롯의 머티리얼, 라이트맵 해상도, bounds 확장이다. 조립 메시도 부품이 아니라 자기 것을 쓴다.
Result<void> ReadMeshValues(EditorPackageSet& packages, const StaticMesh& mesh,
                            MeshRead& out) noexcept {
    if (auto reserved = out.slotMaterials.TryReserve(mesh.materialSlots.Size()); !reserved) {
        return reserved;
    }

    for (usize slot = 0; slot < mesh.materialSlots.Size(); ++slot) {
        (void)out.slotMaterials.TryPushBack(
            AssetOfObject(packages, mesh.materialSlots[slot].material.Handle()));
    }

    out.lightMapResolution = mesh.lightMapResolution;
    out.positiveExtension = mesh.positiveBoundsExtension;
    out.negativeExtension = mesh.negativeBoundsExtension;
    return Result<void>::Success();
}

// 다른 패키지에서 모양을 읽은 결과를 적는다. 읽었으면 참이고, 읽지 못했으면 asset.failure다.
// parts는 읽은 에셋이다. 읽지 못한 것도 적는다. 그것을 고치면 메시를 다시 읽어야 한다.
Result<bool> EndShapeRead(ExtractState& state, ExtractGame& game, const Array<AssetId>& parts,
                          const Result<void>& read, MeshAsset& asset) noexcept {
    using Out = Result<bool>;
    for (const AssetId& part : parts) {
        if (auto noted = NoteRead(state, game, part, asset.dependencies); !noted) {
            return Out::Failure(noted.Error());
        }
    }

    if (read) {
        return Out::Success(true);
    }

    if (IsHardFailure(read.Error())) {
        return Out::Failure(read.Error());
    }

    SetFailure(asset, MeshBuildFailed, read.Error());
    return Out::Success(false);
}

// 조립 메시의 빌드에 드는 값을 읽는다. 부품을 열 수 있으므로 메시를 빌리지 않은 채로 부른다.
Result<void> ReadAssembly(ExtractState& state, ExtractGame& game, ObjectHandle mesh,
                          MeshAsset& asset, MeshRead& out) noexcept {
    Array<AssetId> parts(out.bulks.GetAllocator());
    const Result<void> read = detail::ReadAssemblyMesh(game.packages, asset.asset, mesh,
                                                       state.profile, out.assembly, parts);
    auto isRead = EndShapeRead(state, game, parts, read, asset);
    if (!isRead) {
        return Result<void>::Failure(isRead.Error());
    }

    if (!isRead.Value()) {
        return Result<void>::Success();
    }

    if (auto located = LocateBulks(game.packages, out.assembly, out.bulks); !located) {
        return located;
    }

    out.shapeKey = out.assembly.ShapeKey();
    out.isRead = true;
    return Result<void>::Success();
}

// 보통 메시를 미는 높이 그림을 읽는다. 텍스처를 열 수 있으므로 메시를 빌리지 않은 채로 부른다.
// 읽었으면 참이다.
Result<bool> ReadDisplacement(ExtractState& state, ExtractGame& game, ObjectHandle mesh,
                              MeshAsset& asset, MeshRead& out) noexcept {
    Array<AssetId> textures(out.bulks.GetAllocator());
    const Result<void> read =
        detail::ReadMeshDisplacement(game.packages, asset.asset, mesh, out.displacement, textures);
    asset.isDisplaced = !out.displacement.IsEmpty();
    return EndShapeRead(state, game, textures, read, asset);
}

// 열린 보통 메시에서 빌드에 드는 값과 제약 전의 라이트맵 설정을 읽는다.
Result<void> ReadMesh(EditorPackageSet& packages, const TargetProfile& profile,
                      const StaticMesh& mesh, MeshAsset& asset, MeshRead& out) noexcept {
    if (mesh.sourceLods.IsEmpty()) {
        asset.empty = true;
        return Result<void>::Success();
    }

    // 쿠킹과 같은 LOD를 굽는다(LOD 그룹의 플랫폼 보정 — Docs/Design/MeshAnimationAssets 5.8.3절).
    auto adjustment = FindStaticMeshLodAdjustment(profile, *out.names, mesh);
    if (!adjustment) {
        return Result<void>::Failure(adjustment.Error());
    }

    if (auto read = ReadStaticMeshBakeInput(mesh, *out.names, adjustment.Value(), out.input,
                                            &out.displacement);
        !read) {
        if (IsHardFailure(read.Error())) {
            return read;
        }

        SetFailure(asset, MeshBuildFailed, read.Error());
        return Result<void>::Success();
    }

    if (auto located = LocatePlainBulks(packages, asset.asset, out); !located) {
        return located;
    }

    auto shapeKey = ComputeStaticMeshBakeShapeKey(packages.Registry(), packages.Access(), mesh,
                                                  adjustment.Value(), &out.displacement);
    auto uvKey = ComputeStaticMeshLightmapUvKey(packages.Registry(), packages.Access(), mesh,
                                                adjustment.Value());
    if (shapeKey && uvKey) {
        out.shapeKey = shapeKey.Value();
        out.uvKey = uvKey.Value();
    } else {
        out.shapeKeyError = shapeKey ? uvKey.Error() : shapeKey.Error();
    }

    if (auto values = ReadMeshValues(packages, mesh, out); !values) {
        return values;
    }

    out.lightMapCoordinateIndex = mesh.lightMapCoordinateIndex;
    out.shareLods = StaticMeshLodsShareStaticLighting(mesh);
    out.isRead = true;
    return Result<void>::Success();
}

// 메시를 빌려 fn을 부른다. 빌리지 못하면 asset.failure = 1이고 성공이다.
template <typename Fn>
Result<void> WithMesh(EditorPackageSet& packages, ObjectHandle object, MeshAsset& asset,
                      Fn&& fn) noexcept {
    auto mesh = packages.Registry().Resolve<StaticMesh>(packages.Access(), object);
    auto value = mesh ? mesh.Value().Get() : Result<StaticMesh*>::Failure(mesh.Error());
    if (!value) {
        SetFailure(asset, MeshOpenFailed, value.Error());
        return Result<void>::Success();
    }

    return fn(static_cast<const StaticMesh&>(*value.Value()));
}

// 열린 메시를 읽는다. 다른 패키지에 있는 것(부품, 높이 그림)은 메시를 놓고 읽는다.
Result<void> ReadOpenMesh(ExtractState& state, ExtractGame& game, ObjectHandle mesh,
                          MeshAsset& asset, MeshRead& out) noexcept {
    EditorPackageSet& packages = game.packages;
    bool hasMaps = false;
    auto seen = WithMesh(packages, mesh, asset, [&](const StaticMesh& value) noexcept {
        asset.isAssembly = !value.assembly.IsEmpty();
        hasMaps = detail::HasDisplacementMaps(value);
        return asset.isAssembly ? ReadMeshValues(packages, value, out) : Result<void>::Success();
    });
    if (!seen || asset.failure != 0) {
        return seen;
    }

    if (asset.isAssembly) {
        return ReadAssembly(state, game, mesh, asset, out);
    }

    if (hasMaps) {
        auto isRead = ReadDisplacement(state, game, mesh, asset, out);
        if (!isRead) {
            return Result<void>::Failure(isRead.Error());
        }

        if (!isRead.Value()) {
            return Result<void>::Success();
        }
    }

    return WithMesh(packages, mesh, asset, [&](const StaticMesh& value) noexcept {
        return ReadMesh(packages, state.profile, value, asset, out);
    });
}

// 메시 에셋 하나를 열고 읽는다. 열 수 없거나 StaticMesh가 아니면 failure = 1이다.
Result<void> OpenMesh(ExtractState& state, ExtractGame& game, MeshAsset& asset,
                      MeshRead& out) noexcept {
    auto opened = game.Open(asset.asset);
    if (!opened) {
        if (IsHardFailure(opened.Error())) {
            return Result<void>::Failure(opened.Error());
        }

        SetFailure(asset, MeshOpenFailed, opened.Error());
        return Result<void>::Success();
    }

    ObjectRegistry& registry = game.packages.Registry();
    const ObjectAccessContext access = game.packages.Access();
    out.names = registry.Names();
    if (out.names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto representative = registry.FindChild(access, opened.Value(), "");
    if (!representative) {
        SetFailure(asset, MeshOpenFailed, representative.Error());
        return Result<void>::Success();
    }

    return ReadOpenMesh(state, game, representative.Value(), asset, out);
}

// 메시를 읽고, 읽은 판과 기댄 에셋을 적는다(창구의 일).
Result<void> ReadMeshAsset(ExtractState& state, ExtractGame& game, MeshAsset& asset,
                           MeshRead& out) noexcept {
    if (auto opened = OpenMesh(state, game, asset, out); !opened) {
        return opened;
    }

    if (auto noted = NoteRead(state, game, asset.asset, asset.dependencies); !noted) {
        return noted;
    }

    if (auto noted = NoteReferences(state, game, out.slotMaterials.View()); !noted) {
        return noted;
    }

    // 읽지 못했거나 빈 메시는 빌드하지 않으므로 여기서 끝난다.
    asset.isComplete = !out.isRead;
    return Result<void>::Success();
}

// 제약을 적용한 라이트맵 설정이다. render 경로(빌드한 LOD의 정점·채널 수 — 14.7.3절)로 적용한다.
Result<void> ApplyRestrictions(const MeshRead& read, MeshAsset& asset) noexcept {
    Array<StaticMeshLodUvInfo> infos(asset.lods.GetAllocator());
    if (auto reserved = infos.TryReserve(asset.lods.Size()); !reserved) {
        return reserved;
    }

    for (const StaticMeshBuildResult& lod : asset.lods) {
        (void)infos.TryPushBack(StaticMeshLodUvInfo{lod.VertexCount(), lod.texCoordChannels});
    }

    const StaticMeshLightmapSettings applied = EnforceStaticMeshLightmapRestrictions(
        read.lightMapResolution, read.lightMapCoordinateIndex, infos.View());
    asset.resolution = applied.lightMapResolution;
    asset.lightmapChannel = static_cast<uint32>(applied.lightMapCoordinateIndex);
    if (applied.lightMapCoordinateIndex != read.lightMapCoordinateIndex) {
        asset.adjusted |= AdjustedCoordinateIndex;
    }

    if (applied.lightMapResolution != read.lightMapResolution) {
        asset.adjusted |= AdjustedResolution;
    }

    return Result<void>::Success();
}

// 빌드하지 못했다. 진단으로 바꿀 오류면 적고 성공을 돌려준다.
Result<void> EndFailedBuild(MeshAsset& asset, ErrorCode error) noexcept {
    if (IsHardFailure(error)) {
        return Result<void>::Failure(error);
    }

    SetFailure(asset, MeshBuildFailed, error);
    asset.isComplete = true;
    return Result<void>::Success();
}

// 라이트맵 설정 밖의 결과를 채운다. LOD는 하나 이상이다.
Result<void> EndBuild(MeshRead& read, MeshAsset& asset) noexcept {
    asset.shapeKey = read.shapeKey;
    asset.slotMaterials = Move(read.slotMaterials);
    const MeshBuildBounds& built = asset.lods[0].bounds;
    const MeshBounds extended = ExtendStaticMeshBounds(
        MeshBounds{Box<double>(built.boxMin, built.boxMax), built.sphereRadius},
        read.positiveExtension, read.negativeExtension);
    asset.materialBounds.boxMin = extended.box.min;
    asset.materialBounds.boxMax = extended.box.max;
    asset.materialBounds.sphereRadius = extended.sphereRadius;
    asset.hasBoundsExtension =
        read.positiveExtension != Vec3d() || read.negativeExtension != Vec3d();
    const usize lodCount = asset.lods.Size();
    if (!asset.checks.TryResize(lodCount) || !asset.isChecked.TryResize(lodCount) ||
        !asset.lodMismatch.TryResize(lodCount) || !asset.isCompared.TryResize(lodCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    asset.usable = true;
    asset.isComplete = true;
    return Result<void>::Success();
}

// 읽어 둔 조립 메시 하나를 부품까지 펼친다. 안에서 scheduler로 나눈다.
Result<void> BuildAssembly(ExtractState& state, MeshRead& read, MeshAsset& asset) noexcept {
    bake_bulk::BakeBulkSource source(state.lane, read.bulks.View(), state.allocator);
    auto lod = asset.lods.TryEmplaceBack(asset.lods.GetAllocator());
    if (!lod) {
        return Result<void>::Failure(lod.Error());
    }

    if (auto built = BuildStaticMeshBakeOccluder(read.assembly, source, *read.names,
                                                 state.scheduler, &state.allocator, *lod.Value());
        !built) {
        asset.lods.Clear();
        return EndFailedBuild(asset, built.Error());
    }

    if (lod.Value()->indices.IsEmpty()) {
        asset.lods.Clear();
        asset.empty = true;
        asset.isComplete = true;
        return Result<void>::Success();
    }

    asset.resolution = read.lightMapResolution;
    return EndBuild(read, asset);
}

// 읽어 둔 보통 메시 하나를 빌드한다(아무 스레드). 미는 메시는 안에서 scheduler로 나눈다.
Result<void> BuildMesh(ExtractState& state, MeshRead& read, MeshAsset& asset) noexcept {
    bake_bulk::BakeBulkSource source(state.lane, read.bulks.View(), state.allocator);
    StaticMeshBakeBuildOptions options;
    if (asset.isDisplaced) {
        options.scheduler = state.scheduler;
        options.scratch = &state.allocator;
        options.reductionBase = read.shareLods ? &asset.reductionBase : nullptr;
    }

    if (auto built = BuildStaticMeshBakeLods(read.input, source, *read.names, asset.lods, options);
        !built) {
        return EndFailedBuild(asset, built.Error());
    }

    if (read.shapeKeyError != ErrorCode::None) {
        return Result<void>::Failure(read.shapeKeyError);
    }

    asset.uvKey = read.uvKey;
    if (auto applied = ApplyRestrictions(read, asset); !applied) {
        return applied;
    }

    asset.shareLods = read.shareLods;
    return EndBuild(read, asset);
}

// 하나하나가 안에서 나뉘고 메모리를 많이 쓰는 메시인지다.
bool IsBuiltAlone(const MeshAsset& asset) noexcept {
    return asset.isAssembly || asset.isDisplaced;
}

// 보통 메시는 나눠 빌드하고, 조립 메시와 미는 메시는 그 뒤에 하나씩 빌드한다. 한꺼번에 빌드하면
// 메모리가 메시 수만큼 는다.
Result<void> BuildMeshes(ExtractState& state, Array<MeshRead>& reads) noexcept {
    auto built = RunExtractTasks(state, reads.Size(), [&](usize index) noexcept {
        MeshRead& read = reads[index];
        MeshAsset& asset = state.meshes[read.mesh];
        if (!read.isRead || IsBuiltAlone(asset)) {
            return ErrorCode::None;
        }

        auto one = BuildMesh(state, read, asset);
        // 원본의 사본은 빌드가 끝나면 쓰지 않는다.
        read.bulks.Reset();
        return one ? ErrorCode::None : one.Error();
    });
    if (!built) {
        return built;
    }

    for (MeshRead& read : reads) {
        MeshAsset& asset = state.meshes[read.mesh];
        if (!read.isRead || !IsBuiltAlone(asset)) {
            continue;
        }

        if (state.cancel.IsCancellationRequested()) {
            return Result<void>::Failure(ErrorCode::Cancelled);
        }

        // 부른 스레드도 나눈 일을 하므로 그 안의 구간이 추출의 진행을 흐리지 않게 한다.
        ProgressBindingSuspend suspend;
        auto one =
            asset.isAssembly ? BuildAssembly(state, read, asset) : BuildMesh(state, read, asset);
        if (!one) {
            return one;
        }

        read.bulks.Reset();
    }

    return Result<void>::Success();
}

// 간직한 메시면 그것을 쓰고 참을 돌려준다. 오류: 할당 실패.
Result<bool> TakeKept(ExtractState& state, MeshAsset& asset) noexcept {
    using Out = Result<bool>;
    if (state.cache == nullptr) {
        return Out::Success(false);
    }

    Optional<MeshBuild> kept = state.cache->meshes.Take(asset.asset);
    if (!kept.HasValue()) {
        return Out::Success(false);
    }

    static_cast<MeshBuild&>(asset) = Move(kept.Value());
    auto noted = NoteKept(state, asset.dependencies.View());
    return noted ? Out::Success(true) : Out::Failure(noted.Error());
}

Result<void> CopyBulks(ExtractState& state, Array<MeshRead>& reads) noexcept {
    Array<bake_bulk::BakeBulk*> bulks(state.allocator);
    for (MeshRead& read : reads) {
        for (bake_bulk::BakeBulk& bulk : read.bulks) {
            if (auto pushed = bulks.TryPushBack(&bulk); !pushed) {
                return pushed;
            }
        }
    }

    return CopyUnsavedBulks(state.lane, ExtractJobKind::ReadMesh, bulks.View());
}

} // namespace

} // namespace LoadMeshes_cpp

Result<void> LoadMeshes(ExtractState& state) noexcept {
    using namespace LoadMeshes_cpp;
    Array<MeshRead> reads(state.allocator);
    for (uint32 number = 0; number < state.meshes.Size(); ++number) {
        auto kept = TakeKept(state, state.meshes[number]);
        if (!kept) {
            return Result<void>::Failure(kept.Error());
        }

        if (kept.Value()) {
            continue;
        }

        auto added = reads.TryEmplaceBack(state.allocator);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->mesh = number;
    }

    if (state.cache != nullptr) {
        state.cache->made.meshes = static_cast<uint32>(reads.Size());
    }

    auto opened = state.lane.RunEach(
        ExtractJobKind::ReadMesh, reads.Size(), [&](ExtractGame& game, usize index) noexcept {
            MeshRead& read = reads[index];
            return ReadMeshAsset(state, game, state.meshes[read.mesh], read);
        });
    if (!opened) {
        return opened;
    }

    if (auto copied = CopyBulks(state, reads); !copied) {
        return copied;
    }

    return BuildMeshes(state, reads);
}

} // namespace rocks::bake_extract
