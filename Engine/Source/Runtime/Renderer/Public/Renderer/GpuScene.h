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
#include <Renderer/GpuInstanceGroups.h>
#include <Renderer/RowCustomPrimitiveData.h>
#include <Renderer/GpuRowRanges.h>
#include <RenderData/RenderStaticLightingDesc.h>
#include <Renderer/VolumeLightmapLayout.h>
#include <ShaderCore/ShaderParameterTypes.h>

// GPU Scene의 CPU 부분이다(Docs/Design/Renderer 22.7절, 21.7절 항목). 장면마다 하나이고 렌더러가
// 장면 적용 뒤 Update를 부른다. GPU 행은 장면 행과 따로 배정한다(작은 번호 먼저). 제거한 인스턴스의
// GPU 행은 해제 프레임과 함께 격리하고 해제 프레임 + 프레임 slot 수 이후에만 다시 준다(완료 기준
// (c)). 인스턴스 묶음은 이어진 행을 갖는다(55.4절 — 행 = 첫 행 + 자리).
//
// 용량: 128K 행으로 시작하고 모자라면 는다. 장치 버퍼가 아직 없으면(SetBufferRows를 부른 적이 없다)
// 바로 늘고, 있으면 WantedRows로 알린다: 렌더러가 그 크기의 새 버퍼를 만들어 SetBufferRows로 알리면
// 다음 Update가 용량을 올린다. 렌더러는 그 Update의 업로드 앞에 옛 버퍼의 행을 새 버퍼로 GPU에서
// 복사한다. 그래서 바뀐 행만 올린다. 행이 없는 인스턴스는 대기 목록(장면 행 순)에
// 있고 다음 Update가 다시 잡는다. 더 늘릴 수 없으면 Log Error다(필요한 수가 바뀔 때마다 한 번).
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

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::render {

class PolyteSectionTable;
class RenderInstanceGroup;
class RenderMeshTable;
class RenderScene;
enum class RenderInstanceKind : uint8;

// GPU 행이 없다는 마커다.
inline constexpr uint32 NoGpuSceneRow = 0xFFFF'FFFFu;
// GPU 행 → 장면 행 값에서 바깥 행(장면 밖 테이블 — 45.2.3절 TNR1)을 가리키는 bit다(장면 행 번호는
// RenderIdIndexLimit 미만이라 겹치지 않는다).
inline constexpr uint32 ExternalGpuSceneRowBit = 0x8000'0000u;
// 설정 render.gpu_scene.max_instances의 기본값이다. 버퍼는 필요한 만큼만 커진다(55.4절).
inline constexpr uint32 DefaultGpuSceneMaxInstances = 2097152;
// 버퍼의 처음 행 수이자 늘리는 단위다(24 MB).
inline constexpr uint32 GpuSceneGrowthRows = 131072;

struct GpuSceneDesc {
    // GPU 행 수(인스턴스)의 상한이다. 1 이상(0이면 Fatal).
    uint32 capacity = DefaultGpuSceneMaxInstances;
    // 렌더 lane 프레임 slot 수(격리 길이)다. MinFrameSlots–MaxFrameSlots(밖이면 Fatal).
    uint32 frameSlots = 0;
    // 장치가 버퍼 하나에 허용하는 원소(float4) 수다. 0이면 모른다(장치 없는 시험).
    uint32 maxBufferElements = 0;
    // 처음 행 수이자 늘리는 단위다. 1 이상(0이면 Fatal). 시험이 작은 수로 늘리는 길을 본다.
    uint32 growthRows = GpuSceneGrowthRows;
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
    // WPO의 최대 변위(cm)다. 정점의 이동을 이 값에서 자르고, GPU가 그릴지 볼 때 상자를 이만큼
    // 넓힌다(Docs/Design/VirtualShadows 5.5절). 0이면 자르지 않는다.
    float worldOffsetExtent = 0.0f;
    // custom primitive data다(58장). GpuScene이 복사한다. 이전 프레임의 값도 이 값이다.
    Span<const float> customPrimitiveData;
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
    // InvalidArgument, GPU 행이 모자라 버퍼가 늘기를 기다림 NotReady, 더 늘릴 수 없음
    // CapacityExceeded(둘 다 호출자가 다음 프레임에 다시 잡는다), 할당 실패(모두 그대로).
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

    // 행이 많을 때 항목 채우기를 나눠 할 scheduler다(없으면 호출 스레드가 모두 한다).
    void SetScheduler(WorkerScheduler* scheduler) noexcept {
        scheduler_ = scheduler;
    }

    // 장면 행의 GPU 행이다(없으면 NoGpuSceneRow). 인스턴스 묶음은 행 하나가 아니므로 늘
    // NoGpuSceneRow다 — GroupRowsOf를 쓴다.
    uint32 GpuRowOf(uint32 sceneRow) const noexcept {
        return sceneRow < gpuRowOf_.Size() ? gpuRowOf_[sceneRow] : NoGpuSceneRow;
    }

    // 장면 행의 라이트맵 GPU 행이다(30.6.3절). 인스턴스 행의 바로 다음이다. 라이트맵이 없지만 굽기
    // 전 해상도가 있으면 그 값의 행이다. 둘 다 없거나 기다리는 행이면 NoGpuSceneRow다. 메시를 바꿔
    // 둘 다 없어진 행은 자리를 그대로 두므로 옛 번호가 남는다.
    uint32 LightmapRowOf(uint32 sceneRow) const noexcept {
        return InstanceRowCount(sceneRow) == 2 ? gpuRowOf_[sceneRow] + 1 : NoGpuSceneRow;
    }

    // 인스턴스 묶음의 GPU 행이다. 자리 slot의 행은 first + slot이고, count를 넘은 자리는 아직 행이
    // 없다(버퍼가 늘기를 기다린다). 묶음이 아니거나 행이 없으면 길이 0이다.
    ElementRange GroupRowsOf(uint32 sceneRow) const noexcept {
        const GpuInstanceGroupRows* group = groups_.Find(sceneRow);
        return group != nullptr ? group->rows : ElementRange{};
    }

    // 그 행의 모든 인스턴스가 GPU 행을 가졌는가다. 거짓이면 일부나 전부가 아직 그려지지 않는다.
    // 그런 프레임의 그림을 캐시에 담으면 나중에 나타난 것이 빠진다. sceneRow는 살아 있는 행이다.
    bool HasAllRows(const RenderScene& scene, uint32 sceneRow) const noexcept;

    // 묶음 테이블이다(InstanceGroupData와 InstanceCustomData).
    const GpuInstanceGroups& Groups() const noexcept {
        return groups_;
    }

    // 렌더러가 테이블을 올린 뒤 MarkValuesUploaded·MarkCustomUploaded를 부르는 데 쓴다.
    GpuInstanceGroups& Groups() noexcept {
        return groups_;
    }

    // Scene slot instanceCount다(배정된 GPU 행 최대 번호 + 1 — 한 번이라도 배정된 행의 최대).
    uint32 InstanceCount() const noexcept {
        return rows_.HighWater();
    }

    // 지금 쓰는 행 수다. 이번 프레임의 버퍼는 이만큼 커야 한다.
    uint32 Capacity() const noexcept {
        return rows_.Capacity();
    }

    // 원하는 버퍼 행 수다. Capacity()보다 크면 렌더러가 이 크기의 버퍼를 만들고 SetBufferRows를
    // 부른다.
    //
    // 사용 예(이번 프레임의 행을 옛 버퍼에 올린 뒤):
    //   if (gpuScene.WantedRows() > gpuScene.Capacity()) {
    //       ... 버퍼를 만든다 → 성공: SetBufferRows(rows), 실패: NoteGrowthFailed() ...
    //   }
    uint32 WantedRows() const noexcept {
        return CanGrow() ? wantedRows_ : rows_.Capacity();
    }

    // 준비한 가장 큰 버퍼의 행 수다. 다음 Update부터 그만큼 쓴다. Capacity()가 커진 뒤의 첫
    // 업로드보다 먼저 옛 버퍼의 행을 모두 새 버퍼에 옮겨야 한다(모든 행을 다시 올리지 않는다).
    // 옮기지 못했으면 그 업로드를 하지 않거나 RequestResync를 부른다.
    void SetBufferRows(uint32 rows) noexcept {
        bufferRows_ = rows > bufferRows_ ? rows : bufferRows_;
    }

    // 새 버퍼를 만들지 못했다. 64 프레임 뒤에 WantedRows가 다시 커진다.
    void NoteGrowthFailed() noexcept {
        growthRetryFrame_ = lastFrame_ + GrowthRetryFrames;
    }

    // 행이 모자랄 때 버퍼가 늘 수 있는가다. 거짓이면 기다리는 인스턴스는 다른 것이 빠져야 그려진다.
    bool CanGrow() const noexcept {
        return rows_.Capacity() < maxRows_ && lastFrame_ >= growthRetryFrame_;
    }

    // GPU 행이 모자라 기다리는 장면 행(오름차순)이다. 자리가 늘어 더 큰 구간을 기다리는 묶음도
    // 있다(옛 구간으로 그리는 중이다).
    Span<const uint32> WaitingRows() const noexcept {
        return waiting_.View();
    }

    // 격리 중인 GPU 행 수다(시험·진단).
    uint32 QuarantinedCount() const noexcept {
        return rows_.HeldCount();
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
    static constexpr uint64 GrowthRetryFrames = 64;

    struct TouchedRow {
        uint32 sceneRow = 0;
        // 장면이 바뀌었다고 알린 행인가다(거짓이면 기다리던 행이다).
        bool isDirty = false;
    };

    // 한 Update가 쓸 자리 수의 상한이다.
    struct UpdateBounds {
        GpuInstanceGroups::UpdateBounds groups;
        // 줄 구간 수와 행 수, 놓을 구간 수다.
        usize takes = 0;
        uint64 takenRows = 0;
        usize releases = 0;
        // 올릴 구간 수와 행 수다.
        usize spans = 0;
        uint64 uploadRows = 0;
    };

    // 바깥 행 하나다(sceneRowOf_ 값 ExternalGpuSceneRowBit | 번호가 가리킨다).
    struct ExternalRow {
        // customPrimitiveData는 비어 있다(primitiveData가 사본이다).
        GpuSceneExternalEntry entry;
        uint32 gpuRow = NoGpuSceneRow;
        bool live = false;
        RowCustomPrimitiveData primitiveData;
        // primitiveData가 놓인 원소다. 놓은 번호의 것은 다음 Update가 돌려주거나 새 주인이 이어
        // 쓴다.
        ElementRange primitiveDataElements;
    };

    void AdoptBufferRows() noexcept;
    uint32 GrownRows(uint64 needed) const noexcept;
    // 이어진 count행을 줄 수 있게 한다. 버퍼가 아직 없으면 용량을 늘린다.
    bool MakeRoom(uint32 count) noexcept;
    uint32 TakeRows(uint32 count, uint32 owner) noexcept;
    void Quarantine(const ElementRange& range, uint64 frame) noexcept;
    void ReleaseSceneRow(uint32 sceneRow, uint64 frame) noexcept;
    Result<void> CollectTouched(const RenderScene& scene) noexcept;
    UpdateBounds BoundsOf(const RenderScene& scene) const noexcept;
    Result<void> Reserve(const RenderScene& scene, const UpdateBounds& bounds) noexcept;
    bool HoldsGroup(const RenderInstanceGroup& group, const GpuInstanceGroupRows& held,
                    uint64 frame) const noexcept;
    void ResyncRows(const RenderScene& scene, uint64 frame) noexcept;
    // 가진 GPU 행을 놓고 다시 잡는가다. 자리가 남는 행은 전체를 다시 맞출 때만 줄인다.
    bool MustMoveInstance(uint32 held, uint32 needed) const noexcept;
    void PlaceInstance(const RenderScene& scene, uint32 sceneRow, bool isDirty,
                       uint64 frame) noexcept;
    void PlaceGroup(const RenderScene& scene, uint32 sceneRow, uint64 frame) noexcept;
    // 장면 행의 custom primitive data를 놓고 채운다(58.3절). 행을 다시 올려야 하면 참이다. 테이블이
    // 가득 차면 행은 있는 자리만큼의 값으로 그리고 다음 Update가 다시 본다.
    bool PlacePrimitiveData(const RenderScene& scene, uint32 sceneRow, uint64 frame) noexcept;
    void PlaceExternalRow(ExternalRow& external, uint64 frame) noexcept;
    void SetExternalEntry(ExternalRow& external, const GpuSceneExternalEntry& entry) noexcept;
    // 값의 자리를 받지 못한 바깥 행을 이번 Update가 다시 보게 한다.
    void ListWaitingExternals() noexcept;
    // 행을 다음 Update가 다시 보게 한다(PlaceInstance와 PlaceGroup이 행 순서로 부른다).
    void WaitFor(uint32 sceneRow) noexcept;
    // custom primitive data가 놓인 원소다(없으면 길이 0).
    ElementRange PrimitiveDataOf(uint32 sceneRow) const noexcept;
    void PlanGrowth() noexcept;
    void ReportShortage() noexcept;
    void BuildUpload(const RenderScene& scene, const RenderMeshTable& meshes,
                     const PolyteSectionTable* sections) noexcept;
    void PackRows(const RenderScene& scene, const RenderMeshTable& meshes,
                  const PolyteSectionTable* sections, uint32 firstRow, uint32 count,
                  shader::ShaderFloat4* out) const noexcept;

    // 묶음이 아닌 장면 행이 가진 GPU 행 수다. 라이트맵 행이나 굽기 전 라이트맵 행이 있으면 2이고,
    // 행이 없으면 0이다.
    uint32 InstanceRowCount(uint32 sceneRow) const noexcept;
    // sceneRowOf_ 값이 바깥 행이면 그 번호, 아니면 NoGpuSceneRow다.
    uint32 ExternalIndexOf(uint32 gpuRow) const noexcept;
    // gpuRow가 번호 index의 잡힌 바깥 행인가다.
    bool IsLiveExternal(uint32 gpuRow, uint32 index) const noexcept;

    Allocator* allocator_;
    WorkerScheduler* scheduler_ = nullptr;
    // GPU 행 수의 상한이다(설정과 장치 가운데 작은 쪽).
    uint32 maxRows_;
    uint32 growthRows_;
    // 렌더러가 준비한 버퍼의 행 수다. 0이면 아직 버퍼가 없다.
    uint32 bufferRows_ = 0;
    uint32 wantedRows_ = 0;
    uint64 growthRetryFrame_ = 0;
    GpuRowRanges rows_;
    // 장면 행 → GPU 행이다(묶음은 NoGpuSceneRow).
    Array<uint32> gpuRowOf_;
    // GPU 행 → 장면 행이다(빈 행은 NoGpuSceneRow). 묶음의 행은 모두 그 묶음의 장면 행이고, 라이트맵
    // 행은 그 라이트맵을 쓰는 장면 행이다.
    Array<uint32> sceneRowOf_;
    GpuInstanceGroups groups_;
    // 장면 행마다 custom primitive data가 놓인 원소다(없으면 길이 0 — 58.3절).
    Array<ElementRange> primitiveData_;
    Array<uint32> waiting_;
    // 이번 Update가 보는 살아 있는 장면 행이다(오름차순, 중복 없음).
    Array<TouchedRow> touched_;
    // 기다리는 것이 받지 못한 행 수와, 마지막으로 Error에 쓴 값이다.
    uint64 missingRows_ = 0;
    uint64 reportedMissingRows_ = 0;
    // missingRows_ 가운데 상한보다 커서 버퍼를 늘려도 들어가지 않는 묶음의 몫이다.
    uint64 oversizedRows_ = 0;
    // 지난 Update 뒤 바깥 행이 받지 못한 행 수다.
    uint64 externalMissingRows_ = 0;
    // 묶음 번호나 custom data가 모자라 기다리는 묶음이나 스플라인 메시, 값이 모자란 행이 있다.
    bool groupTablesFull_ = false;
    bool groupTablesReported_ = false;
    // 이번 프레임에 올릴 GPU 행이다.
    Array<ElementRange> uploadSpans_;
    Array<GpuSceneUploadRange> ranges_;
    Array<shader::ShaderFloat4> data_;
    // 바깥 행(45.2.3절 TNR1)과 다시 쓸 번호, 다음 Update가 올릴 GPU 행·격리할 GPU 행이다.
    Array<ExternalRow> externals_;
    Array<uint32> freeExternals_;
    Array<uint32> externalDirty_;
    Array<uint32> externalReleases_;
    uint32 externalLive_ = 0;
    // custom primitive data의 자리를 받지 못한 바깥 행이 있다.
    bool externalDataWaits_ = false;
    uint64 lastFrame_ = 0;
    bool resync_ = false;
    // 마지막 Update의 업로드 구간을 올렸는가(처음은 올릴 것이 없다).
    bool uploaded_ = true;
};

// Polyte로 그릴 수 있는 종류인가다: 입자가 아닌 메시(정적, 묶음, 스킨, 스플라인)다.
ROCKS_RENDERER_API bool IsPolyteKind(RenderInstanceKind kind) noexcept;

// 행을 Polyte로 그릴 수 있으면 그 메시의 PolytePageStreaming 행이고, 아니면 NoPolyteMesh다. 메시,
// 인스턴스 플래그, 머티리얼 구성만 본다(Docs/Design/Polyte 1.3절 1·3·5).
ROCKS_RENDERER_API uint32 PolyteRowOf(const RenderScene& scene, uint32 sceneRow,
                                      const RenderMeshTable& meshes) noexcept;

// 장면 행 하나의 GPU Scene 항목(float4 13개 — 21.7절)을 채운다(인스턴스 묶음은 빼고). out은
// GpuSceneInstanceFloat4Count개다. splineElement는 스플라인 메시의 곡선이 놓인 자리다
// (GpuInstanceGroups::SplineElementOf — 56.3절). primitiveData는 custom primitive data가 놓인
// 원소다 (지금 값과 이전 값이 반씩 — 58.3절).
ROCKS_RENDERER_API void PackGpuSceneEntry(const RenderScene& scene, uint32 sceneRow,
                                          const RenderMeshTable& meshes, shader::ShaderFloat4* out,
                                          const PolyteSectionTable* sections = nullptr,
                                          uint32 splineElement = NoSplineMeshElement,
                                          const ElementRange& primitiveData = {}) noexcept;

// 라이트맵 행 하나(30.6.3절 RS7e1)를 채운다. atlas는 그 인스턴스가 쓰는 atlas이고 out은
// GpuSceneInstanceFloat4Count개다.
ROCKS_RENDERER_API void PackGpuSceneLightmapRow(const RenderStaticLightingDesc& lighting,
                                                const RenderLightmapAtlasDesc& atlas,
                                                shader::ShaderFloat4* out) noexcept;

// 굽기 전 라이트맵 행 하나(Ignis 14.19.3절 — 밀도 보기만 읽는다)를 채운다. lightmap은 해상도가 0이
// 아닌 값이고 out은 GpuSceneInstanceFloat4Count개다.
ROCKS_RENDERER_API void PackGpuSceneUnbuiltLightmapRow(const RenderUnbuiltLightmapDesc& lightmap,
                                                       shader::ShaderFloat4* out) noexcept;

// 볼륨 라이트맵 행 하나(30.6.10절 RS7e4)를 채운다. grid는 켜진 바탕의 격자, layout은 비어 있지
// 않은 배치이고 out은 GpuSceneInstanceFloat4Count개다.
ROCKS_RENDERER_API void PackGpuSceneVolumeLightmapRow(const VolumeLightmapGrid& grid,
                                                      const VolumeLightmapLayout& layout,
                                                      shader::ShaderFloat4* out) noexcept;

// 업로드 구간마다 buffer에 Device::UpdateBuffer를 부르고 성공하면 scene.MarkUploaded()다(offset =
// 첫 행 × 12 × 16 byte). 오류: 장치 오류(앞 구간은 이미 올라갔다 — 마커를 세우지 않아 다음 Update가
// 전체를 다시 올린다).
ROCKS_RENDERER_API Result<void>
UploadGpuScene(graphics::Device& device, graphics::BufferHandle buffer, GpuScene& scene) noexcept;

} // namespace rocks::render
