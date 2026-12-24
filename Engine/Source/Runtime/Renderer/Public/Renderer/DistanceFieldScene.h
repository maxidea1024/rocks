#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/DirtyElementList.h>
#include <Renderer/ElementRangeAllocator.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

class GpuScene;
class MeshDistanceFieldStreaming;
class RenderScene;

// 거리장 객체가 없다는 마커다.
inline constexpr uint32 NoDistanceFieldObject = NumericLimits<uint32>::Max();
// 객체가 GPU Scene 행을 받지 못했다는 마커다(NoGpuSceneRow와 같다).
inline constexpr uint32 NoDistanceFieldGpuRow = NumericLimits<uint32>::Max();
// 넣는 객체의 최소 축 배율과 최대 경계 반지름(cm — 이상이면 뺀다)이다(UE).
inline constexpr double DistanceFieldMinObjectScale = 1.0e-4;
inline constexpr double DistanceFieldMaxObjectRadius = 100000.0;

// view 하나가 고운 mip을 원하는 범위다(UE DistanceFieldStreaming — 전역 거리장 clipmap의 반 크기).
// 원점이 중심이고 반 크기가 이만큼(cm)인 상자에 닿는 객체가 그 mip 수를 원한다.
struct DistanceFieldViewRange {
    Vec3d origin;
    double twoMipExtent = 20000.0;
    double threeMipExtent = 5000.0;
};

// 갱신 입력이다.
struct DistanceFieldSceneInput {
    // 이번 packet의 view다(capture view는 넣지 않는다). 없으면 원하는 mip 수가 그대로다.
    Span<const DistanceFieldViewRange> views;
    // 표면 넓힘의 배율이다(render.distance_fields.surface_expand).
    float surfaceExpand = 0.25f;
};

