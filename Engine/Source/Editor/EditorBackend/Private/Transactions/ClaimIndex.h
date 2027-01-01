#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/StepClaim.h>

namespace rocks::editor {

// 단계 자리의 모음이다. 객체마다 이어 두어 겹치는 자리를 빨리 찾는다. 넣은 순서로 읽는다.
//
// 사용 예:
//   ClaimIndex kept(allocator);
//   if (auto added = kept.Add(claim, false); !added) { return added; }
//   const bool blocked = kept.FindCollision(other) != nullptr;
class ClaimIndex final {
public:
    struct Entry {
        StepClaim claim;
        // 쓰는 쪽이 정하는 뜻이다.
        bool flag = false;
        uint32 value = 0;

    private:
        friend class ClaimIndex;
        uint32 next_ = End;
    };

    explicit ClaimIndex(Allocator& allocator) noexcept : entries_(allocator), heads_(allocator) {
    }

    void Clear() noexcept {
        entries_.Clear();
        heads_.Clear();
    }

    // 오류: 할당 실패.
    Result<void> Add(const StepClaim& claim, bool flag, uint32 value = 0) noexcept {
        auto head = heads_.FindOrAdd(claim.object, End);
        if (!head) {
            return Result<void>::Failure(head.Error());
        }

        Entry entry;
        entry.claim = claim;
        entry.flag = flag;
        entry.value = value;
        entry.next_ = *head.Value().value;
        if (auto added = entries_.TryPushBack(entry); !added) {
            return added;
        }

        *head.Value().value = static_cast<uint32>(entries_.Size() - 1);
        return Result<void>::Success();
    }

    // object의 자리를 늦게 넣은 것부터 훑는다. 없으면 nullptr이다.
    Entry* First(ObjectHandle object) noexcept {
        const uint32* head = heads_.Find(object);
        return head != nullptr && *head != End ? &entries_[*head] : nullptr;
    }

    Entry* Next(const Entry& entry) noexcept {
        return entry.next_ != End ? &entries_[entry.next_] : nullptr;
    }

    // claim과 겹치는 자리다(ClaimsCollide). 객체를 없앤 자리(flag)가 있으면 그것을 먼저 준다.
    const Entry* FindCollision(const StepClaim& claim) const noexcept {
        const uint32* head = heads_.Find(claim.object);
        const Entry* found = nullptr;
        for (uint32 at = head != nullptr ? *head : End; at != End; at = entries_[at].next_) {
            const Entry& entry = entries_[at];
            if (ClaimsCollide(entry.claim, claim) && (found == nullptr || entry.flag)) {
                found = &entry;
            }
        }

        return found;
    }

    Span<const Entry> Entries() const noexcept {
        return entries_.View();
    }

private:
    static constexpr uint32 End = NumericLimits<uint32>::Max();

    Array<Entry> entries_;
    HashMap<ObjectHandle, uint32> heads_;
};

} // namespace rocks::editor
