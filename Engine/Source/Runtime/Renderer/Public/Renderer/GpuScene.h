#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Graphics/DeviceTypes.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/RenderStaticLightingDesc.h>
#include <Renderer/VolumeLightmapLayout.h>
#include <ShaderCore/ShaderParameterTypes.h>

// GPU Scene의 CPU 부분이다(Docs/Design/Renderer 22.7절, 21.7절 항목). 장면마다 하나이고 렌더러가
// 장면 적용 뒤 Update를 부른다. GPU 행은 장면 행과 따로 배정한다(작은 번호 먼저). 제거한 인스턴스의
// GPU 행은 해제 프레임과 함께 격리하고 해제 프레임 + 프레임 slot 수 이후에만 다시 준다(완료 기준
// (c)). 행이 없으면 인스턴스는 대기 목록(장면 행 순)에 들어가고 대기가 남은 프레임마다 Log Error다.
//
// 라이트맵(30.6.3절 RS7e1)을 가진 인스턴스는 GPU 행을 하나 더 받아 라이트맵 자료를 둔다. 두 행은
// 함께 배정하고 함께 격리한다(둘 다 받을 수 없으면 기다린다). 인스턴스 항목이 라이트맵 행 번호를
// 갖는다.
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

class PolyteSectionTable;
class RenderMeshTable;
class RenderScene;

// GPU 행이 없다는 마커다.
inline constexpr uint32 NoGpuSceneRow = 0xFFFF'FFFFu;
// GPU 행 → 장면 행 값에서 바깥 행(장면 밖 테이블 — 45.2.3절 TNR1)을 가리키는 bit다(장면 행 번호는
// RenderIdIndexLimit 미만이라 겹치지 않는다).
inline constexpr uint32 ExternalGpuSceneRowBit = 0x8000'0000u;
// GPU 행 → 장면 행 값에서 라이트맵 행(30.6.3절 RS7e1)을 가리키는 bit다. 나머지 bit는 그 라이트맵을
// 쓰는 장면 행이다.
inline constexpr uint32 LightmapGpuSceneRowBit = 0x4000'0000u;
// 설정 render.gpu_scene.max_instances의 기본값이다(50 MB — 22.7절 결정 RA4).
inline constexpr uint32 DefaultGpuSceneMaxInstances = 262144;

struct GpuSceneDesc {
    // GPU 행 수(인스턴스)다. 1 이상(0이면 Fatal).
    uint32 capacity = DefaultGpuSceneMaxInstances;
    // 렌더 lane 프레임 slot 수(격리 길이)다. MinFrameSlots–MaxFrameSlots(밖이면 Fatal).
    uint32 frameSlots = 0;
};

// 장면 행이 아닌 GPU 행(바깥 행 — 45.2.3절 TNR1 지형)의 값이다. 이전 변환은 현재와 같다(정적 —
// 바꾼 프레임은 teleport).
struct GpuSceneExternalEntry {
    // local → world 행렬(행 벡터 p · M, cm)이다.
    Mat4d localToWorld = Mat4d::Identity();
    // actor world 위치(cm)다.
    Vec3d actorWorldPosition;
    // local bounds(머티리얼 object bounds 공급 — 21.6.1절)다.
    RenderLocalBounds localBounds;
    // Stationary directional의 정적 그림자를 볼륨 라이트맵에서 한 점으로
    // 읽는가다(Renderer 30.6.10절 — RenderInstanceSingleSampleStationaryShadow와 같은 뜻).
    bool singleSampleStationaryShadow = false;
    // 편집 선택 표시(RenderInstanceEditorSelectionMask 안의 비트 — 45.2.13절)다.
    uint32 editorFlags = 0;
};