// 장면 하나의 거리장 객체 표다(Docs/Design/Renderer 37.5b절 3.3·3.4 — UE FDistanceFieldSceneData).
// 장면 적용의 변경 행으로 객체를 더하고 뺀다. 객체 번호는 빽빽하고, 빼면 마지막 객체가 그 자리로
// 온다.
//
// 사용 예(렌더 lane — GpuScene::Update 뒤):
//   (void)objects.Update(scene, gpuScene, streaming, input);
//   ... Rows()와 DirtyRows()를 올린다 ...
//   objects.MarkUploaded();
//   objects.Clear(streaming);        // 거리장을 끄거나 장면을 지울 때
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API DistanceFieldScene {
public:
    explicit DistanceFieldScene(Allocator& allocator) noexcept;
    DistanceFieldScene(const DistanceFieldScene&) = delete;
    DistanceFieldScene& operator=(const DistanceFieldScene&) = delete;

    // 장면의 마지막 적용을 반영한다. 직전 적용을 보지 못했거나(처음, 끈 동안, 실패 뒤) 배율이
    // 바뀌었으면 장면 전체를 다시 훑는다. 오류: 할당 실패(다음 갱신이 전체를 다시 훑는다).
    Result<void> Update(const RenderScene& scene, const GpuScene& gpuScene,
                        MeshDistanceFieldStreaming& streaming,
                        const DistanceFieldSceneInput& input) noexcept;

    // 객체를 모두 놓는다. 다음 Update가 전체를 다시 훑는다.
    void Clear(MeshDistanceFieldStreaming& streaming) noexcept;

    uint32 ObjectCount() const noexcept {
        return static_cast<uint32>(objects_.Size());
    }

    // 장면 행의 객체 번호다(없으면 NoDistanceFieldObject).
    uint32 ObjectOf(uint32 sceneRow) const noexcept {
        return sceneRow < objectOfRow_.Size() ? objectOfRow_[sceneRow] : NoDistanceFieldObject;
    }

    uint32 SceneRowOf(uint32 object) const noexcept {
        return objects_[object].sceneRow;
    }

    uint32 AssetOf(uint32 object) const noexcept {
        return objects_[object].asset;
    }

    uint32 WantedMipsOf(uint32 object) const noexcept {
        return objects_[object].wanted;
    }

    // GPU 표(객체마다 DistanceFieldObjectFloat4Count개)와, 마지막 MarkUploaded 뒤 바뀐 객체
    // 구간(오름차순, 겹치지 않음)이다.
    Span<const shader::ShaderFloat4> Rows() const noexcept {
        return rows_.View();
    }

    Span<const ElementRange> DirtyRows() const noexcept {
        return dirty_.Ranges();
    }

    // GPU Scene 행 → 객체 번호의 GPU 표(없으면 NoDistanceFieldObject)와, 마지막 MarkUploaded 뒤
    // 바뀐 행의 구간이다. GpuRowObjectsStale이 참이면 구간이 모자라므로 전체를 올려야 한다.
    Span<const uint32> GpuRowObjects() const noexcept {
        return objectOfGpuRow_.View();
    }

    Span<const ElementRange> DirtyGpuRowObjects() const noexcept {
        return dirtyGpuRows_.Ranges();
    }

    bool GpuRowObjectsStale() const noexcept {
        return gpuRowsStale_;
    }

    void MarkUploaded() noexcept;

    // 이번 Update에서 바뀐 자리의 world 상자다. 움직일 수 있는 객체와 아닌 객체를 나눈다. 전체를
    // 다시 훑었으면 EverythingChanged가 참이고 목록은 비어 있다.
    Span<const Box<double>> ModifiedStaticBounds() const noexcept {
        return modified_[0].View();
    }

    Span<const Box<double>> ModifiedMovingBounds() const noexcept {
        return modified_[1].View();
    }

    bool EverythingChanged() const noexcept {
        return everythingChanged_;
    }

    // 메시 거리장의 고운 mip이 올라온 객체의 world 상자다(37.5c절 RDD19). 가장 거친 mip이 늦게
    // 올라온 객체는 위의 바뀐 자리에 든다. 놓친 기록이 있으면 RefinedEverything이 참이고 목록은
    // 비어 있다.
    Span<const Box<double>> RefinedStaticBounds() const noexcept {
        return refined_[0].View();
    }

    Span<const Box<double>> RefinedMovingBounds() const noexcept {
        return refined_[1].View();
    }

    bool RefinedEverything() const noexcept {
        return refinedEverything_;
    }

private:
    struct Object {
        uint32 sceneRow = 0;
        // GPU Scene 행이다(아직 없으면 NoDistanceFieldGpuRow).
        uint32 gpuRow = NoDistanceFieldGpuRow;
        uint32 asset = 0;
        uint32 wanted = 1;
        bool moving = false;
        // GPU Scene 행을 아직 받지 못했다.
        bool waitsForGpuRow = false;
        // 전역 거리장에 들어가는가다(보이거나, 숨어도 간접 조명에 기여한다).
        bool composited = false;
        // 발광 표면이 광원 구실을 한다(전역 거리장이 작은 객체도 남긴다).
        bool emissive = false;
        // 같은 에셋을 쓰는 객체의 목록이다.
        uint32 previousOfAsset = NoDistanceFieldObject;
        uint32 nextOfAsset = NoDistanceFieldObject;
        // 마지막으로 바뀐 상자를 낸 때의 변환과 world 상자다.
        Mat4d localToWorld;
        Box<double> bounds;
    };

    Result<void> Refresh(const RenderScene& scene, const GpuScene& gpuScene,
                         MeshDistanceFieldStreaming& streaming,
                         const DistanceFieldSceneInput& input) noexcept;
    Result<void> UpdateRow(uint32 row, const RenderScene& scene, const GpuScene& gpuScene,
                           MeshDistanceFieldStreaming& streaming,
                           const DistanceFieldSceneInput& input) noexcept;
    Result<void> RemoveObject(uint32 object, MeshDistanceFieldStreaming& streaming) noexcept;
    // 객체를 GPU Scene 행의 표에 올린다. 오류: 할당 실패.
    Result<void> BindGpuRow(uint32 object, uint32 gpuRow) noexcept;
    Result<void> AddModified(bool moving, const Box<double>& bounds) noexcept;
    Result<void> ReserveAsset(uint32 asset) noexcept;
    void LinkAsset(uint32 object) noexcept;
    void UnlinkAsset(uint32 object) noexcept;
    // 새로 올라온 mip의 객체 상자를 낸다.
    Result<void> CollectRefined(const MeshDistanceFieldStreaming& streaming) noexcept;
    void SetWanted(Object& object, uint32 wanted, MeshDistanceFieldStreaming& streaming) noexcept;

    Array<Object> objects_;
    Array<uint32> objectOfRow_;
    Array<uint32> objectOfGpuRow_;
    DirtyElementList dirtyGpuRows_;
    Array<shader::ShaderFloat4> rows_;
    DirtyElementList dirty_;
    // 0은 움직이지 않는 객체, 1은 움직일 수 있는 객체다.
    Array<Box<double>> modified_[2];
    Array<Box<double>> refined_[2];
    // 에셋마다 그것을 쓰는 첫 객체다.
    Array<uint32> firstOfAsset_;
    // 이미 본 스트리밍 기록의 수다.
    uint64 seenResidentChanges_ = 0;
    uint64 appliedCount_ = 0;
    double viewDistanceScale_ = 1.0;
    float surfaceExpand_ = 0.0f;
    // 원하는 mip 수를 나눠 훑는 자리다.
    uint32 scanCursor_ = 0;
    uint32 waitingGpuRows_ = 0;
    bool synced_ = false;
    bool everythingChanged_ = false;
    bool refinedEverything_ = false;
    bool gpuRowsStale_ = true;
};

// 장면 행이 거리장에 들어가는가다(37.5b절 1·3.2 — 메시에 거리장이 있는지는 보지 않는다).
ROCKS_RENDERER_API bool IsDistanceFieldRow(const RenderScene& scene, uint32 row) noexcept;

// view들이 bounds인 객체에 원하는 mip 수(1–3)다.
ROCKS_RENDERER_API uint32 DistanceFieldWantedMips(
    const Box<double>& bounds, Span<const DistanceFieldViewRange> views) noexcept;

} // namespace rocks::render
