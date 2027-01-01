#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderInstanceGroupUpdate.h>
#include <RenderData/RenderInstanceGroupValues.h>
#include <RenderData/RenderInstanceMatrix.h>
#include <RenderData/RenderMeshDesc.h>
#include <Renderer/InstanceChunk.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::render {

// 인스턴스 묶음 하나의 장면 쪽 데이터다(Docs/Design/Renderer 55.3절). 장면 행이
// InstancedStaticMesh인 인스턴스마다 하나이고 RenderScene이 갖는다: 자리마다의 local 행렬, 이전
// local 행렬, random, custom data, 세대, 점유 bit, 부호 bit, 그리고 자리 64개마다의 상자.
//
// 자리 번호는 컴포넌트가 정한다. 빈 자리는 남고 당기지 않는다. 월드 행렬은 갖지 않는다 —
// InstanceWorldMatrix(Local(slot), primitive)로 구한다.
//
// 사용 예(보이는 인스턴스를 도는 쪽):
//   const RenderInstanceGroup* group = scene.InstanceGroup(row);
//   for (uint32 chunk = 0; chunk < group->ChunkCount(); ++chunk) {
//       uint64 left = group->OccupiedMask(chunk);
//       ...
//   }
//
// 스레드: 렌더 lane 전용이다(동기화 없음). UpdateBounds만 worker를 쓴다.
class ROCKS_RENDERER_API RenderInstanceGroup {
public:
    explicit RenderInstanceGroup(Allocator& allocator) noexcept;

    RenderInstanceGroup(const RenderInstanceGroup&) = delete;
    RenderInstanceGroup& operator=(const RenderInstanceGroup&) = delete;

    // Apply가 바꾼 것이다.
    struct Changes {
        // 그리는 모양이 바뀌었다(변환, 생김, 비움).
        bool shape = false;
        // 인스턴스가 생기거나 없어지거나 다른 것으로 바뀌었다. 옮기기만 했으면 거짓이다. 자리를
        // 모두 새로 받았으면 참이다. 참이면 shape도 참이다.
        bool members = false;
        // random이나 custom data가 바뀌었다. 머티리얼이 읽을 때만 그림이 바뀐다.
        bool materialInputs = false;
    };

    // 한 프레임에 모양이 바뀐 자리 하나다. 지금 모양은 IsOccupied와 Local이다.
    struct ShapeChange {
        uint32 slot = 0;
        // 바뀌기 전에 인스턴스가 있었는가다. 거짓이면 old는 뜻이 없다.
        bool wasOccupied = false;
        // 앞에 있던 인스턴스와 다른 것이다(RenderInstanceSlotReset).
        bool isReset = false;
        RenderInstanceMatrix old;
    };

    // update를 검사하고 적용하는 데 쓸 용량을 확보한다. 오류: 할당 실패(내용은 그대로).
    Result<void> Reserve(const RenderInstanceGroupUpdate& update) noexcept;

    // update가 어긴 계약이다(55.2절 — RenderInstanceGroupUpdate 주석). 지키면 nullptr이다. Reserve
    // 뒤에 부른다. frame은 적용할 프레임이다(한 프레임에 갱신은 하나다).
    const char* Violation(const RenderInstanceGroupUpdate& update, uint64 frame) noexcept;

    // 검사를 통과한 update를 적용한다. 할당하지 않는다. 상자는 UpdateBounds가 다시 구한다.
    Changes Apply(const RenderInstanceGroupUpdate& update, uint64 frame) noexcept;

    // frame에 갱신을 적용했는가다.
    bool HasUpdate(uint64 frame) const noexcept {
        return updateFrame_ == frame;
    }

    // 직전에 움직인 자리의 이전 행렬을 지금 값으로 둔다. 갱신이 없는 프레임에 부른다. 그 자리들이
    // 이 프레임의 바뀐 자리가 된다.
    void Settle(uint64 frame) noexcept;

    // 자리 0개로 되돌린다. 용량은 남긴다.
    void Reset() noexcept;

    // 바뀐 chunk의 상자를 다시 구한다. primitiveToWorld의 3×3 부분이나 메시 상자가 전과 다르면 모든
    // chunk다. scheduler가 있으면 chunk가 많을 때 나눠 구한다(null이면 호출 스레드).
    void UpdateBounds(const RenderLocalBounds& meshBounds, const Mat4d& primitiveToWorld,
                      WorkerScheduler* scheduler) noexcept;

    const RenderInstanceGroupValues& Values() const noexcept {
        return values_;
    }

    // 빈 자리를 포함한 자리 수와 인스턴스 수다.
    uint32 SlotCount() const noexcept {
        return values_.slotCount;
    }

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

