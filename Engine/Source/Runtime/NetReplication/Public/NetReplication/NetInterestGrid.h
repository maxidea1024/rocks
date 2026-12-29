#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks::net {

// 이미 가까운 것은 반경의 이 배까지 남는다. 경계에서 들락거리지 않는다.
inline constexpr double NetInterestKeepScale = 1.1;

// 거리로 거르는 묶음을 찾는 격자다(Docs/Design/GameNetworking 7.14절). 번호마다 원 하나를 넣고,
// 어느 점을 원의 1.1배 안에 담을 수 있는 것을 찾는다. 찾은 것이 정말 안에 있는지는 부르는 쪽이
// 거리로 본다. 칸은 XY만 쓴다.
//
// 크기마다 층이 있고 번호 하나는 한 층의 한 칸에만 든다. 그래서 넣고 옮기고 빼는 데 할당이 없고
// 실패하지 않는다. 할당은 TryCover만 한다. NetInterest가 갖고 있다. 번호 0은 쓰지 않는다.
class NetInterestGrid {
public:
    static constexpr double DefaultCellSize = 20'000.0;
    static constexpr double MinCellSize = 1'000.0;
    static constexpr double MaxCellSize = 1'000'000.0;
    static constexpr uint32 LayerCount = 32;

    // 칸의 번호다. 한 변(SideOf)을 곱하면 작은 쪽 모서리다.
    struct Cell {
        int32 x = 0;
        int32 y = 0;

        friend bool operator==(const Cell&, const Cell&) noexcept = default;
    };

    ROCKS_NETREPLICATION_API NetInterestGrid() noexcept;
    NetInterestGrid(const NetInterestGrid&) = delete;
    NetInterestGrid& operator=(const NetInterestGrid&) = delete;

    // 1부터 count 앞까지의 번호를 쓸 수 있게 한다. 줄이지 않는다. 실패하면 그대로다.
    // 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> TryCover(uint32 count) noexcept;

    // 가운데 층의 칸의 한 변이다(cm). 범위로 자르고, 바뀌면 모두 다시 넣는다. 가장 큰 칸에 맞게
    // 줄인 reach는 커지지 않으므로, 부르는 쪽이 Place로 다시 준다.
    ROCKS_NETREPLICATION_API void SetCellSize(double size) noexcept;

    // 넣거나 옮긴다. 칸이 달라졌으면 참이다. reach는 가장 큰 칸에 맞게 줄어들 수 있다.
    // center는 유한하고 reach는 0 이상이다.
    ROCKS_NETREPLICATION_API bool Place(uint32 index, const Vec3d& center, double reach) noexcept;

    // 자리를 모르는 것이다. 어느 점에서도 찾는다.
    ROCKS_NETREPLICATION_API void PlaceEverywhere(uint32 index) noexcept;

    // 없으면 아무것도 하지 않는다.
    ROCKS_NETREPLICATION_API void Remove(uint32 index) noexcept;

    bool Contains(uint32 index) const noexcept {
        return entries_[index].layer != Absent;
    }

    bool IsEverywhere(uint32 index) const noexcept {
        return entries_[index].layer == Everywhere;
    }

    // Place로 넣은 것의 값이다.
    const Vec3d& CenterOf(uint32 index) const noexcept {
        return entries_[index].center;
    }

    double ReachOf(uint32 index) const noexcept {
        return entries_[index].reach;
    }

    // Place로 넣은 것이 든 층과 칸이다.
    uint32 LayerOf(uint32 index) const noexcept {
        return entries_[index].layer;
    }

    const Cell& CellOf(uint32 index) const noexcept {
        return entries_[index].cell;
    }

    // 층의 칸의 한 변이다(cm).
    ROCKS_NETREPLICATION_API double SideOf(uint32 layer) const noexcept;

    uint32 CountIn(uint32 layer) const noexcept {
        return counts_[layer];
    }

    // 자리를 모르는 것의 수다.
    uint32 EverywhereCount() const noexcept {
        return counts_[Everywhere];
    }

    // view를 1.1배 안에 담을 수 있는 것을 하나씩 한 번 준다. 순서는 정하지 않는다. fn은 격자를
    // 바꾸지 않는다. 어디서나 찾는 것은 주지 않는다.
    template <typename Fn>
    void VisitAround(const Vec3d& view, Fn&& fn) const noexcept {
        for (uint32 layer = 0; layer < LayerCount; ++layer) {
            if (counts_[layer] == 0) {
                continue;
            }

            const Cell center = CellOf(view, layer);
            for (int32 dy = -1; dy <= 1; ++dy) {
                for (int32 dx = -1; dx <= 1; ++dx) {
                    const Cell cell{.x = center.x + dx, .y = center.y + dy};
                    for (uint32 at = heads_[BucketOf(cell, layer)]; at != 0;
                         at = entries_[at].next) {
                        const Entry& entry = entries_[at];
                        if (entry.layer == layer && entry.cell == cell) {
                            fn(at);
                        }
                    }
                }
            }
        }
    }

    template <typename Fn>
    void VisitEverywhere(Fn&& fn) const noexcept {
        for (uint32 at = everywhere_; at != 0; at = entries_[at].next) {
            fn(at);
        }
    }

    usize MemoryBytes() const noexcept {
        return entries_.Capacity() * sizeof(Entry) + heads_.Capacity() * sizeof(uint32);
    }

private:
    static constexpr uint8 Everywhere = LayerCount;
    static constexpr uint8 Absent = LayerCount + 1;

    struct Entry {
        Vec3d center;
        double reach = 0.0;
        Cell cell;
        // 같은 bucket의 앞뒤다. 0이면 끝이다.
        uint32 prev = 0;
        uint32 next = 0;
        uint8 layer = Absent;
    };

    ROCKS_NETREPLICATION_API Cell CellOf(const Vec3d& point, uint32 layer) const noexcept;
    ROCKS_NETREPLICATION_API uint32 BucketOf(const Cell& cell, uint32 layer) const noexcept;
    uint32& HeadOf(const Entry& entry) noexcept;
    void Link(uint32 index) noexcept;
    void Unlink(uint32 index) noexcept;
    void Locate(Entry& entry, double reach) const noexcept;

    Array<Entry> entries_;
    // 크기는 2의 거듭제곱이고 번호의 수보다 작지 않다.
    Array<uint32> heads_;
    uint32 everywhere_ = 0;
    uint32 counts_[LayerCount + 1] = {}; // 마지막은 Everywhere다
    double cellSize_ = DefaultCellSize;
};

} // namespace rocks::net
