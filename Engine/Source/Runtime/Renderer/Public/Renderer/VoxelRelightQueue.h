#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/VoxelConeTracing.h>

// voxel 시간 분할 재조명 대기 표다(Docs/Design/Renderer 36.6b절 BW5b — breakwater 653e20bb1의
// 범용 몫). 바뀐 단계의 brick을 brick 번호로 색인한 칸에 두고, 프레임마다 순환 cursor로 예산만큼
// 꺼내 다시 주입한다. 표에 남은 brick은 직전 radiance를 그대로 쓴다.
//
// 사용 예(주입 프레임마다):
//   if (queue.Capacity() != VoxelBrickCapacity(settings)) { queue.Reset(capacity); }
//   queue.Enqueue(VoxelPageUpdate{level, page, brick});   // 바뀐 단계의 점유 brick
//   queue.Remove(update.brick);                           // 이번 프레임에 voxel화한 brick
//   queue.Take(budget, &IsLive, &clipmap, bricks);        // 예산만큼 꺼낸다
namespace rocks::render {

class ROCKS_RENDERER_API VoxelRelightQueue {
public:
    // 항목이 아직 주입할 만한가(그 페이지가 그 brick을 가진 점유 페이지인가)를 묻는 함수다.
    using LiveFunction = bool (*)(const void* user, const VoxelPageUpdate& entry) noexcept;

    explicit VoxelRelightQueue(Allocator& allocator) noexcept;

    // 표를 capacity칸(brick 수)의 빈 칸으로 만들고 cursor를 0으로 둔다. 오류: 할당 실패.
    Result<void> Reset(uint32 capacity) noexcept;

    // 모든 칸을 비우고 cursor를 0으로 둔다(칸 수는 그대로).
    void Clear() noexcept;

    // brick 칸에 넣거나 덮는다. brick이 칸 수 밖이면 거짓(넣지 않는다 — 호출자 계약 위반).
    bool Enqueue(const VoxelPageUpdate& entry) noexcept;

    // brick 칸을 비운다(칸 수 밖이면 아무것도 하지 않는다).
    void Remove(uint32 brick) noexcept;

    // cursor부터 칸 수 이하를 차례로 보며 항목을 꺼낸다(꺼낸 칸은 빈다). live가 참이면 out 끝에
    // 붙이고 예산 하나를 쓰고, 거짓이면 버린다. 예산을 다 쓰면 멈춘다. 표가 비면 cursor는 0이다.
    // 반환은 out에 붙인 수다. 오류: out 할당 실패(그 항목은 칸에 남는다).
    Result<uint32> Take(uint32 budget, LiveFunction live, const void* user,
                        Array<VoxelPageUpdate>& out) noexcept;

    uint32 Pending() const noexcept {
        return pending_;
    }

    uint32 Capacity() const noexcept {
        return static_cast<uint32>(entries_.Size());
    }

private:
    // brick == VoxelNoBrick이면 빈 칸이다.
    Array<VoxelPageUpdate> entries_;
    uint32 cursor_ = 0;
    uint32 pending_ = 0;
};

} // namespace rocks::render