    uint32 ChunkCount() const noexcept {
        return InstanceChunkCount(values_.slotCount);
    }

    // chunk에서 인스턴스가 있는 자리의 bit다.
    uint64 OccupiedMask(uint32 chunk) const noexcept {
        return occupied_[chunk];
    }

    // chunk에서 그리는 행렬의 행렬식이 음수인 자리의 bit다. primitiveMirrored는 primitive 행렬식이
    // 음수인가다.
    uint64 MirroredMask(uint32 chunk, bool primitiveMirrored) const noexcept {
        return occupied_[chunk] & (primitiveMirrored ? ~mirrored_[chunk] : mirrored_[chunk]);
    }

    const InstanceChunk& Chunk(uint32 chunk) const noexcept {
        return chunks_[chunk];
    }

    bool IsOccupied(uint32 slot) const noexcept {
        return slot < values_.slotCount &&
               (occupied_[slot / InstanceChunkSlots] >> (slot % InstanceChunkSlots) & 1u) != 0;
    }

    // 자리의 값이다(slot < SlotCount(). 빈 자리의 값은 뜻이 없다).
    const RenderInstanceMatrix& Local(uint32 slot) const noexcept {
        return locals_[slot];
    }

    // 직전 프레임의 local 행렬이다. 이 프레임에 움직이지 않은 자리와 Reset·Teleport로 온 자리는
    // 지금 값이다.
    const RenderInstanceMatrix& PreviousLocal(uint32 slot) const noexcept;

    // 이 프레임에 움직인 자리인가다(이전 행렬이 지금과 다르다).
    bool IsMoving(uint32 slot) const noexcept;

    // chunk에서 이 프레임에 움직인 자리의 bit다(IsMoving과 같은 답이다).
    uint64 MovingMask(uint32 chunk) const noexcept {
        return HasMoving() ? moving_[chunk] : 0;
    }

    // 이 프레임에 움직인 자리가 있을 수 있는가다.
    bool HasMoving() const noexcept {
        return previousAll_ || !previous_.IsEmpty();
    }

    float Random(uint32 slot) const noexcept {
        return randoms_[slot];
    }

    Span<const float> CustomData(uint32 slot) const noexcept {
        const usize count = values_.customDataCount;
        return customData_.View().Slice(static_cast<usize>(slot) * count, count);
    }

    // 자리의 경계 구다: xyz는 world 축, primitive 원점 상대 중심(cm), w는 반지름(cm)이다. LOD를
    // 인스턴스마다 고르는 묶음(RenderInstanceLodSelection::Instance)만 갖는다. 빈 자리의 값은 뜻이
    // 없다.
    const Vec4& Sphere(uint32 slot) const noexcept {
        return spheres_[slot];
    }

    // 자리의 세대다(편집 picking이 돌려준다).
    uint32 Generation(uint32 slot) const noexcept {
        return generations_[slot];
    }

    // 점유한 chunk 상자의 합이다. world 축, primitive 원점 상대(cm)이고 WPO 변위는 더하지 않았다.
    // 인스턴스가 없으면 크기 0이다.
    const BoxSphereBounds<double>& RelativeBounds() const noexcept {
        return relativeBounds_;
    }

    // 모든 인스턴스를 감싼 primitive local 상자와 구다. 인스턴스가 없으면 크기 0이다.
    const RenderLocalBounds& LocalBounds() const noexcept {
        return localBounds_;
    }

    // 모든 자리의 GPU 항목이 바뀌었다고 적는다(primitive가 움직였거나 플래그가 바뀌었다).
    void MarkAllChanged(uint64 frame) noexcept {
        allChangedFrame_ = frame;
    }

    // frame에 모든 자리의 GPU 항목을 다시 올려야 하는가다.
    bool AllChanged(uint64 frame) const noexcept {
        return allChangedFrame_ == frame;
    }

    // frame에 GPU 항목이나 custom data가 바뀐 자리다. 같은 자리가 여러 번 나올 수 있고 순서는 없다.
    Span<const uint32> ChangedSlots(uint64 frame) const noexcept {
        return changedFrame_ == frame ? changedSlots_.View() : Span<const uint32>();
    }

    // frame에 모양이 바뀐 자리와 그 옛 행렬이다. 자리는 한 번씩만 나온다. AllChanged(frame)이면
    // 다 적지 않았을 수 있다.
    //
    // 사용 예(바뀐 자리의 옛 그림자를 지운다):
    //   for (const RenderInstanceGroup::ShapeChange& change : group.ShapeChanges(frame)) {
    //       if (change.wasOccupied) {
    //           const Mat4d world = InstanceWorldMatrix(change.old, scene.LocalToWorld(row));
    //       }
    //   }
    Span<const ShapeChange> ShapeChanges(uint64 frame) const noexcept {
        return changedFrame_ == frame ? shapeChanges_.View() : Span<const ShapeChange>();
    }

