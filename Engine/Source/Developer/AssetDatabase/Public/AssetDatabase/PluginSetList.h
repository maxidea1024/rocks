#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 플러그인 모듈이 이름을 붙여 올린 함수의 목록이다(Docs/Design/BuildTargets 3.13절). 임포터, 에셋
// 타입 hook, 쿠킹 처리기의 등록부가 함께 쓴다. 더한 순서를 지킨다. 스레드: 등록부의 계약을
// 따른다(로더 스레드).
//
// 사용 예(등록부 안):
//   PluginSetList<AssetImporterSetFunction> sets_;
//   for (const auto& entry : sets_.Entries()) { entry.function(entry.state, table, tokens); }
template <class Function>
class PluginSetList {
public:
    struct Entry {
        StringView name;
        Function function = nullptr;
        void* state = nullptr;
    };

    // allocator는 목록 저장소용이며 이 객체보다 오래 산다.
    explicit PluginSetList(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // name(사람이 읽는 묶음 이름)으로 function을 더한다. name의 글자와 state는 Remove할 때까지
    // 산다. 오류: 빈 이름·null 함수 InvalidArgument, 같은 이름 AlreadyExists, 할당 실패(목록은
    // 그대로다).
    Result<void> Add(StringView name, Function function, void* state) noexcept {
        if (name.IsEmpty() || function == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const Entry& entry : entries_) {
            if (entry.name == name) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }

        return entries_.TryPushBack(Entry{name, function, state});
    }

    // name 묶음을 뺀다. 남은 순서를 지킨다. 없으면 거짓이다.
    bool Remove(StringView name) noexcept {
        usize at = 0;
        while (at < entries_.Size() && entries_[at].name != name) {
            ++at;
        }

        if (at == entries_.Size()) {
            return false;
        }

        for (; at + 1 < entries_.Size(); ++at) {
            entries_[at] = entries_[at + 1];
        }

        (void)entries_.TryPopBack();
        return true;
    }

    // 더한 순서의 묶음이다. 다음 Add나 Remove까지 유효하다.
    Span<const Entry> Entries() const noexcept {
        return entries_.View();
    }

    usize Count() const noexcept {
        return entries_.Size();
    }

private:
    Array<Entry> entries_;
};

} // namespace rocks
