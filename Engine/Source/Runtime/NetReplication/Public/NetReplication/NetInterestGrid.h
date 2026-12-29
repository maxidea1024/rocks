#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Platform/PlatformMath.h>

namespace rocks::net {

// 이미 가까운 것은 반경의 이 배까지 남는다. 경계에서 들락거리지 않는다.
inline constexpr double NetInterestKeepScale = 1.1;

// 거리로 거르는 묶음을 찾는 격자다(Docs/Design/GameNetworking 7.14절). 번호마다 원 하나를 넣고,
// 어느 점을 원의 1.1배 안에 담을 수 있는 것을 찾는다. 찾은 것이 정말 안에 있는지는 부르는 쪽이
// 거리로 본다. 칸은 XY만 쓴다.
//
// 크기마다 층이 있고 번호 하나는 한 층의 한 칸에만 든다. 그래서 넣고 옮기고 빼는 데 할당이 없고
// 실패하지 않는다. 할당은 TryCover만 한다. NetInterest가 갖고 있다. 번호 0은 쓰지 않는다.
//
// 한 칸의 것은 열여섯씩 묶음(Block)에 담고 나머지만 줄로 잇는다. 묶음에는 번호와 정수로 줄인
// 자리와 반경이 이어져 있어, 대부분은 번호마다의 자리를 읽지 않고 가른다(7.34절).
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

    // view를 1.1배 안에 담을 수 있는 것을 하나씩 한 번 fn(번호, isInside)로 준다. isInside면 원의
    // 안(1배)인 것이 분명하고, 아니면 부르는 쪽이 거리를 잰다. 1.1배의 밖인 것이 분명한 것은 주지
    // 않는다. 순서는 정하지 않는다. fn은 격자를 바꾸지 않는다. 어디서나 찾는 것은 주지 않는다.
    // 둘레의 칸에 든 것의 수를 돌려준다. 주지 않은 것도 센다.
    template <typename Fn>
    uint32 VisitAround(const Vec3d& view, Fn&& fn) const noexcept {
        uint32 seen = 0;
        for (uint32 layer = 0; layer < LayerCount; ++layer) {
            if (counts_[layer] == 0) {
                continue;
            }

            const Cell center = CellOf(view, layer);
            for (int32 dy = -1; dy <= 1; ++dy) {
                for (int32 dx = -1; dx <= 1; ++dx) {
                    const Cell cell{.x = center.x + dx, .y = center.y + dy};
                    const Bucket& bucket = buckets_[BucketOf(cell, layer)];
                    const Spot spot = bucket.blocks != 0 ? SpotOf(view, cell, layer) : Spot{};
                    for (uint32 at = bucket.blocks; at != 0; at = blocks_[at].next) {
                        const Block& block = blocks_[at];
                        if (block.layer != layer || !(block.cell == cell)) {
                            continue;
                        }

                        seen += BlockSlots;
                        const Sorted sorted = Sort(block, spot);
                        for (uint32 rest = sorted.kept; rest != 0; rest &= rest - 1) {
                            const uint32 slot = platform::PlatformMath::CountTrailingZeros32(rest);
                            fn(block.indices[slot], (sorted.inside >> slot & 1) != 0);
                        }
                    }

                    for (uint32 at = bucket.loose; at != 0; at = entries_[at].next) {
                        const Entry& entry = entries_[at];
                        if (entry.layer == layer && entry.cell == cell) {
                            ++seen;
                            fn(at, false);
                        }
                    }
                }
            }
        }

        return seen;
    }

    template <typename Fn>
    void VisitEverywhere(Fn&& fn) const noexcept {
        for (uint32 at = everywhere_; at != 0; at = entries_[at].next) {
            fn(at);
        }
    }

    usize MemoryBytes() const noexcept {
        return entries_.Capacity() * sizeof(Entry) + buckets_.Capacity() * sizeof(Bucket) +
               blocks_.Capacity() * sizeof(Block);
    }

private:
    static constexpr uint8 Everywhere = LayerCount;
    static constexpr uint8 Absent = LayerCount + 1;

