#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <ShaderCore/ShaderParameterTypes.h>

// GPU Scene의 CPU 부분이다(Docs/Design/Renderer 22.7절, 21.7절 항목). 장면마다 하나이고 렌더러가
// 장면 적용 뒤 Update를 부른다. GPU 행은 장면 행과 따로 배정한다(작은 번호 먼저). 제거한 인스턴스의
// GPU 행은 해제 프레임과 함께 격리하고 해제 프레임 + 프레임 slot 수 이후에만 다시 준다(완료 기준
// (c)). 행이 없으면 인스턴스는 대기 목록(장면 행 순)에 들어가고 대기가 남은 프레임마다 Log Error다.
//
// 업로드: Update가 이번 프레임에 올릴 GPU 행(변경 행·이번에 배정된 행·해제한 행)의 항목을 GPU 행
// 순으로 채우고 이어진 행을 구간으로 묶는다. UploadGpuScene이 구간마다 Device::UpdateBuffer를
// 부른다.
//
// 사용 예(렌더 lane, 장면 적용 뒤):
//   if (auto updated = gpuScene.Update(scene, meshes, frame); !updated) { ... }
//   if (auto uploaded = render::UploadGpuScene(device, buffer, gpuScene); !uploaded) { ... }
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
namespace rocks::graphics {

class Device;

} // namespace rocks::graphics

namespace rocks::render {

class RenderMeshTable;
class RenderScene;

// GPU 행이 없다는 표지다.
inline constexpr uint32 NoGpuSceneRow = 0xFFFF'FFFFu;
// 설정 render.gpu_scene.max_instances의 기본값이다(46 MB — 22.7절 결정 RA4).
inline constexpr uint32 DefaultGpuSceneMaxInstances = 262144;

struct GpuSceneDesc {
    // GPU 행 수(인스턴스)다. 1 이상(0이면 Fatal).
    uint32 capacity = DefaultGpuSceneMaxInstances;
    // 렌더 lane 프레임 slot 수(격리 길이)다. MinFrameSlots–MaxFrameSlots(밖이면 Fatal).
    uint32 frameSlots = 0;
};

// 이어진 GPU 행 구간 하나다. 자료는 UploadData()의 [firstFloat4, firstFloat4 + rowCount × 11)이다.
struct GpuSceneUploadRange {
    uint32 firstRow = 0;
    uint32 rowCount = 0;
    usize firstFloat4 = 0;
};

class ROCKS_RENDERER_API GpuScene {
public:
    GpuScene(Allocator& allocator, const GpuSceneDesc& desc) noexcept;

    GpuScene(const GpuScene&) = delete;
    GpuScene& operator=(const GpuScene&) = delete;

    // 장면 적용 결과(RemovedRows·DirtyRows)를 반영한다. frame은 격리에 쓰는 프레임 번호다(1부터
    // 증가 — 22.7절은 lane 프레임 번호, lane에 붙기 전 RS0a2c는 렌더러 적용 번호). 필요한 용량을
    // 먼저 모두 확보한다. 오류: InvalidArgument(frame이 지난 번호 이하), 할당 실패(매핑은
    // 그대로이고 이번 프레임의 제거·변경 목록을 잃었으므로 다음 Update가 전체 행을 다시 맞춘다 —
    // 재동기화).
    Result<void> Update(const RenderScene& scene, const RenderMeshTable& meshes,
                        uint64 frame) noexcept;

    // 장면 행의 GPU 행이다(없으면 NoGpuSceneRow).
    uint32 GpuRowOf(uint32 sceneRow) const noexcept {
        return sceneRow < gpuRowOf_.Size() ? gpuRowOf_[sceneRow] : NoGpuSceneRow;
    }

    // Scene slot instanceCount다(배정된 GPU 행 최대 번호 + 1 — 한 번이라도 배정된 행의 최대).
    uint32 InstanceCount() const noexcept {
        return highWater_;
    }

    uint32 Capacity() const noexcept {
        return capacity_;
    }

