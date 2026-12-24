#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderMeshPolyte.h>
#include <Renderer/DirtyElementList.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/PolytePageAllocator.h>
#include <Renderer/RenderMeshPolyteData.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

// 함께 진행하는 읽기 수와, 갱신 하나가 올리는 page 수의 상한이다(UE
// r.Nanite.Streaming.MaxPendingPages·MaxPageInstallsPerFrame).
inline constexpr uint32 PolyteMaxPendingReads = 128;
inline constexpr uint32 PolyteMaxPagesPerUpdate = 128;
// 읽기 하나를 이만큼 시도한다.
inline constexpr uint32 PolyteReadAttempts = 3;
// 갱신 하나의 올리기 byte가 이만큼 쌓이면 다음 메시의 루트 page는 다음 갱신으로 미룬다.
inline constexpr uint64 PolyteMaxUploadBytes = 64ull * 1024ull * 1024ull;

// 올릴 page 하나다. unit은 PolytePages의 자리 번호, firstByte는 UploadData 안의 시작이다.
struct PolytePageUpload {
    uint32 unit = 0;
    uint32 byteCount = 0;
    uint64 firstByte = 0;
};

// 스트리밍의 지금 상태다(시험·진단).
struct PolyteStreamingStats {
    uint32 meshes = 0;
    // 루트 page가 올라와 그릴 수 있는 메시 수다.
    uint32 readyMeshes = 0;
    uint32 rootPages = 0;
    uint32 streamingPages = 0;
    uint32 pendingReads = 0;
    // 세 번 읽지 못해 포기한 page와, 그 page에 기대는 page 수다.
    uint32 failedPages = 0;
};

// Polyte page의 스트리밍이다(Docs/Design/Polyte 4장 — UE NaniteStreamingManager). 장치 없는 CPU
// 상태 기계다. 메시마다 행 하나를 두고 루트 page를 함께 올린 뒤 나머지 page를 읽어 올린다. 종속
// page가 먼저 올라오고, 묶음의 page가 모두 올라온 때에만 그 묶음을 계층에 잇는다. 그래서 언제든
// 계층에서 고른 cluster들이 메시를 빈틈없이 한 번씩 덮는다.
//
// 지금은 모든 page를 읽는다. 셰이더 요청으로 고르고 내리는 것은 4.2–4.3절(PY10)이다.
//
// 사용 예(렌더 lane):
//   streaming.SetCapacity(slotLimit, streamingLimit);
//   (void)streaming.Track(meshIndex, desc);       // 메시 추가
//   (void)streaming.Update();                     // 프레임마다 GPU 갱신 전 한 번
//   ... Uploads·Hierarchy·Leaves·MeshRows를 올린다 ...
//   streaming.MarkUploaded();
//
// 스레드: 렌더 lane 전용이다. 소스의 complete만 아무 스레드에서 온다.
class ROCKS_RENDERER_API PolytePageStreaming {
public:
    explicit PolytePageStreaming(Allocator& allocator) noexcept;
    // 진행 읽기를 모두 Cancel하고 complete를 기다린 뒤 소스를 놓는다.
    ~PolytePageStreaming() noexcept;
    PolytePageStreaming(const PolytePageStreaming&) = delete;
    PolytePageStreaming& operator=(const PolytePageStreaming&) = delete;

    // PolytePageAllocator::SetCapacity다.
    void SetCapacity(uint32 slots, uint32 streamingSlots) noexcept {
        pages_.SetCapacity(slots, streamingSlots);
    }

    // 메시의 Polyte를 받는다(표와 루트 page를 복사하고 source를 넘겨 받는다). desc는
    // ValidateRenderMeshPolyte를 통과한 것이다. 오류: 그 메시가 이미 있음 AlreadyExists, 표가 맞지
    // 않음 CorruptData, 할당 실패(오류면 source를 받지 않는다 — 호출자가 놓는다).
    Result<void> Track(uint32 meshIndex, const RenderMeshPolyteDesc& desc) noexcept;

    // 메시를 놓는다. 자리는 바로 다시 쓰고, 행은 진행 읽기가 끝나면 사라지며 그때 소스를 놓는다.
    // 모르는 메시는 무동작이다.
    void Untrack(uint32 meshIndex) noexcept;

    // 메시의 행이다(없으면 NoPolyteMesh). MeshRows의 번호와 같다.
    uint32 RowOf(uint32 meshIndex) const noexcept;

    // 루트 page가 올라와 그릴 수 있는가다. 마지막 Update의 결과다.
    bool IsReady(uint32 row) const noexcept;

    // 행의 그릴 수 있는 cluster가 마지막으로 바뀐 번호다. 메시와 갱신을 통틀어 커지기만 하므로,
    // 같으면 같은 모양이 그려진다. 준비되지 않은 행은 0이다.
    uint64 RevisionOf(uint32 row) const noexcept;

    // 행이 하나라도 있는가다.
    bool HasMeshes() const noexcept {
        return liveMeshes_ != 0;
    }

