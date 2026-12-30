#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/DrawItemKey.h>
#include <Renderer/VoxelClipmap.h>

// voxel화하는 행의 움직임을 보고 다시 만들 페이지를 dirty로 둔다(Docs/Design/Renderer 36.7.3절
// VC8c). 움직임은 단계마다 마지막으로 dirty로 둔 자세에서 잰다: local 상자의 어느 점도 그 단계
// voxel의 1/4 넘게 옮겨지지 않았으면 그 단계는 그대로 둔다(조금씩 흔들리는 물체가 모든 페이지를
// 프레임마다 다시 만들지 않는다). 메시·정점·section·머티리얼 배정·층이 바뀌거나 행이 생기고
// 사라지면 바로 dirty다. 머티리얼의 값(색·텍스처)만 바뀌면 VoxelRowMaterialInterval 프레임에 한
// 번까지다.
//
// 사용 예(프레임마다, VoxelClipmap::Update 뒤):
//   tracker.BeginFrame();
//   for (행 row : 마지막 프레임까지 본 모든 행) {
//       tracker.Track(row, 지금 voxel화하면 &pose, 아니면 nullptr, clipmap);
//   }
namespace rocks::render {

class RenderMaterialTable;
class RenderScene;
struct RenderMesh;

// 이만큼(그 단계 voxel에 대한 비) 넘게 움직이면 다시 만든다.
inline constexpr double VoxelRowMoveThreshold = 0.25;
// 머티리얼 값이 프레임마다 바뀌는 행을 다시 만드는 간격(프레임)이다.
inline constexpr uint32 VoxelRowMaterialInterval = 16;

// 행의 플래그(RenderInstanceFlagBits)가 voxel화를 허락하는가다. 간접 조명에 기여하지 않는다고 적은
// 행은 빠지고, 숨은 행은 "숨어도 기여"를 적었을 때만 남는다. 거리장에서 뺀 행은 모든 동적 GI
// 방식에서 빠지고(MRD42), 지형의 Polyte 메시는 heightmap이 대신 들어간다(지형 16.6절). Radia의
// 장면과 같은 규칙이다.
constexpr bool IsVoxelizedFlags(uint32 flags) noexcept {
    return (flags & (RenderInstanceNoDynamicIndirect | RenderInstanceNoDistanceField |
                     RenderInstancePolyteOnly)) == 0 &&
           (flags & (RenderInstanceVisible | RenderInstanceIndirectWhileHidden)) != 0;
}

// voxel로 만드는 그리기 항목(depth pass의 불투명·마스크 section)의 pass인가다.
constexpr bool IsVoxelizedPass(MeshPass pass) noexcept {
    return pass == MeshPass::PositionDepth || pass == MeshPass::MaterialDepth;
}

// voxel화하는 행 하나의 지금 상태다.
struct VoxelRowPose {
    Mat4d localToWorld;
    // world 상자와 메시 local 상자다.
    VoxelBounds bounds;
    RenderLocalBounds local;
    RenderMeshId mesh;
    // voxel화 section 번호와 머티리얼 배정의 해시다.
    uint64 sectionKey = 0;
    // 그 머티리얼들의 내용 revision 해시다.
    uint64 materialKey = 0;
    // 정점이 바뀌는 메시(RenderMesh::hasDynamicVertices)면 RenderScene::ShapeFrame이고 아니면
    // 0이다. 변환과 상자가 그대로여도 정점이 바뀌었을 수 있다.
    uint64 vertexFrame = 0;
    // RenderScene::IndirectStamp다. 비교에 쓰지 않고, 이 행을 다시 볼지(NeedsTrack)만 정한다.
    uint64 indirectStamp = 0;
    VoxelLayer layer = VoxelLayer::Static;
};

// 장면 행의 지금 상태를 pose에 적는다. 낱개 정적 메시만이다(인스턴스 묶음은 VoxelGroupTracker가
// 본다). 메시에서 읽는 값은 FillVoxelRowMesh가 적는다. materials가
// 있으면 재질도 voxel화하는 것으로 보고 그리는 머티리얼을 sectionKey와 materialKey에 더한다.
// voxel화하지 않는 행(없음, 숨김, 모든 섹션을 숨김, 간접 조명에 기여하지 않음)이면 거짓이고 pose를
// 바꾸지 않는다.
ROCKS_RENDERER_API bool MakeVoxelRowPose(const RenderScene& scene, uint32 row,
                                         const RenderMaterialTable* materials,
                                         VoxelRowPose& pose) noexcept;

// 행이 쓰는 mesh에서 읽는 값(local, vertexFrame)을 pose에 적는다.
ROCKS_RENDERER_API void FillVoxelRowMesh(const RenderScene& scene, uint32 row,
                                         const RenderMesh& mesh, VoxelRowPose& pose) noexcept;

class ROCKS_RENDERER_API VoxelRowTracker {
public:
    explicit VoxelRowTracker(Allocator& allocator) noexcept;

