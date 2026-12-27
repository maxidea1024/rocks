#pragma once

#include "InputKeyCategory.h"
#include "InputKeySearch.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <InputActions/InputKey.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>

namespace rocks::editor {

// 키 고르기 목록의 한 줄이다.
struct InputKeyEntry {
    explicit InputKeyEntry(Allocator& allocator) noexcept : shown(allocator) {
    }

    // 비우는 항목은 기본값(None)이다.
    input::InputKey key;
    InputKeyCategory category = InputKeyCategory::Unbound;
    Text name;
    // name을 지은 때의 언어로 푼 글자다(검색 대조).
    String shown;
};

// 고를 수 있는 키 모두다(Docs/Design/InputActions 9.5절 — UE SKeySelector의 키 트리). 분류 차례로
// 늘어서고, 분류 안에서는 축이 버튼보다 앞이며 그다음은 엔진 enum의 차례다. 비우는 항목("None")은
// 맨 끝이다. UI 없는 계산이다.
//
// 사용 예:
//   InputKeyCatalog catalog(allocator);
//   (void)catalog.TryBuild(CurrentTextContext());
//   InputKeySearch search(allocator);
//   (void)search.TryAssign("left stick");
//   Array<uint32> found(allocator);
//   (void)catalog.TryFind(search, found);  // found[0]이 Enter로 고를 키다.
class InputKeyCatalog final {
public:
    explicit InputKeyCatalog(Allocator& allocator) noexcept;

    // 이름을 context의 언어로 푼다. 메뉴를 열 때마다 짓는다(연 채 언어가 바뀌면 다음에 열 때
    // 반영된다). 오류: 할당 실패, 이름을 푸는 오류 (전에 지은 목록은 그대로다).
    Result<void> TryBuild(const TextContextSnapshot& context) noexcept;

    Span<const InputKeyEntry> Entries() const noexcept {
        return entries_.View();
    }

    // category의 줄이다(Entries()의 이어진 구간). 범위 밖 분류는 빈 구간이다.
    Span<const InputKeyEntry> EntriesOf(InputKeyCategory category) const noexcept;

    // key의 줄 번호다. 잘못된 키는 비우는 항목이다. 짓기 전에는 Entries().Size()다.
    usize Find(input::InputKey key) const noexcept;

    // search에 맞는 줄 번호를 목록 순서로 out에 쓴다(전의 내용은 지운다). 빈 검색은 모두다.
    // 오류: 할당 실패 OutOfMemory(out은 그대로다).
    Result<void> TryFind(const InputKeySearch& search, Array<uint32>& out) const noexcept;

private:
    Array<InputKeyEntry> entries_;
};

} // namespace rocks::editor
