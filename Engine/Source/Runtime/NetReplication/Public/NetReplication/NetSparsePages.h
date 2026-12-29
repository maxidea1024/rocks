#pragma once

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetCapacity.h>
#include <Platform/PlatformMath.h>

namespace rocks::net {

// 객체 번호로 찾는, 쓰는 자리만 갖는 표다. 연결마다 하나씩 둔다(Docs/Design/GameNetworking
// 7.34절). 객체의 대부분은 어느 연결에도 가지 않으므로 모든 자리를 미리 잡지 않는다.
//
// Page는 이웃한 객체 Slots개의 것을 담는 구조체이고, 처음 값은 constexpr로 만들 수 있어야 한다.
// 처음 값이 "없음"이다. page가 없는 자리를 읽으면 그 값이 보인다. 한 칸이 크면 Slots를 줄인다.
//
// page는 PageLimit개까지다. 어떤 객체를 고르든 객체 번호가 PageLimit × Slots 앞이면 넘지 않는다.
//
// page의 주소는 ReleaseIdle이 놓을 때까지 그대로다. 놓을 수 있게 된 page는 NoteIdle로 적어 두고,
// 참조를 쥔 곳이 없는 때에 ReleaseIdle을 부른다. 할당은 TryCover, TryReserve, TryTake만 한다. 여러
// 스레드가 함께 쓰지 않는다.
//
// 사용 예:
//   struct Marks { uint16 at[8]{}; };
//   NetSparsePages<Marks, 8> marks;
//   ROCKS_TRY(marks.TryCover(slotCount));
//   Marks* page = marks.TryTake(object);
//   if (page == nullptr) { return Failure(marks.IsFull() ? CapacityExceeded : OutOfMemory); }
//
//   page->at[object % 8] = 3;
//   uint16 at = marks.Read(object).at[object % 8];
//   marks.NoteIdle(object);
//   marks.ReleaseIdle([](const Marks& page, uint32 first) noexcept { return IsUnused(page); });
template <class Page, uint32 Slots>
class NetSparsePages {
    static constexpr uint32 ChunkPages = 32;
    // 번호는 16 bit이고 0이 "없음"이다.
    static constexpr uint32 MaxChunks = 65'535 / ChunkPages;

public:
    static constexpr uint32 PageLimit = MaxChunks * ChunkPages;

    // 객체 번호 0부터 slotCount - 1까지 물을 수 있게 한다. 줄이지 않는다. 실패하면 그대로다.
    Result<void> TryCover(uint32 slotCount) noexcept {
        const usize pages = (usize{slotCount} + Slots - 1) / Slots;
        return NetTryGrowTo(pageOf_, pages);
    }

    // 묶음이 하나도 없으면 하나를 잡아 둔다.
    Result<void> TryReserve() noexcept {
        return chunkCount_ != 0 ? Result<void>::Success() : TryGrow();
    }

    // 없으면 nullptr이다.
    Page* Find(uint32 index) noexcept {
        const uint32 place = pageOf_[index / Slots];
        return place != 0 ? &PageAt(place - 1) : nullptr;
    }

    // 없으면 모두가 함께 쓰는 처음 값이다.
    const Page& Read(uint32 index) const noexcept {
        const uint32 place = pageOf_[index / Slots];
        return place != 0 ? chunks_[(place - 1) / ChunkPages]->pages[(place - 1) % ChunkPages]
                          : Blank;
    }

    bool Covers(uint32 index) const noexcept {
        return index / Slots < pageOf_.Size();
    }

    bool Has(uint32 index) const noexcept {
        return pageOf_[index / Slots] != 0;
    }

    // page를 더 가질 수 없다. 이때 TryTake가 nullptr이면 메모리와 무관하다.
    bool IsFull() const noexcept {
        return pageCount_ >= maxChunks_ * ChunkPages;
    }

    // 다음 TryTake가 묶음을 늘린다면 그 뒤에, 아니면 지금 담을 수 있는 가장 많은 객체 수다. 함께
    // 커져야 하는 것을 이만큼 먼저 잡는다.
    uint32 SlotsAfterTake() const noexcept {
        const uint32 chunks = pageCount_ == chunkCount_ * ChunkPages ? GrownChunks() : chunkCount_;
        return chunks * ChunkPages * Slots;
    }

