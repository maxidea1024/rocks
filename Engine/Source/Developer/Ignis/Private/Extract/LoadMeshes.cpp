#include "LoadMeshes.h"

#include "../Bulk/BakeBulk.h"
#include "../Bulk/BakeBulkSource.h"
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
#include <MeshTools/StaticMeshBakeInput.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLightmapRules.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Object/ObjectRegistry.h>

namespace rocks::bake_extract {

namespace LoadMeshes_cpp {

namespace {

// 메시에서 읽은 것이다. 빌드가 끝나면 MeshAsset에 넣는다.
struct MeshRead {
    explicit MeshRead(Allocator& allocator) noexcept
        : input(allocator), bulks(allocator), slotMaterials(allocator) {
    }

    MeshRead(MeshRead&&) noexcept = default;
    MeshRead& operator=(MeshRead&&) noexcept = default;

    // ExtractState::meshes 번호다.
    uint32 mesh = 0;
    // 읽었다. 거짓이면 빌드하지 않는다.
    bool isRead = false;
    StaticMeshBakeInput input;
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

// 빌드가 읽을 원본의 자리를 찾는다.
Result<void> LocateBulks(const EditorPackageSet& packages, AssetId asset, MeshRead& out) noexcept {
    Allocator& allocator = out.bulks.GetAllocator();
    Array<BulkDataRef> refs(allocator);
    if (auto listed = out.input.ListBulks(refs); !listed) {
        return listed;
    }

    for (const BulkDataRef& ref : refs) {
        bake_bulk::BakeBulk bulk(allocator);
        bulk.package = asset;
        bulk.ref = ref;
        if (auto located = bake_bulk::LocateBakeBulk(packages, bulk); !located) {
            return located;
        }

        if (auto pushed = out.bulks.TryPushBack(Move(bulk)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 열린 메시에서 빌드에 드는 값과 제약 전의 라이트맵 설정을 읽는다.
Result<void> ReadMesh(EditorPackageSet& packages, const TargetProfile& profile,
                      const StaticMesh& mesh, MeshAsset& asset, MeshRead& out) noexcept {
    out.names = packages.Registry().Names();
    if (out.names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (mesh.sourceLods.IsEmpty()) {
        asset.empty = true;
        return Result<void>::Success();
    }

    // 쿠킹과 같은 LOD를 굽는다(LOD 그룹의 플랫폼 보정 — Docs/Design/MeshAnimationAssets 5.8.3절).
    auto adjustment = FindStaticMeshLodAdjustment(profile, *out.names, mesh);
    if (!adjustment) {
        return Result<void>::Failure(adjustment.Error());
    }

    if (auto read = ReadStaticMeshBakeInput(mesh, *out.names, adjustment.Value(), out.input);
        !read) {
        if (IsHardFailure(read.Error())) {
            return read;
        }

        SetFailure(asset, MeshBuildFailed, read.Error());
        return Result<void>::Success();
    }

    if (auto located = LocateBulks(packages, asset.asset, out); !located) {
        return located;
    }

    auto shapeKey = ComputeStaticMeshBakeShapeKey(packages.Registry(), packages.Access(), mesh,
                                                  adjustment.Value());
    auto uvKey = ComputeStaticMeshLightmapUvKey(packages.Registry(), packages.Access(), mesh,
                                                adjustment.Value());
    if (shapeKey && uvKey) {
        out.shapeKey = shapeKey.Value();
        out.uvKey = uvKey.Value();
    } else {
        out.shapeKeyError = shapeKey ? uvKey.Error() : shapeKey.Error();
    }

    if (auto reserved = out.slotMaterials.TryReserve(mesh.materialSlots.Size()); !reserved) {
        return reserved;
    }

    for (usize slot = 0; slot < mesh.materialSlots.Size(); ++slot) {
        (void)out.slotMaterials.TryPushBack(
            AssetOfObject(packages, mesh.materialSlots[slot].material.Handle()));
    }

    out.lightMapResolution = mesh.lightMapResolution;
    out.lightMapCoordinateIndex = mesh.lightMapCoordinateIndex;
    out.shareLods = StaticMeshLodsShareStaticLighting(mesh);
    out.isRead = true;
    return Result<void>::Success();
}

// 메시 에셋 하나를 열고 읽는다. 열 수 없거나 StaticMesh가 아니면 failure = 1이다.
Result<void> OpenMesh(ExtractGame& game, const TargetProfile& profile, MeshAsset& asset,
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
    auto representative = registry.FindChild(access, opened.Value(), "");
    auto mesh = representative ? registry.Resolve<StaticMesh>(access, representative.Value())
                               : Result<Borrow<StaticMesh>>::Failure(representative.Error());
    if (!mesh) {
        SetFailure(asset, MeshOpenFailed, mesh.Error());
        return Result<void>::Success();
    }

    auto value = mesh.Value().Get();
    if (!value) {
        SetFailure(asset, MeshOpenFailed, value.Error());
        return Result<void>::Success();
    }

    return ReadMesh(game.packages, profile, *value.Value(), asset, out);
}

// 메시를 읽고, 읽은 판과 기댄 에셋을 적는다(창구의 일).
Result<void> ReadMeshAsset(ExtractState& state, ExtractGame& game, MeshAsset& asset,
                           MeshRead& out) noexcept {
    if (auto opened = OpenMesh(game, state.profile, asset, out); !opened) {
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

// 읽어 둔 메시 하나를 빌드한다(아무 스레드).
Result<void> BuildMesh(ExtractState& state, MeshRead& read, MeshAsset& asset) noexcept {
    bake_bulk::BakeBulkSource source(state.lane, read.bulks.View(), state.allocator);
    if (auto built = BuildStaticMeshBakeLods(read.input, source, *read.names, asset.lods); !built) {
        if (IsHardFailure(built.Error())) {
            return built;
        }

        SetFailure(asset, MeshBuildFailed, built.Error());
        asset.isComplete = true;
        return Result<void>::Success();
    }

    if (read.shapeKeyError != ErrorCode::None) {
        return Result<void>::Failure(read.shapeKeyError);
    }

    asset.shapeKey = read.shapeKey;
    asset.uvKey = read.uvKey;
    asset.slotMaterials = Move(read.slotMaterials);
    if (auto applied = ApplyRestrictions(read, asset); !applied) {
        return applied;
    }

    asset.materialBounds = asset.lods[0].bounds;
    asset.shareLods = read.shareLods;
    const usize lodCount = asset.lods.Size();
    if (!asset.checks.TryResize(lodCount) || !asset.isChecked.TryResize(lodCount) ||
        !asset.lodMismatch.TryResize(lodCount) || !asset.isCompared.TryResize(lodCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    asset.usable = true;
    asset.isComplete = true;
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

    return RunExtractTasks(state, reads.Size(), [&](usize index) noexcept {
        MeshRead& read = reads[index];
        if (!read.isRead) {
            return ErrorCode::None;
        }

        auto built = BuildMesh(state, read, state.meshes[read.mesh]);
        // 원본의 사본은 빌드가 끝나면 쓰지 않는다.
        read.bulks.Reset();
        return built ? ErrorCode::None : built.Error();
    });
}

} // namespace rocks::bake_extract
