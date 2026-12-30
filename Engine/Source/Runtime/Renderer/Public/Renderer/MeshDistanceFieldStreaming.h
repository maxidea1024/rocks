#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderMeshDistanceField.h>
#include <RenderData/RenderMeshShapeKey.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/MeshDistanceFieldAtlasAllocator.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

// 거리장 에셋 표의 행이 없다는 마커다.
inline constexpr uint32 NoDistanceFieldAsset = NumericLimits<uint32>::Max();
// 칸 값 버퍼의 원소 상한이다(표가 시작 번호를 정수값 float로 담는다).
inline constexpr uint32 MaxDistanceFieldIndirectionElements = 1u << 24;

// 갱신 하나가 올릴 brick byte가 이만큼 쌓이면 가장 거친 mip도 다음 갱신으로 미룬다.
inline constexpr uint64 MeshDistanceFieldMaxUploadBytes = 64ull * 1024ull * 1024ull;

// 기억하는 올라온 mip의 기록 수다.
inline constexpr uint32 MeshDistanceFieldResidentLogSize = 1024;

// 에셋 하나에 mip 하나가 올라왔다. firstMip이면 그 에셋의 객체가 앞선 갱신에서 거리장 없이 있었다
// (표면을 이제야 안다).
struct MeshDistanceFieldResidentChange {
    uint32 asset = NoDistanceFieldAsset;
    bool firstMip = false;
};

// 스트리밍 설정이다(37.5b절 3.5).
struct MeshDistanceFieldStreamingSettings {
    // atlas가 이 깊이(brick 단위)에 가까워지면 더 읽지 않는다(가장 거친 mip은 계속 올린다).
    uint32 atlasMaxDepth = 32;
    // 한 갱신에 올리는 byte 상한이다(가장 거친 mip은 세지 않고, 적어도 mip 하나는 올린다).
    uint64 uploadLimitBytes = 8192ull * 1024ull;
    // 0이 아니면 모든 에셋이 이만큼의 mip을 원한다.
    uint32 forceMips = 0;
};

// 스트리밍의 지금 상태다(시험·진단).
struct MeshDistanceFieldStreamingStats {
    // 객체가 있는 에셋 수, 원하는 mip이 모두 올라온 에셋 수, 진행 중인 읽기 수다.
    uint32 activeAssets = 0;
    uint32 completeAssets = 0;
    uint32 pendingReads = 0;
    // 올라온 brick 수와 atlas 깊이(brick 단위)다.
    uint32 bricks = 0;
    uint32 atlasDepth = 0;
};

// 메시 거리장의 스트리밍이다(Docs/Design/Renderer 37.5b절 3.3 — UE DistanceFieldStreaming.cpp).
// 장치 없는 CPU 상태 기계다. 메시마다(열쇠가 같은 메시들은 함께) 행 하나를 두고, 객체가 원하는
// mip까지 atlas brick과 칸 값 구간을 준다. 올릴 것은 GPU 쪽이 읽고 MarkUploaded를 부른다.
//
// 사용 예(렌더 lane):
//   streaming.Track(meshIndex, desc);                  // 메시 추가
//   const uint32 asset = streaming.AssetOf(meshIndex);
//   streaming.AddObject(asset, 1);                     // 객체 추가(원하는 mip 수)
//   streaming.ChangeObject(asset, 1, 3);               // 원하는 수가 바뀜
//   (void)streaming.Update();                          // GPU 갱신 전 한 번
//   ... UploadBricks·UploadData·DirtyIndirection·DirtyAssets를 올린다 ...
//   streaming.MarkUploaded();
//
// 스레드: 렌더 lane 전용이다. 소스의 complete만 아무 스레드에서 온다.
class ROCKS_RENDERER_API MeshDistanceFieldStreaming {
public:
    explicit MeshDistanceFieldStreaming(Allocator& allocator) noexcept;
    // 진행 읽기를 모두 Cancel하고 complete를 기다린 뒤 소스를 놓는다.
    ~MeshDistanceFieldStreaming() noexcept;
    MeshDistanceFieldStreaming(const MeshDistanceFieldStreaming&) = delete;
    MeshDistanceFieldStreaming& operator=(const MeshDistanceFieldStreaming&) = delete;

    void SetSettings(const MeshDistanceFieldStreamingSettings& settings) noexcept {
        settings_ = settings;
    }

