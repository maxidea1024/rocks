#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/GpuRowRanges.h>
#include <Renderer/SceneTableBuffer.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

class RenderInstanceGroup;
class RenderScene;
class RowCustomPrimitiveData;
struct RenderInstanceGroupValues;

// 스플라인 메시 값이 없는 행의 SplineElementOf다.
inline constexpr uint32 NoSplineMeshElement = 0xFFFF'FFFFu;

// 셰이더가 읽는 거리 값(InstanceGroupDistanceFloat4 — Docs/Design/Renderer 55.4절)이다: x fade 시작
// 거리, y fade 기울기, z 최소 거리의 제곱, w 끝 거리의 제곱. scale은 장면의 거리 배율이고 이미
// 곱해 돌려준다. 끝 거리가 없으면 넷이 모두 0이다.
ROCKS_RENDERER_API shader::ShaderFloat4
InstanceGroupDistances(const RenderInstanceGroupValues& values, double scale) noexcept;

// 카메라에서 bounds 중심까지의 거리 제곱(cm²)이 distances(InstanceGroupDistances의 값) 안인가다.
// 셰이더의 InstanceInDrawDistance와 같은 판정이다.
ROCKS_RENDERER_API bool IsInstanceInDrawDistance(const shader::ShaderFloat4& distances,
                                                 double distanceSquared) noexcept;

// 묶음 하나가 GPU Scene에서 차지한 자리다.
struct GpuInstanceGroupRows {
    // GPU Scene 행이다. 행 = rows.first + 자리다.
    ElementRange rows;
    // InstanceCustomData의 원소(float4)다. custom data가 없으면 길이 0이다.
    ElementRange custom;
    // 자리마다의 custom float 수와 원소 수다.
    uint32 customDataCount = 0;
    uint32 elementsPerSlot = 0;
    // InstanceGroupData의 번호다.
    uint32 number = 0;
};

// 인스턴스 묶음마다의 GPU 테이블 둘이다(Docs/Design/Renderer 55.4절): 묶음 값 InstanceGroupData와
// 자리마다의 InstanceCustomData. 스플라인 메시의 곡선(56.3절)과 물체의 custom primitive data
// (58.3절)도 InstanceCustomData에 둔다. GPU Scene 행을 나눠 주는 일은 GpuScene이 하고, 이 클래스는
// 묶음이 어디에 있는지와 두 테이블의 CPU 내용을 갖는다. 놓은 번호와 custom data 구간은 프레임 slot
// 수만큼 격리한다.
//
// GpuScene만 고친다. 다른 곳은 GpuScene::Groups()로 읽는다.
//   const GpuInstanceGroupRows* rows = gpuScene.Groups().Find(sceneRow);
//   if (rows != nullptr && slot < rows->rows.count) { const uint32 gpuRow = rows->rows.first +
//   slot;
//   }
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
class ROCKS_RENDERER_API GpuInstanceGroups {
public:
    // 한 갱신이 쓸 자리 수의 상한이다.
    struct UpdateBounds {
        // 새로 자리를 잡는 묶음 수(옮기는 묶음 포함)와 그 custom 원소 수의 합이다.
        usize placed = 0;
        usize customElements = 0;
        // 놓을 묶음 수다(옮기는 묶음 포함).
        usize removed = 0;
        // 새로 자리를 잡는 스플라인 메시 수와 놓을 수다.
        usize splinesPlaced = 0;
        usize splinesRemoved = 0;
        // 새로 자리를 잡는 custom primitive data의 수와 원소 수의 합, 놓을 수다.
        usize primitiveDataPlaced = 0;
        usize primitiveDataElements = 0;
        usize primitiveDataRemoved = 0;
        // WriteValues, WriteCustom, WriteSpline, WritePrimitiveData를 부를 횟수의 합이다.
        usize writes = 0;
    };

    // elementLimit은 테이블 하나의 원소(float4) 수 상한이다.
    GpuInstanceGroups(Allocator& allocator, uint32 elementLimit, uint32 frameSlots) noexcept;

    // 다음 갱신이 할당하지 않게 한다. 오류: 할당 실패(그대로).
    Result<void> Reserve(usize sceneRows, const UpdateBounds& bounds) noexcept;

    // 갱신을 시작한다: 장면 행 수를 맞추고 격리가 끝난 번호와 구간을 돌려준다.
    void Begin(usize sceneRows, uint64 frame) noexcept;

    // 갱신을 끝낸다: 바뀐 구간을 합친다.
    void Finish() noexcept;

    // 장면 행의 묶음이 차지한 자리다(없으면 nullptr). 다음 갱신까지 쓸 수 있다.
    const GpuInstanceGroupRows* Find(uint32 sceneRow) const noexcept;

    // 묶음 번호(isNew일 때만)와 custom 원소 customElements개를 줄 수 있는가다.
    bool CanPlace(bool isNew, uint32 customElements) const noexcept;