    // 한 번의 갱신이다: 루트 page를 올리고, 다 읽은 page를 차례로 올리고, 읽기를 낸다. 직전에 올릴
    // 것이 남아 있으면 올리지 않는다. 오류: 할당 실패(상태는 일관되고 다음 갱신이 이어 간다).
    Result<void> Update() noexcept;

    // 마지막 Reset 뒤에 GPU로 올린 page가 있는가다. page 버퍼를 잃었으면 Reset해야 한다.
    bool HasUploadedPages() const noexcept {
        return uploaded_;
    }

    // 놓은 행 가운데 읽기가 끝난 것을 지운다(Update가 부른다. Polyte를 쓰지 않는 프레임에도
    // 부른다).
    void CollectReleased() noexcept;

    // GPU 자원을 놓았다: 올라온 page를 모두 지우고 진행 읽기를 Cancel한다. 메시 행은 남아 다음
    // Update가 처음부터 올린다. 표는 통째로 다시 올려야 한다.
    void Reset() noexcept;

    // 올릴 page와 그 byte다.
    Span<const PolytePageUpload> Uploads() const noexcept {
        return uploads_.View();
    }

    Span<const uint8> UploadData() const noexcept {
        return uploadData_.View();
    }

    // GPU 표의 CPU 사본과, 마지막 MarkUploaded 뒤 바뀐 구간이다(Shared/PolyteLayout.h). 계층의
    // 구간은 노드, 잎 bit의 구간은 word, 메시의 구간은 행 단위다.
    Span<const uint32> Hierarchy() const noexcept {
        return hierarchy_.View();
    }

    Span<const ElementRange> DirtyHierarchy() const noexcept {
        return dirtyNodes_.Ranges();
    }

    Span<const uint32> Leaves() const noexcept {
        return leaves_.View();
    }

    Span<const ElementRange> DirtyLeaves() const noexcept {
        return dirtyLeaves_.Ranges();
    }

    Span<const shader::ShaderUint4> MeshRows() const noexcept {
        return meshRows_.View();
    }

    Span<const ElementRange> DirtyMeshRows() const noexcept {
        return dirtyMeshes_.Ranges();
    }

    // PolytePages가 가져야 할 칸(PolyteStreamingPageWords) 수다.
    uint32 SlotCount() const noexcept {
        return pages_.SlotCount();
    }

    // 그릴 수 있는 메시들의 계층 깊이 가운데 가장 큰 것이다(culling의 단계 수).
    uint32 MaxHierarchyDepth() const noexcept;

    // 위의 것을 모두 GPU에 올렸다.
    void MarkUploaded() noexcept;

    PolyteStreamingStats Stats() const noexcept;

private:
    struct Mesh;
    struct Read;
    enum class PageState : uint8;

    void ReleasePages(Mesh& mesh) noexcept;
    void EncodeRow(uint32 row, const Mesh& mesh) noexcept;
    // page 하나를 올리는 데 드는 배열 자리를 미리 잡는다. 그 뒤의 올리기는 실패하지 않는다.
    Result<void> ReserveInstall(const Mesh& mesh, uint32 page) noexcept;
    Result<void> GrowLeaves() noexcept;
    void PlacePage(Mesh& mesh, uint32 page, uint32 unit, Span<const uint8> bytes) noexcept;
    void LinkGroups(Mesh& mesh, uint32 page) noexcept;
    void WriteLeafSlot(const Mesh& mesh, uint32 slot, uint32 place) noexcept;
    Result<void> InstallRoots(uint32 row, Mesh& mesh) noexcept;
    Result<void> FinishReads() noexcept;
    // 다 읽은 page를 올리거나 버린다. 읽기 칸을 비워도 되면 참이다.
    Result<bool> FinishRead(Read& read, uint32& installed) noexcept;
    Result<void> IssueReads() noexcept;
    void FailPage(Mesh& mesh, uint32 page, ErrorCode error) noexcept;
    void RemoveRow(uint32 row) noexcept;

    Allocator* allocator_;
    PolytePageAllocator pages_;
    // 메시 행과 다시 쓸 행 번호, 메시 index → 행이다.
    Array<UniquePtr<Mesh>> meshes_;
    Array<uint32> freeRows_;
    Array<uint32> rowOfMesh_;
    // 낸 차례다. 같은 메시에서는 종속 page가 앞에 있다.
    Array<UniquePtr<Read>> reads_;
    ElementRangeAllocator nodeRanges_;
    Array<uint32> hierarchy_;
    Array<uint32> leaves_;
    Array<shader::ShaderUint4> meshRows_;
    DirtyElementList dirtyNodes_;
    DirtyElementList dirtyLeaves_;
    DirtyElementList dirtyMeshes_;
    Array<PolytePageUpload> uploads_;
    Array<uint8> uploadData_;
    uint32 liveMeshes_ = 0;
    // 놓았지만 읽기가 남은 행 수다.
    uint32 releasing_ = 0;
    // 마지막으로 준 RevisionOf의 번호다.
    uint64 revision_ = 0;
    bool noRootSpaceReported_ = false;
    bool poolFullReported_ = false;
    bool uploaded_ = false;
};

} // namespace rocks::render
