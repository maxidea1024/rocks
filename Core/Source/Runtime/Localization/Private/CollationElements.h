#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 글자를 정렬 요소로 바꾼다(Docs/Design/Localization 5.11절, UCA S1–S2). 비교와 키는
// TextCollator.cpp가 한다.
namespace rocks::detail::collation {

struct Language;

// 짧은 글자는 객체 안에 두고 넘치면 allocator로 옮기는 목록이다.
template <typename T, usize InlineCapacity>
class ShortList {
public:
    explicit ShortList(Allocator& allocator) noexcept : heap_(allocator) {
    }

    ShortList(const ShortList&) = delete;
    ShortList& operator=(const ShortList&) = delete;

    Result<void> TryPushBack(T value) noexcept {
        if (size_ < InlineCapacity) {
            inline_[size_++] = value;
            return Result<void>::Success();
        }

        if (size_ == InlineCapacity) {
            if (auto moved = heap_.TryAppend(Span<const T>(inline_, InlineCapacity)); !moved) {
                return moved;
            }
        }

        if (auto pushed = heap_.TryPushBack(value); !pushed) {
            // 다음 시도가 앞부분을 다시 옮기지 않게 옮기기 전 상태로 돌린다.
            if (size_ == InlineCapacity) {
                heap_.Clear();
            }

            return pushed;
        }

        ++size_;
        return Result<void>::Success();
    }

    // index의 값을 지우고 뒤를 당긴다.
    void RemoveAt(usize index) noexcept {
        T* values = Data();
        for (usize at = index + 1; at < size_; ++at) {
            values[at - 1] = values[at];
        }

        if (size_ > InlineCapacity) {
            // 줄이는 것은 실패하지 않는다.
            const auto shrunk = heap_.TryResize(size_ - 1);
            static_cast<void>(shrunk);
            if (size_ == InlineCapacity + 1) {
                for (usize at = 0; at < InlineCapacity; ++at) {
                    inline_[at] = heap_[at];
                }

                heap_.Clear();
            }
        }

        --size_;
    }

    void Clear() noexcept {
        heap_.Clear();
        size_ = 0;
    }

    Allocator& GetAllocator() const noexcept {
        return heap_.GetAllocator();
    }

    Span<const T> View() const noexcept {
        return Span<const T>(size_ > InlineCapacity ? heap_.Data() : inline_, size_);
    }

private:
    T* Data() noexcept {
        return size_ > InlineCapacity ? heap_.Data() : inline_;
    }

    T inline_[InlineCapacity];
    Array<T> heap_;
    usize size_ = 0;
};

// 정렬 요소다. 첫째 무게 32 bit, 둘째 16 bit, 대소문자 2 bit, 셋째 14 bit(위에서부터). 무게 0은 그
// 수준에서 없는 것으로 본다.
using ElementList = ShortList<uint64, 48>;

constexpr uint32 PrimaryOf(uint64 element) noexcept {
    return static_cast<uint32>(element >> 32);
}

constexpr uint16 SecondaryOf(uint64 element) noexcept {
    return static_cast<uint16>(element >> 16);
}

// 대소문자 bit를 포함한다.
constexpr uint16 TertiaryOf(uint64 element) noexcept {
    return static_cast<uint16>(element);
}

// 대문자를 앞세우는지, 대소문자를 따로 견주는지, 부호를 뒤에서부터 견주는지다(언어 설정).
struct CompareRules {
    bool upperFirst = false;
    bool caseLevel = false;
    bool backwardsSecondary = false;
};

CompareRules RulesOf(const Language* language) noexcept;

// 비교형 키의 언어다. 없으면 null이다.
const Language* FindLanguage(StringView key) noexcept;

// NFD인 nfd의 요소를 out에 붙인다. 묶음 순서(reorder)와 문장 부호 무시(shifted)까지 적용한 값이다.
// 오류: 잘못된 UTF-8 InvalidArgument, 할당 실패(out은 버린다).
Result<void> TryAppendElements(const Language* language, StringView nfd, ElementList& out) noexcept;

} // namespace rocks::detail::collation