    // page를 묶음 count개까지만 갖게 한다. 이미 가진 것은 둔다. 시험이 한계를 앞당긴다.
    void LimitChunks(uint32 count) noexcept {
        maxChunks_ = math::Min(count, MaxChunks);
    }

    // 있는 것이나 새것을 준다. 새것은 처음 값이다. 메모리가 없거나 IsFull이면 nullptr이고 표는
    // 그대로다.
    Page* TryTake(uint32 index) noexcept {
        if (Page* page = Find(index); page != nullptr) {
            return page;
        }

        if (pageCount_ == chunkCount_ * ChunkPages && !TryGrow()) {
            return nullptr;
        }

        // 앞의 묶음부터 채워 뒤의 것이 비게 한다.
        while (chunks_[firstFree_] == nullptr || chunks_[firstFree_]->used == AllUsed) {
            ++firstFree_;
        }

        Chunk& chunk = *chunks_[firstFree_];
        const uint32 at = platform::PlatformMath::CountTrailingZeros32(~chunk.used);
        emptyChunks_ -= chunk.used == 0 ? 1 : 0;
        chunk.used |= uint32{1} << at;
        chunk.pageOf[at] = index / Slots;
        pageOf_[index / Slots] = static_cast<uint16>(firstFree_ * ChunkPages + at + 1);
        ++pageCount_;
        return &chunk.pages[at];
    }

    // 이 객체의 page를 다음 ReleaseIdle이 다시 본다. page가 없으면 아무것도 하지 않는다.
    void NoteIdle(uint32 index) noexcept {
        const uint32 place = pageOf_[index / Slots];
        if (place != 0) {
            const uint32 chunk = (place - 1) / ChunkPages;
            chunks_[chunk]->noted |= uint32{1} << (place - 1) % ChunkPages;
            noted_[chunk / WordBits] |= uint64{1} << chunk % WordBits;
        }
    }

    // page가 있고, 다음 ReleaseIdle이 다시 볼 것인가.
    bool IsNoted(uint32 index) const noexcept {
        const uint32 place = pageOf_[index / Slots];
        return place != 0 &&
               (chunks_[(place - 1) / ChunkPages]->noted >> ((place - 1) % ChunkPages) & 1) != 0;
    }

    // 적어 둔 page 가운데 isIdle(page, 첫 객체 번호)이 참인 것을 놓는다. 남는 묶음도 돌려준다.
    template <class IsIdle>
    void ReleaseIdle(IsIdle&& isIdle) noexcept {
        for (usize word = 0; word < noted_.Size(); ++word) {
            for (uint64 bits = noted_[word]; bits != 0; bits &= bits - 1) {
                ReleaseIn(static_cast<uint32>(word * WordBits) +
                              platform::PlatformMath::CountTrailingZeros64(bits),
                          isIdle);
            }

            noted_[word] = 0;
        }

        // 쓰는 것의 4분의 1은 비워 둔 채 남긴다. 들고 나는 수가 조금 오르내릴 때 할당과 해제를
        // 되풀이하지 않는다.
        const uint32 spare = math::Max((chunkCount_ - emptyChunks_) / 4, uint32{1});
        for (usize at = chunks_.Size(); emptyChunks_ > spare && at-- != 0;) {
            if (chunks_[at] != nullptr && chunks_[at]->used == 0) {
                chunks_[at].Reset();
                --emptyChunks_;
                --chunkCount_;
            }
        }
    }

    // visit(page, 첫 객체 번호)를 가진 page마다 부른다. 진단과 시험이 쓴다.
    template <class Visit>
    void VisitPages(Visit&& visit) const noexcept {
        for (const UniquePtr<Chunk>& chunk : chunks_) {
            for (uint32 bits = chunk != nullptr ? chunk->used : 0; bits != 0; bits &= bits - 1) {
                const uint32 at = platform::PlatformMath::CountTrailingZeros32(bits);
                visit(chunk->pages[at], chunk->pageOf[at] * Slots);
            }
        }
    }