    // 본 행을 모두 잊는다(clipmap을 다시 설정했을 때 — 그 뒤 페이지는 모두 새로 만든다).
    void Reset() noexcept;

    // 프레임을 하나 넘긴다(머티리얼 간격을 잰다).
    void BeginFrame() noexcept {
        ++frame_;
    }

    // 본 행 수(가장 큰 행 번호 + 1)다.
    uint32 RowCount() const noexcept {
        return static_cast<uint32>(rows_.Size());
    }

    // row를 지난번에 보았는가다(voxel화하던 행).
    bool IsTracked(uint32 row) const noexcept {
        return row < rows_.Size() && rows_[row].tracked;
    }

    // 머티리얼 값이 바뀌었지만 간격이 차지 않아 미룬 행인가다(다시 Track해야 한다).
    bool MaterialPending(uint32 row) const noexcept {
        return row < rows_.Size() && rows_[row].materialPending;
    }

    // voxel화하는 행을 Track해야 하는가다. 거짓이면 seenSceneFrame 뒤로 바뀐 것이 없다.
    // seenSceneFrame은 지난번에 본 RenderScene::LastFrame이고, materialsChanged는 그 뒤
    // RenderMaterialTable::Revision이 바뀌었는가다. 섹션 숨김과 머티리얼 배정은 ShapeFrame을
    // 올리고, 간접 메시의 바뀜은 IndirectStamp로 안다. 머티리얼 자신의 상태(컴파일이 끝남, 블렌드
    // 바뀜)는 행의 프레임을 올리지 않을 수 있어 materialsChanged로만 안다.
    bool NeedsTrack(const RenderScene& scene, uint32 row, uint64 seenSceneFrame,
                    bool materialsChanged) const noexcept;

    // 행의 지금 상태를 지난 상태와 비교해 바뀐 만큼 clipmap 페이지를 dirty로 둔다. pose가 null이면
    // 이제 voxel화하지 않는 행이다. 오류: 할당 실패(행 상태는 그대로다 — 다음 프레임에 다시 본다).
    Result<void> Track(uint32 row, const VoxelRowPose* pose, VoxelClipmap& clipmap) noexcept;

private:
    static constexpr uint32 NoAnchors = 0xFFFF'FFFFu;

    // 한 단계가 마지막으로 반영한 자세다.
    struct Anchor {
        Mat4d localToWorld;
        VoxelBounds bounds;
    };

    // 움직인 적 있는 행만 갖는 단계별 자세다.
    struct Anchors {
        Anchor levels[VoxelMaxLevels];
    };

    struct Row {
        VoxelRowPose pose;
        bool tracked = false;
        bool materialPending = false;
        // 머티리얼 값 때문에 마지막으로 dirty로 둔 프레임이다.
        uint64 materialFrame = 0;
        // anchors_ 안 번호다. 없으면 모든 단계가 pose를 반영했다.
        uint32 anchors = NoAnchors;
    };

    void MarkAll(const Row& row, VoxelClipmap& clipmap) const noexcept;
    Result<void> EnsureAnchors(Row& row) noexcept;
    void ReleaseAnchors(Row& row) noexcept;

    Array<Row> rows_;
    Array<Anchors> anchors_;
    Array<uint32> freeAnchors_;
    // 첫 변경은 기다리지 않게 간격만큼 앞에서 시작한다.
    uint64 frame_ = VoxelRowMaterialInterval;
};

} // namespace rocks::render