    // GPU 행이 없어 기다리는 장면 행(오름차순)이다.
    Span<const uint32> WaitingRows() const noexcept {
        return waiting_.View();
    }

    // 격리 중인 GPU 행 수다(시험·진단).
    uint32 QuarantinedCount() const noexcept {
        return static_cast<uint32>(quarantine_.Size() - quarantineHead_);
    }

    // 다음 Update가 재동기화하는가(직전 Update 실패, 또는 직전 업로드 구간을 올리지 않음 —
    // 시험·진단).
    bool NeedsResync() const noexcept {
        return resync_ || !uploaded_;
    }

    // 이번 업로드 구간을 장치에 올렸다(UploadGpuScene이 부른다). 올리지 않고 다음 Update가 오면 그
    // 구간을 잃으므로 다음 Update가 전체 행을 다시 맞춘다(22.9.2절 개정 28).
    void MarkUploaded() noexcept {
        uploaded_ = true;
    }

    // 이번 Update의 업로드 구간(GPU 행 오름차순)과 자료다.
    Span<const GpuSceneUploadRange> UploadRanges() const noexcept {
        return ranges_.View();
    }

    Span<const shader::ShaderFloat4> UploadData() const noexcept {
        return data_.View();
    }

private:
    struct QuarantinedRow {
        uint32 row = 0;
        uint64 releasedFrame = 0;
    };

    void CompactQuarantine() noexcept;
    void ReleaseQuarantine(uint64 frame) noexcept;
    uint32 TakeFreeRow() noexcept;
    void Quarantine(uint32 gpuRow, uint64 frame) noexcept;
    void BuildUpload(const RenderScene& scene, const RenderMeshTable& meshes) noexcept;

    uint32 capacity_;
    uint32 frameSlots_;
    // 장면 행 → GPU 행이다.
    Array<uint32> gpuRowOf_;
    // GPU 행 → 장면 행이다(빈 행은 NoGpuSceneRow).
    Array<uint32> sceneRowOf_;
    // 다시 줄 수 있는 GPU 행(내림차순 — 끝이 가장 작다)과 아직 한 번도 주지 않은 첫 행이다.
    Array<uint32> free_;
    // 이번 프레임에 격리가 끝난 행(merge 전 정렬용)이다.
    Array<uint32> released_;
    uint32 nextUnused_ = 0;
    uint32 highWater_ = 0;
    // 격리(해제 프레임 순 — FIFO)다.
    Array<QuarantinedRow> quarantine_;
    usize quarantineHead_ = 0;
    Array<uint32> waiting_;
    // 이번 프레임 배정 후보(장면 행 순)다.
    Array<uint32> pending_;
    // 이번 프레임에 올릴 GPU 행과 해제 표시다(구간을 만들기 전 목록).
    Array<uint32> uploadRows_;
    Array<GpuSceneUploadRange> ranges_;
    Array<shader::ShaderFloat4> data_;
    uint64 lastFrame_ = 0;
    bool resync_ = false;
    // 마지막 Update의 업로드 구간을 올렸는가(처음은 올릴 것이 없다).
    bool uploaded_ = true;
};

// GPU Scene 항목 하나(float4 11개 — 21.7절)를 채운다. out은 GpuSceneInstanceFloat4Count개다.
ROCKS_RENDERER_API void PackGpuSceneEntry(const RenderScene& scene, uint32 sceneRow,
                                          const RenderMeshTable& meshes,
                                          shader::ShaderFloat4* out) noexcept;

// 업로드 구간마다 buffer에 Device::UpdateBuffer를 부르고 성공하면 scene.MarkUploaded()다(offset =
// 첫 행 × 11 × 16 byte). 오류: 장치 오류(앞 구간은 이미 올라갔다 — 표지를 세우지 않아 다음 Update가
// 전체를 다시 올린다).
ROCKS_RENDERER_API Result<void>
UploadGpuScene(graphics::Device& device, graphics::BufferHandle buffer, GpuScene& scene) noexcept;

} // namespace rocks::render