    // frame에 random이나 custom data를 받은 자리다. ChangedSlots의 일부다.
    Span<const uint32> ValueSlots(uint64 frame) const noexcept {
        const Span<const uint32> changed = ChangedSlots(frame);
        return changed.IsEmpty() ? changed
                                 : changed.Slice(firstValueSlot_, changed.Size() - firstValueSlot_);
    }

    // 자리의 갱신이 아닌 까닭(변환, 메시, 머티리얼 배정, 플래그)으로 장면 행의 그리는 모양이
    // 바뀌었다고 적는다. RenderScene::ShapeFrame은 두 까닭을 가리지 않는다.
    void MarkRowShape(uint64 frame) noexcept {
        rowShapeFrame_ = frame;
    }

    // MarkRowShape의 마지막 프레임이다.
    uint64 RowShapeFrame() const noexcept {
        return rowShapeFrame_;
    }

private:
    struct PreviousMatrix {
        uint32 slot = 0;
        RenderInstanceMatrix local;
    };

    // frame의 바뀐 자리 목록을 시작한다: 직전에 움직인 자리를 넣고 이전 행렬을 버린다.
    void BeginChanges(uint64 frame) noexcept;
    void ApplyAll(const RenderInstanceGroupUpdate& update) noexcept;
    void ApplySlots(const RenderInstanceGroupUpdate& update) noexcept;
    // 자리마다의 구를 두거나 돌려준다. 새로 두면 모든 chunk를 다시 구하게 한다.
    void ResizeSpheres() noexcept;
    void SetLocal(uint32 slot, const RenderInstanceMatrix& local) noexcept;
    void MarkChunk(uint32 slot) noexcept;
    void UpdateChunk(uint32 chunk, const BoxSphereBounds<double>& mesh,
                     const Mat4d& linearToWorld) noexcept;
    void MergeChunks() noexcept;
    // 갱신을 적용한 뒤 움직인 자리의 bit를 구한다.
    void BuildMoving() noexcept;
    const PreviousMatrix* FindPrevious(uint32 slot) const noexcept;
    const char* AllViolation(const RenderInstanceGroupUpdate& update) noexcept;
    const char* SlotsViolation(const RenderInstanceGroupUpdate& update) noexcept;

    Allocator* allocator_;
    RenderInstanceGroupValues values_;
    Array<RenderInstanceMatrix> locals_;
    Array<float> randoms_;
    Array<float> customData_;
    Array<uint32> generations_;
    // LOD를 인스턴스마다 고르는 묶음만 채운다(UpdateBounds).
    Array<Vec4> spheres_;
    // chunk마다 하나다.
    Array<uint64> occupied_;
    Array<uint64> mirrored_;
    Array<InstanceChunk> chunks_;
    Array<uint8> chunkDirty_;
    // 이전 행렬이다. previousAll_이면 previousLocals_가 모든 자리의 것이고, 아니면 previous_가
    // 움직인 자리만 갖는다(자리 오름차순).
    Array<PreviousMatrix> previous_;
    Array<RenderInstanceMatrix> previousLocals_;
    bool previousAll_ = false;
    // chunk마다 이 프레임에 움직인 자리의 bit다. HasMoving()일 때만 뜻이 있다.
    Array<uint64> moving_;
    // 직전에 움직인 자리, 모양이 바뀐 자리, 값을 받은 자리의 차례다. 마지막 것이
    // firstValueSlot_에서 시작한다.
    Array<uint32> changedSlots_;
    usize firstValueSlot_ = 0;
    Array<ShapeChange> shapeChanges_;
    // Violation이 자리 중복을 보는 bit다.
    Array<uint64> scratchBits_;
    uint32 liveCount_ = 0;
    uint64 changedFrame_ = 0;
    uint64 allChangedFrame_ = 0;
    uint64 updateFrame_ = 0;
    uint64 rowShapeFrame_ = 0;
    // 갱신 뒤 합친 상자를 아직 구하지 않았다.
    bool boundsStale_ = false;
    // 상자를 마지막으로 구한 primitive 행렬(이동 제외)과 메시 상자다.
    Mat4d boundsLinear_ = Mat4d::Zero();
    RenderLocalBounds boundsMesh_;
    BoxSphereBounds<double> relativeBounds_;
    RenderLocalBounds localBounds_;
};

} // namespace rocks::render