// 이어진 GPU 행 구간 하나다. 자료는 UploadData()의 [firstFloat4, firstFloat4 + rowCount × 12)이다.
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
    // 재동기화). sections는 이 장면의 Polyte 섹션 상태 표다(이번 프레임의 갱신을 마친 것 — 없으면
    // 항목에 0을 적는다).
    Result<void> Update(const RenderScene& scene, const RenderMeshTable& meshes, uint64 frame,
                        const PolyteSectionTable* sections = nullptr) noexcept;

    // 다음 Update가 전체 행을 다시 맞추게 한다. 장면 적용 뒤 Update에 이르지 못한 프레임에
    // 부른다(그 프레임의 제거·변경 목록을 잃는다).
    void RequestResync() noexcept {
        resync_ = true;
    }

    // 장면 밖 테이블(지형 — 45.2.3절 TNR1)의 GPU 행을 잡는다. 같은 GPU 배열·같은 항목 모양이고 다음
    // Update가 올린다. 장면 행처럼 놓은 행은 격리 뒤에만 다시 준다. 오류: 값이 유한하지 않음
    // InvalidArgument, GPU 행이 모자람 CapacityExceeded(호출자가 다음 프레임에 다시 잡는다), 할당
    // 실패(모두 그대로).
    //
    // 사용 예(렌더 lane — 지형 테이블 적용):
    //   auto row = gpuScene.AcquireExternalRow(entry);           // 추가
    //   gpuScene.UpdateExternalRow(row.Value(), changed);        // 값 교체
    //   gpuScene.ReleaseExternalRow(row.Value());                // 제거(다음 Update가 격리)
    Result<uint32> AcquireExternalRow(const GpuSceneExternalEntry& entry) noexcept;

    // 바깥 행 값을 바꾼다(다음 Update가 올린다). 오류: 잡은 바깥 행이 아님 InvalidArgument(놓은 행
    // 포함), 값이 유한하지 않음 InvalidArgument, 할당 실패(그대로).
    Result<void> UpdateExternalRow(uint32 row, const GpuSceneExternalEntry& entry) noexcept;

    // 바깥 행을 놓는다(다음 Update가 해제 표시를 올리고 격리한다). 잡은 바깥 행이 아니면
    // 무동작이다. 할당이 필요 없다(Acquire가 자리를 확보했다).
    void ReleaseExternalRow(uint32 row) noexcept;

    // 잡은 바깥 행 수다(시험·진단).
    uint32 ExternalRowCount() const noexcept {
        return externalLive_;
    }

    // 장면 행의 GPU 행이다(없으면 NoGpuSceneRow).
    uint32 GpuRowOf(uint32 sceneRow) const noexcept {
        return sceneRow < gpuRowOf_.Size() ? gpuRowOf_[sceneRow] : NoGpuSceneRow;
    }

    // 장면 행의 라이트맵 GPU 행이다(라이트맵이 없거나 기다리는 행이면 NoGpuSceneRow).
    uint32 LightmapRowOf(uint32 sceneRow) const noexcept {
        return sceneRow < lightmapRowOf_.Size() ? lightmapRowOf_[sceneRow] : NoGpuSceneRow;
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
    // 장면 행이 가진 GPU 행(인스턴스와 라이트맵)을 모두 격리한다.
    void QuarantineSceneRow(uint32 sceneRow, uint64 frame) noexcept;
    // 새 GPU 행 count개를 지금 모두 줄 수 있는가다.
    bool HasFreeRows(uint32 count) const noexcept;
    // GPU 행을 받아 value(장면 행 값)를 적고 올릴 행에 넣는다(HasFreeRows가 참일 때만 부른다).
    uint32 AssignRow(uint32 value) noexcept;
    void BuildUpload(const RenderScene& scene, const RenderMeshTable& meshes,
                     const PolyteSectionTable* sections) noexcept;

    // 바깥 행 하나다(sceneRowOf_ 값 ExternalGpuSceneRowBit | 번호가 가리킨다).
    struct ExternalRow {
        GpuSceneExternalEntry entry;
        uint32 gpuRow = NoGpuSceneRow;
        bool live = false;
    };

    // sceneRowOf_ 값이 라이트맵 행이면 그 장면 행, 아니면 NoGpuSceneRow다.
    static uint32 LightmapSceneRow(uint32 value) noexcept;
    // sceneRowOf_ 값이 바깥 행이면 그 번호, 아니면 NoGpuSceneRow다.
    uint32 ExternalIndexOf(uint32 gpuRow) const noexcept;
    // gpuRow가 번호 index의 잡힌 바깥 행인가다.
    bool IsLiveExternal(uint32 gpuRow, uint32 index) const noexcept;

    uint32 capacity_;
    uint32 frameSlots_;
    // 장면 행 → GPU 행이다.
    Array<uint32> gpuRowOf_;
    // 장면 행 → 라이트맵 GPU 행이다.
    Array<uint32> lightmapRowOf_;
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
    // 바깥 행(45.2.3절 TNR1)과 다시 쓸 번호, 다음 Update가 올릴 GPU 행·격리할 GPU 행이다.
    Array<ExternalRow> externals_;
    Array<uint32> freeExternals_;
    Array<uint32> externalDirty_;
    Array<uint32> externalReleases_;
    uint32 externalLive_ = 0;
    uint64 lastFrame_ = 0;
    bool resync_ = false;
    // 마지막 Update의 업로드 구간을 올렸는가(처음은 올릴 것이 없다).
    bool uploaded_ = true;
};