    // 묶음을 rows에 둔다(CanPlace가 참일 때). 이미 있으면 번호는 그대로이고 옛 custom 구간을
    // 놓는다. GPU Scene 행은 부르는 쪽이 놓는다.
    void Place(uint32 sceneRow, const ElementRange& rows, uint32 customDataCount,
               uint64 frame) noexcept;

    // 묶음을 뺀다(없으면 무동작).
    void Remove(uint32 sceneRow, uint64 frame) noexcept;

    // 묶음 값을 장면의 지금 값으로 채운다(없으면 무동작).
    void WriteValues(const RenderScene& scene, uint32 sceneRow) noexcept;

    // 자리 [firstSlot, firstSlot + count)의 custom data를 채운다. 묶음의 custom float 수가 자리를
    // 잡은 때와 다르면(더 큰 자리를 기다린다) 무동작이다.
    void WriteCustom(const RenderInstanceGroup& group, uint32 sceneRow, uint32 firstSlot,
                     uint32 count) noexcept;

    // 스플라인 메시 하나의 자리를 더 줄 수 있는가다.
    bool CanPlaceSpline() const noexcept;

    // 스플라인 메시 행에 자리를 준다(CanPlaceSpline이 참이고 행에 자리가 없을 때).
    void PlaceSpline(uint32 sceneRow) noexcept;

    // 스플라인 메시 행의 자리를 놓는다(없으면 무동작).
    void RemoveSpline(uint32 sceneRow, uint64 frame) noexcept;

    // 행의 곡선이 놓인 InstanceCustomData의 첫 원소다(없으면 NoSplineMeshElement).
    uint32 SplineElementOf(uint32 sceneRow) const noexcept {
        return sceneRow < splineOf_.Size() ? splineOf_[sceneRow] : NoSplineMeshElement;
    }

    // 장면의 지금 곡선과 이전 프레임의 곡선을 채운다(자리가 없으면 무동작).
    void WriteSpline(const RenderScene& scene, uint32 sceneRow) noexcept;

    // PlacePrimitiveData의 결과다.
    enum class PrimitiveDataPlacement : uint8 {
        // 가진 자리를 그대로 쓴다(값도 자리도 없는 것 포함).
        Kept,
        // 자리를 얻거나 옮기거나 놓았다. 가리키는 GPU Scene 행을 다시 올려야 한다.
        Moved,
        // 테이블이 가득 찼다. 가진 자리가 그대로다.
        Full
    };

    // 물체의 값(없으면 nullptr)이 쓸 원소 수다: 지금 값과 이전 값이 반씩이다.
    static uint32 PrimitiveDataElements(const RowCustomPrimitiveData* data) noexcept;

    // 값이 들어갈 자리를 held에 맞춘다(58.3절). 수가 줄면 가진 자리를 그대로 쓰고, 값이 없어지면
    // 놓는다.
    PrimitiveDataPlacement PlacePrimitiveData(const RowCustomPrimitiveData* data, uint64 frame,
                                              ElementRange& held) noexcept;

    // 자리를 놓는다(없으면 무동작).
    void RemovePrimitiveData(ElementRange& held, uint64 frame) noexcept;

    // 지금 값과 이전 값을 held에 채운다. 자리에 들어가지 않는 번호는 버리고, 남는 칸은 0이다.
    void WritePrimitiveData(const RowCustomPrimitiveData* data, const ElementRange& held) noexcept;

    // SceneTableBuffer에 줄 내용이다. 올린 뒤 MarkValuesUploaded·MarkCustomUploaded를 부른다(부르기
    // 전까지 바뀐 구간이 쌓인다). 한 번도 자리를 준 적이 없으면 비어 있다.
    SceneTableContents Values() const noexcept;
    SceneTableContents Custom() const noexcept;

    void MarkValuesUploaded() noexcept {
        dirtyValues_.Clear();
    }

    void MarkCustomUploaded() noexcept {
        dirtyCustom_.Clear();
    }

    // 살아 있는 묶음 수다(시험·진단).
    uint32 LiveCount() const noexcept {
        return live_;
    }

private:
    static constexpr uint32 NoGroup = 0xFFFF'FFFFu;

    // 장면 행 → 묶음 번호다.
    Array<uint32> numberOf_;
    // 장면 행 → 스플라인 메시 값의 첫 원소다.
    Array<uint32> splineOf_;
    // 묶음 번호마다의 자리다.
    Array<GpuInstanceGroupRows> groups_;
    GpuRowRanges numbers_;
    GpuRowRanges customRanges_;
    // 묶음 번호 × InstanceGroupFloat4Count, 그리고 custom data 원소다.
    Array<shader::ShaderFloat4> values_;
    Array<shader::ShaderFloat4> custom_;
    // 아직 올리지 않은 구간이다(묶음 번호, custom data 원소).
    Array<ElementRange> dirtyValues_;
    Array<ElementRange> dirtyCustom_;
    uint32 live_ = 0;
};

} // namespace rocks::render