    static constexpr uint32 IndexBits = 24;
    static constexpr uint32 BlockSlots = 16;
    // 칸의 한 변을 이만큼으로 나눈 것이 묶음에 적는 자리의 단위다.
    static constexpr int32 SideUnits = 256;
    // 줄인 값으로는 가를 수 없다. 반경은 많아야 256 / 1.1이므로 겹치지 않는다.
    static constexpr uint8 AlwaysMeasure = 255;

    struct Entry {
        Vec3d center;
        double reach = 0.0;
        Cell cell;
        // 줄에 있으면 같은 bucket의 앞뒤이고 0이면 끝이다. 묶음에 있으면 next가 묶음의 번호이고
        // prev가 그 안의 자리다.
        uint32 next = 0;
        uint32 prev : IndexBits = 0;
        uint32 layer : 7 = Absent;
        uint32 isPacked : 1 = 0;
    };
    static_assert(sizeof(Entry) == 48);

    // 묶음에 적는 값이다. 단위는 칸의 한 변의 256분의 1이다. x와 y는 칸의 모서리에서, z는 원점에서
    // 재어 내렸고, 반경은 올렸다.
    struct Reduced {
        uint8 x = 0;
        uint8 y = 0;
        uint8 reach = 0;
        int16 z = 0;

        friend bool operator==(const Reduced&, const Reduced&) noexcept = default;
    };

    // 한 칸의 것 열여섯이다. 쓰는 묶음은 언제나 꽉 차 있어 수가 번호의 수의 16분의 1을 넘지 않는다.
    struct Block {
        Cell cell;
        uint32 layer = 0;
        // 같은 bucket의 앞뒤 묶음이다. 빈 묶음이면 next가 다음 빈 묶음이다. 0이면 끝이다.
        uint32 prev = 0;
        uint32 next = 0;
        // 번호는 고른 것만 읽으므로 맨 뒤에 둔다.
        uint8 x[BlockSlots] = {};
        uint8 y[BlockSlots] = {};
        uint8 reach[BlockSlots] = {};
        int16 z[BlockSlots] = {};
        uint32 indices[BlockSlots] = {};
    };

    struct Bucket {
        uint32 loose = 0;
        uint32 blocks = 0;
    };

    // 시점을 칸 하나의 단위로 옮긴 것이다. 자르지 않는다.
    struct Spot {
        int32 x = 0;
        int32 y = 0;
        int32 z = 0;
    };

    // 묶음의 자리마다 bit 하나다. inside는 kept에 든다.
    struct Sorted {
        uint32 kept = 0;
        uint32 inside = 0;
    };

    ROCKS_NETREPLICATION_API Cell CellOf(const Vec3d& point, uint32 layer) const noexcept;
    ROCKS_NETREPLICATION_API uint32 BucketOf(const Cell& cell, uint32 layer) const noexcept;
    ROCKS_NETREPLICATION_API Spot SpotOf(const Vec3d& view, const Cell& cell,
                                         uint32 layer) const noexcept;
    ROCKS_NETREPLICATION_API static Sorted Sort(const Block& block, const Spot& spot) noexcept;
    Reduced Reduce(const Entry& entry) const noexcept;
    void Write(uint32 block, uint32 slot, uint32 index) noexcept;
    uint32& LooseOf(const Entry& entry) noexcept;
    void PutLoose(uint32 index) noexcept;
    void TakeLoose(uint32 index) noexcept;
    // 같은 칸의 것을 줄에서 most개까지 찾는다.
    uint32 FindLoose(const Entry& of, uint32* found, uint32 most) noexcept;
    void Pack(const uint32* members) noexcept;
    void Unpack(uint32 block) noexcept;
    void Link(uint32 index) noexcept;
    void Unlink(uint32 index) noexcept;
    // 층에 든 것을 모두 다시 넣는다. bucket과 묶음은 비어 있던 것으로 친다.
    void LinkAll() noexcept;
    void Locate(Entry& entry, double reach) const noexcept;

    Array<Entry> entries_;
    // 크기는 2의 거듭제곱이고 번호의 수보다 작지 않다.
    Array<Bucket> buckets_;
    // 0번은 쓰지 않는다.
    Array<Block> blocks_;
    uint32 freeBlock_ = 0;
    uint32 everywhere_ = 0;
    uint32 counts_[LayerCount + 1] = {}; // 마지막은 Everywhere다
    double cellSize_ = DefaultCellSize;
};

} // namespace rocks::net