    // 장치가 만들 수 있는 atlas 깊이(brick 단위)다.
    void SetAtlasDepthLimit(uint32 bricks) noexcept;

    // 메시의 거리장을 받는다(기술과 마지막 mip byte를 복사하고 source를 넘겨 받는다). desc는
    // ValidateRenderMeshDistanceField를 통과한 것이다. 같은 shapeKey로 먼저 받은 메시가 있으면 그
    // 행을 나눠 쓰고, 이 추가의 source는 바로 놓는다. 소스가 그 행의 것과 다르면 새 행을 만들고
    // 다음 메시부터 새 행을 나눠 쓴다(앞의 소스가 닫혔을 수 있다). 상자나 mip이 다르면 Error를
    // 남기고 이 메시만 따로 둔다. 오류: 그 메시가 이미 있음 AlreadyExists, 할당 실패(source는 받지
    // 않는다 — 호출자가 놓는다).
    Result<void> Track(uint32 meshIndex, const RenderMeshDistanceFieldDesc& desc,
                       const RenderMeshShapeKey& shapeKey = {}) noexcept;

    // 메시를 놓는다. 행을 나눠 쓰는 마지막 메시가 빠지면 그 행은 객체와 진행 읽기가 모두 없어지는
    // 대로 사라지고, 그때 소스를 놓는다. 그동안 같은 열쇠로 온 메시는 새 행을 받는다. 모르는 메시는
    // 무동작이다.
    void Untrack(uint32 meshIndex) noexcept;

    // 메시의 에셋 행이다(없으면 NoDistanceFieldAsset).
    uint32 AssetOf(uint32 meshIndex) const noexcept;

    // 행의 값이다(살아 있는 행 전제).
    const Vec3d& Center(uint32 asset) const noexcept;
    const Vec3d& Extent(uint32 asset) const noexcept;
    bool IsMostlyTwoSided(uint32 asset) const noexcept;
    // mip이다. 0이 가장 곱다.
    Span<const RenderMeshDistanceFieldMip> Mips(uint32 asset) const noexcept;

    // 객체 하나를 더하고 뺀다. wanted는 그 객체가 원하는 mip 수(1–RenderMeshDistanceFieldMips)다.
    // 에셋은 객체들의 최댓값까지 올린다.
    void AddObject(uint32 asset, uint32 wanted) noexcept;
    void ChangeObject(uint32 asset, uint32 oldWanted, uint32 newWanted) noexcept;
    void RemoveObject(uint32 asset, uint32 wanted) noexcept;

    // 한 번의 갱신이다: 넘치는 mip을 놓고(에셋마다 하나), 가장 거친 mip과 다 읽은 mip을 넣고,
    // 읽기를 낸다. 직전에 올릴 brick이 남아 있으면 넣지 않는다. 오류: 할당 실패(상태는 일관되고
    // 다음 갱신이 이어 간다).
    Result<void> Update() noexcept;

    // 가장 거친 mip이 아직 없는 에셋의 객체는 이번 프레임에 표면 없이 합쳐진다고 적는다. 나중에
    // 올라오면 ResidentChange로 알린다. Update가 부르고, 같은 프레임에 Update 뒤 다른 장면의 객체를
    // 더했으면 그 뒤에 다시 부른다.
    void MarkMissedCoarsest() noexcept;

    // 놓은 행 가운데 끝난 것을 지운다(Update가 부른다. 거리장을 쓰지 않는 프레임에도 부른다).
    void CollectReleased() noexcept;

    // GPU 자원을 놓았다: 올라온 mip을 모두 지우고 진행 읽기를 Cancel한다. 메시 행은 남는다.
    void Reset() noexcept;

    // 올릴 brick이다. i번 brick의 byte는 UploadData()의 i ×
    // RenderMeshDistanceFieldBrickBytes부터이고 값은 atlas brick 번호다(한 목록에 같은 번호가 두 번
    // 오지 않는다).
    Span<const uint32> UploadBricks() const noexcept {
        return uploadBricks_.View();
    }

    Span<const uint8> UploadData() const noexcept {
        return uploadData_.View();
    }

    // GPU 표의 CPU 사본과, 마지막 MarkUploaded 뒤 바뀐 구간(칸 값은 원소, 에셋은 행)이다. 구간은
    // 겹칠 수 있다.
    Span<const uint32> Indirection() const noexcept {
        return indirection_.View();
    }

    Span<const ElementRange> DirtyIndirection() const noexcept {
        return dirtyIndirection_.View();
    }