    uint32 PageCount() const noexcept {
        return pageCount_;
    }

    usize MemoryBytes() const noexcept {
        return chunkCount_ * sizeof(Chunk) + chunks_.Capacity() * sizeof(UniquePtr<Chunk>) +
               pageOf_.Capacity() * sizeof(uint16) + noted_.Capacity() * sizeof(uint64);
    }

private:
    static constexpr uint32 WordBits = 64;
    static constexpr uint32 AllUsed = NumericLimits<uint32>::Max();
    static constexpr Page Blank{};

    struct Chunk {
        Page pages[ChunkPages]{};
        uint32 pageOf[ChunkPages]{}; // 객체 번호 ÷ Slots다
        uint32 used = 0;
        uint32 noted = 0;
    };

    Page& PageAt(uint32 place) noexcept {
        return chunks_[place / ChunkPages]->pages[place % ChunkPages];
    }

    // 8분의 1 더한 묶음의 수다. 한계에서 멈춘다.
    uint32 GrownChunks() const noexcept {
        const uint32 grown = chunkCount_ + math::Max(chunkCount_ / 8, uint32{1});
        return math::Max(chunkCount_, math::Min(grown, maxChunks_));
    }

    // 하나라도 잡으면 성공이다.
    Result<void> TryGrow() noexcept {
        const uint32 wanted = GrownChunks() - chunkCount_;
        if (wanted == 0) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        for (uint32 made = 0; made < wanted; ++made) {
            auto added = TryAddChunk();
            if (!added && made == 0) {
                return added;
            }

            if (!added) {
                break;
            }
        }

        return Result<void>::Success();
    }

    Result<void> TryAddChunk() noexcept {
        auto chunk = UniquePtr<Chunk>::TryMake(NetAllocator());
        if (!chunk) {
            return Result<void>::Failure(chunk.Error());
        }

        // 돌려준 묶음의 자리를 먼저 쓴다.
        usize at = 0;
        while (at < chunks_.Size() && chunks_[at] != nullptr) {
            ++at;
        }

        if (at == chunks_.Size()) {
            const usize words = at / WordBits + 1;
            if (words > noted_.Size()) {
                if (auto grown = noted_.TryResize(words); !grown) {
                    return grown;
                }
            }

            if (auto grown = chunks_.TryPushBack(nullptr); !grown) {
                return grown;
            }
        }

        chunks_[at] = Move(chunk.Value());
        firstFree_ = math::Min(firstFree_, static_cast<uint32>(at));
        ++chunkCount_;
        ++emptyChunks_;
        return Result<void>::Success();
    }

    template <class IsIdle>
    void ReleaseIn(uint32 number, IsIdle&& isIdle) noexcept {
        Chunk& chunk = *chunks_[number];
        for (uint32 bits = chunk.noted; bits != 0; bits &= bits - 1) {
            const uint32 at = platform::PlatformMath::CountTrailingZeros32(bits);
            if (!isIdle(static_cast<const Page&>(chunk.pages[at]), chunk.pageOf[at] * Slots)) {
                continue;
            }

            pageOf_[chunk.pageOf[at]] = 0;
            chunk.pages[at] = Page{};
            chunk.used &= ~(uint32{1} << at);
            --pageCount_;
            emptyChunks_ += chunk.used == 0 ? 1 : 0;
            firstFree_ = math::Min(firstFree_, number);
        }

        chunk.noted = 0;
    }

    // page의 자리 + 1이다. 0이면 없다.
    Array<uint16> pageOf_{NetAllocator()};
    // 돌려준 묶음의 자리는 빈 포인터다.
    Array<UniquePtr<Chunk>> chunks_{NetAllocator()};
    // 다시 볼 page가 있는 묶음의 bitmap이다.
    Array<uint64> noted_{NetAllocator()};
    uint32 maxChunks_ = MaxChunks;
    uint32 chunkCount_ = 0;
    uint32 emptyChunks_ = 0;
    uint32 pageCount_ = 0;
    // 이 앞의 묶음에는 빈 page가 없다.
    uint32 firstFree_ = 0;
};

} // namespace rocks::net