// 행을 Polyte로 그릴 수 있으면 그 메시의 PolytePageStreaming 행이고, 아니면 NoPolyteMesh다. 메시,
// 인스턴스 플래그, 머티리얼 구성만 본다(Docs/Design/Polyte 1.3절 1·3·5).
ROCKS_RENDERER_API uint32 PolyteRowOf(const RenderScene& scene, uint32 sceneRow,
                                      const RenderMeshTable& meshes) noexcept;

// GPU Scene 항목 하나(float4 12개 — 21.7절)를 채운다. out은 GpuSceneInstanceFloat4Count개다.
// 라이트맵 행 번호는 GpuScene이 뒤에 적는다(여기서는 없음 0이다).
ROCKS_RENDERER_API void PackGpuSceneEntry(const RenderScene& scene, uint32 sceneRow,
                                          const RenderMeshTable& meshes, shader::ShaderFloat4* out,
                                          const PolyteSectionTable* sections = nullptr) noexcept;

// 라이트맵 행 하나(30.6.3절 RS7e1)를 채운다. atlas는 그 인스턴스가 쓰는 atlas이고 out은
// GpuSceneInstanceFloat4Count개다.
ROCKS_RENDERER_API void PackGpuSceneLightmapRow(const RenderStaticLightingDesc& lighting,
                                                const RenderLightmapAtlasDesc& atlas,
                                                shader::ShaderFloat4* out) noexcept;

// 볼륨 라이트맵 행 하나(30.6.10절 RS7e4)를 채운다. bounds는 켜진 바탕의 범위, layout은 비어 있지
// 않은 배치이고 out은 GpuSceneInstanceFloat4Count개다.
ROCKS_RENDERER_API void PackGpuSceneVolumeLightmapRow(const Box<double>& bounds,
                                                      const VolumeLightmapLayout& layout,
                                                      shader::ShaderFloat4* out) noexcept;

// 업로드 구간마다 buffer에 Device::UpdateBuffer를 부르고 성공하면 scene.MarkUploaded()다(offset =
// 첫 행 × 12 × 16 byte). 오류: 장치 오류(앞 구간은 이미 올라갔다 — 마커를 세우지 않아 다음 Update가
// 전체를 다시 올린다).
ROCKS_RENDERER_API Result<void>
UploadGpuScene(graphics::Device& device, graphics::BufferHandle buffer, GpuScene& scene) noexcept;

} // namespace rocks::render
