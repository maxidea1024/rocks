#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/VoxelConeTracing.h>

namespace rocks::render {

// VoxelPageCounts::Marks의 bit다. 하나도 없으면 바뀌지 않은 페이지다.
inline constexpr uint8 VoxelPageMarkDirty = 1u << 0;
inline constexpr uint8 VoxelPageMarkStale = 1u << 1;

// 층 하나의 창 안 페이지마다 그 페이지에 닿는 상자를 센다(Docs/Design/Renderer 55.5절 RSI3a).
// 0보다 큰 칸이 점유한 페이지다. 상자 하나가 들어오거나 나갈 때 그 상자가 닿는 칸만 고치므로, 바뀐
// 것이 없는 프레임에는 상자 수와 무관하게 할 일이 없다. 바뀐 페이지는 표시로 남긴다.
//
// 칸은 단계 × P³ + (z × P + y) × P + x이고, x·y·z는 그 단계 창의 최소
// 페이지(VoxelWindowOriginAt)에서 센 좌표다. VoxelClipmap::Update의 windowCounts와
// VoxelClipmap::MarkPages가 같은 칸을 받는다.
//
// 창이 움직인 단계의 수는 이어 쓸 수 없다. 그 단계는 MoveWindow가 비우고, 쓰는 쪽이 모든 상자를
// Refill로 다시 센 뒤 FinishRefill을 부른다. 그 사이의 Add와 Remove는 그 단계에 표시만 남긴다.
//
// 스레드: 렌더러 lane 전용이다(동기화 없음).
//
// 사용 예(프레임마다):
//   counts.MoveWindow(camera);
//   counts.Remove(oldBounds);
//   counts.Add(newBounds);
//   if (counts.NeedsRefill()) {
//       for (const VoxelBounds& bounds : all) {
//           counts.Refill(bounds);
//       }
//
//       counts.FinishRefill();
//   }
//
//   clipmap.Update(camera, {}, {}, counts.Counts());
//   clipmap.MarkPages(counts.Marks());
class ROCKS_RENDERER_API VoxelPageCounts {
public:
    explicit VoxelPageCounts(Allocator& allocator) noexcept;

    // 설정의 단계와 창 크기로 칸을 만들고 모두 비운다. 오류: 할당 실패(칸이 없다).
    Result<void> Configure(const VoxelConeTracingSettings& settings) noexcept;

    // 수와 표시를 비운다. 모든 단계가 Refill을 기다린다.
    void Clear() noexcept;

    // 창을 카메라로 옮기고 지난 프레임의 표시를 지운다. 창이 움직인 단계는 비우고 Refill을
    // 기다린다.
    void MoveWindow(const Vec3d& camera) noexcept;

    // 상자가 들어왔다. 닿는 페이지에 VoxelPageMarkDirty를 남긴다.
    void Add(const VoxelBounds& bounds) noexcept;
    // Add했던 상자가 나갔다. 같은 상자여야 한다. 닿는 페이지에 VoxelPageMarkDirty를 남긴다.
    void Remove(const VoxelBounds& bounds) noexcept;
    // 상자는 그대로이고 재질 값만 바뀌었다. 닿는 페이지에 VoxelPageMarkStale을 남긴다.
    void MarkStale(const VoxelBounds& bounds) noexcept;

    // Refill을 기다리는 단계가 있는가다.
    bool NeedsRefill() const noexcept {
        return waitingLevels_ != 0;
    }

    // 상자가 Refill을 기다리는 단계의 창에 닿는가다. 묶음 상자로 먼저 물어 그 안의 상자들을 건너뛸
    // 때 쓴다.
    bool WantsRefill(const VoxelBounds& bounds) const noexcept;
    // 지금 있는 상자 하나를 Refill을 기다리는 단계에만 센다. 표시는 남기지 않는다.
    void Refill(const VoxelBounds& bounds) noexcept;
    void FinishRefill() noexcept {
        waitingLevels_ = 0;
    }

    Span<const uint32> Counts() const noexcept {
        return counts_.View();
    }

    Span<const uint8> Marks() const noexcept {
        return marks_.View();
    }

private:
    // levels 비트가 선 단계에서 상자가 닿는 창 안 칸마다 body(칸, 단계)를 부른다.
    template <typename Body>
    void ForEachPage(uint32 levels, const VoxelBounds& bounds, Body&& body) const noexcept;

    VoxelConeTracingSettings settings_;
    Array<uint32> counts_;
    Array<uint8> marks_;
    IntVec3 origins_[VoxelMaxLevels];
    uint32 waitingLevels_ = 0;
};

} // namespace rocks::render