    Span<const shader::ShaderFloat4> AssetRows() const noexcept {
        return assetRows_.View();
    }

    Span<const ElementRange> DirtyAssets() const noexcept {
        return dirtyAssets_.View();
    }

    // atlas가 가져야 할 깊이(brick 단위)다. 준 brick이 없으면 0이다.
    uint32 AtlasDepth() const noexcept {
        return MeshDistanceFieldAtlasDepth(atlas_.HighWaterBricks());
    }

    // 위의 것을 모두 GPU에 올렸다.
    void MarkUploaded() noexcept;

    // 올라온 mip의 기록이다(37.5c절 RDD19 — 이미 합친 전역 거리장을 다시 만드는 데 쓴다).
    // ResidentChangeCount는 지금까지의 수이고, number는 그보다 작고 마지막
    // MeshDistanceFieldResidentLogSize개 안이어야 한다. LastFirstMipChange는 firstMip인 마지막
    // 기록의 번호 + 1이다(없으면 0). 객체가 더해진 바로 다음 갱신에 올라온 가장 거친 mip과 빠진
    // mip은 기록하지 않는다.
    //
    // 사용 예:
    //   for (; seen < streaming.ResidentChangeCount(); ++seen) { streaming.ResidentChange(seen); }
    uint64 ResidentChangeCount() const noexcept {
        return residentChangeCount_;
    }

    MeshDistanceFieldResidentChange ResidentChange(uint64 number) const noexcept {
        return residentLog_[number % MeshDistanceFieldResidentLogSize];
    }

    uint64 LastFirstMipChange() const noexcept {
        return lastFirstMipChange_;
    }

    // 올라온 mip 수(거친 것부터 — 없는 행은 0)와 전체 상태다.
    uint32 ResidentMips(uint32 asset) const noexcept;
    MeshDistanceFieldStreamingStats Stats() const noexcept;

private:
    struct Asset;
    struct Read;

    Asset* FindAsset(uint32 asset) const noexcept;
    uint32 WantedMips(const Asset& asset) const noexcept;
    // 마지막에 올라온 mip 하나를 놓는다.
    void DropFinest(uint32 row, Asset& asset) noexcept;
    // 거친 것부터 센 mip 번호 resident번을 넣는다. 자리가 없으면 거짓이다.
    Result<bool> Install(uint32 row, Asset& asset, Span<const uint8> bytes) noexcept;
    Result<void> InstallCoarsest(uint32 row, Asset& asset) noexcept;
    Result<void> InstallRead(uint32 row, Asset& asset, uint64& uploaded) noexcept;
    Result<void> IssueRead(Asset& asset, uint32 mip) noexcept;
    void EncodeRow(uint32 row, const Asset& asset) noexcept;
    Result<void> MarkAssetDirty(uint32 row) noexcept;
    void ReportFailure(Asset& asset, uint32 mip, ErrorCode error) noexcept;
    void LogResident(uint32 row, bool firstMip) noexcept;
    bool IsRemovable(const Asset& asset) const noexcept;
    void RemoveRow(uint32 row) noexcept;

    Allocator* allocator_;
    MeshDistanceFieldStreamingSettings settings_;
    // 에셋 행과 다시 쓸 행 번호, 메시 index → 행, 모양 열쇠 → 나눠 쓸 행이다.
    Array<UniquePtr<Asset>> assets_;
    Array<uint32> freeRows_;
    Array<uint32> rowOfMesh_;
    HashMap<RenderMeshShapeKey, uint32> rowOfShape_;
    MeshDistanceFieldAtlasAllocator atlas_;
    ElementRangeAllocator indirectionRanges_;
    Array<uint32> indirection_;
    Array<shader::ShaderFloat4> assetRows_;
    Array<ElementRange> dirtyIndirection_;
    Array<ElementRange> dirtyAssets_;
    Array<uint32> uploadBricks_;
    Array<uint8> uploadData_;
    // 놓았지만 아직 남은 행 수와, 진행 읽기가 쓸 brick 수다.
    uint32 releasing_ = 0;
    uint32 pendingBricks_ = 0;
    bool noSpaceReported_ = false;
    MeshDistanceFieldResidentChange residentLog_[MeshDistanceFieldResidentLogSize];
    uint64 residentChangeCount_ = 0;
    uint64 lastFirstMipChange_ = 0;
};

} // namespace rocks::render
