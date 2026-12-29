#pragma once

#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <NetBase/NetMemory.h>
#include <Platform/PlatformMath.h>

namespace rocks::net {

// 한 page에 드는 객체의 수다.
inline constexpr uint32 NetPageSlots = 8;

// 객체 번호로 찾는, 쓰는 자리만 갖는 표다. 연결마다 하나씩 둔다(Docs/Design/GameNetworking
// 7.34절). 객체의 대부분은 어느 연결에도 가지 않으므로 모든 자리를 미리 잡지 않는다.
//
// Page는 NetPageSlots칸을 담는 구조체이고, 처음 값은 constexpr로 만들 수 있어야 한다. 처음 값이
// "없음"이다. page가 없는 자리를 읽으면 그 값이 보인다.
//
// page의 주소는 ReleaseIdle이 놓을 때까지 그대로다. 놓을 수 있게 된 page는 NoteIdle로 적어 두고,
// 참조를 쥔 곳이 없는 때에 ReleaseIdle을 부른다. 할당은 TryCover, TryReserve, TryTake만 한다. 여러
// 스레드가 함께 쓰지 않는다.
//
// 사용 예:
//   struct Marks { uint16 at[NetPageSlots]{}; };
//   NetSparsePages<Marks> marks;
//   ROCKS_TRY(marks.TryCover(slotCount));
//   Marks* page = marks.TryTake(object);
//   if (page == nullptr) { return Result<void>::Failure(ErrorCode::OutOfMemory); }
//
//   page->at[object % NetPageSlots] = 3;
//   uint16 at = marks.Read(object).at[object % NetPageSlots];
//   marks.NoteIdle(object);
//   marks.ReleaseIdle([](const Marks& page, uint32 first) noexcept { return IsUnused(page); });
template <class Page>
class NetSparsePages {
public:
    // 객체 번호 0부터 slotCount - 1까지 물을 수 있게 한다. 줄이지 않는다. 실패하면 그대로다.
    Result<void> TryCover(uint32 slotCount) noexcept {
        const usize pages = (usize{slotCount} + NetPageSlots - 1) / NetPageSlots;
        return pages <= pageOf_.Size() ? Result<void>::Success() : pageOf_.TryResize(pages);
    }

    // 묶음이 하나도 없으면 하나를 잡아 둔다.
    Result<void> TryReserve() noexcept {
        return chunkCount_ != 0 ? Result<void>::Success() : TryGrow();
    }

    // 없으면 nullptr이다.
    Page* Find(uint32 index) noexcept {
        const uint32 place = pageOf_[index / NetPageSlots];
        return place != 0 ? &PageAt(place - 1) : nullptr;
    }

    // 없으면 모두가 함께 쓰는 처음 값이다.
    const Page& Read(uint32 index) const noexcept {
        const uint32 place = pageOf_[index / NetPageSlots];
        return place != 0 ? chunks_[(place - 1) / ChunkPages]->pages[(place - 1) % ChunkPages]
                          : Blank;
    }

    bool Covers(uint32 index) const noexcept {
        return index / NetPageSlots < pageOf_.Size();
    }

    bool Has(uint32 index) const noexcept {
        return pageOf_[index / NetPageSlots] != 0;
    }

    // 있는 것이나 새것을 준다. 새것은 처음 값이다. 메모리가 없으면 nullptr이고 표는 그대로다.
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
        chunk.pageOf[at] = index / NetPageSlots;
        pageOf_[index / NetPageSlots] = firstFree_ * ChunkPages + at + 1;
        ++pageCount_;
        return &chunk.pages[at];
    }

    // 이 객체의 page를 다음 ReleaseIdle이 다시 본다. page가 없으면 아무것도 하지 않는다.
    void NoteIdle(uint32 index) noexcept {
        const uint32 place = pageOf_[index / NetPageSlots];
        if (place != 0) {
            const uint32 chunk = (place - 1) / ChunkPages;
            chunks_[chunk]->noted |= uint32{1} << (place - 1) % ChunkPages;
            noted_[chunk / WordBits] |= uint64{1} << chunk % WordBits;
        }
    }

    // page가 있고, 다음 ReleaseIdle이 다시 볼 것인가.
    bool IsNoted(uint32 index) const noexcept {
        const uint32 place = pageOf_[index / NetPageSlots];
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
                visit(chunk->pages[at], chunk->pageOf[at] * NetPageSlots);
            }
        }
    }

    uint32 PageCount() const noexcept {
        return pageCount_;
    }

    usize MemoryBytes() const noexcept {
        return chunkCount_ * sizeof(Chunk) + chunks_.Capacity() * sizeof(UniquePtr<Chunk>) +
               pageOf_.Capacity() * sizeof(uint32) + noted_.Capacity() * sizeof(uint64);
    }

private:
    static constexpr uint32 ChunkPages = 32;
    static constexpr uint32 WordBits = 64;
    static constexpr uint32 AllUsed = ~uint32{0};
    static constexpr Page Blank{};

    struct Chunk {
        Page pages[ChunkPages]{};
        uint32 pageOf[ChunkPages]{}; // 객체 번호 ÷ NetPageSlots다
        uint32 used = 0;
        uint32 noted = 0;
    };

    Page& PageAt(uint32 place) noexcept {
        return chunks_[place / ChunkPages]->pages[place % ChunkPages];
    }

    // 묶음을 8분의 1 더 잡는다. 하나라도 잡으면 성공이다.
    Result<void> TryGrow() noexcept {
        const uint32 wanted = math::Max(chunkCount_ / 8, uint32{1});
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
            if (!isIdle(static_cast<const Page&>(chunk.pages[at]),
                        chunk.pageOf[at] * NetPageSlots)) {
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
    Array<uint32> pageOf_{NetAllocator()};
    // 돌려준 묶음의 자리는 빈 포인터다.
    Array<UniquePtr<Chunk>> chunks_{NetAllocator()};
    // 다시 볼 page가 있는 묶음의 bitmap이다.
    Array<uint64> noted_{NetAllocator()};
    uint32 chunkCount_ = 0;
    uint32 emptyChunks_ = 0;
    uint32 pageCount_ = 0;
    // 이 앞의 묶음에는 빈 page가 없다.
    uint32 firstFree_ = 0;
};

} // namespace rocks::net
