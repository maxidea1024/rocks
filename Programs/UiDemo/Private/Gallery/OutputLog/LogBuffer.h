#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Platform/Sync.h>

namespace rocks::ui::gallery {

// Output Log 견본이 보이는 최근 줄 수다(가장 오래된 줄부터 버린다).
inline constexpr usize OutputLogLineCapacity = 1000;
// Output Log 견본이 버퍼를 다시 읽는 간격(초)이다.
inline constexpr double OutputLogRefreshSeconds = 0.2;

// 로그 스레드와 UI 스레드 사이에 최근 출력 줄만 담는 고리 버퍼다(Docs/Design/UiToolkit 16.7절 —
// 엔진 Output Log 부품은 OL1). Append는 어느 스레드에서나 부르고 줄 하나를 O(1)로 넣는다(가득 차면
// 가장 오래된 줄을 덮는다). Read는 UI 스레드가 판(revision)이 바뀌었을 때만 전체 글자를 만든다.
//
// 사용 예:
//   auto buffer = SharedPtr<LogBuffer>::TryMake(allocator, allocator);
//   (void)buffer.Value()->Append("[Info][Engine] Started");
//   uint64 revision = 0;
//   if (auto changed = buffer.Value()->Read(text, revision); changed && changed.Value()) { ... }
class LogBuffer final {
public:
    explicit LogBuffer(Allocator& allocator) noexcept;
    // 줄 하나를 더한다(복사). 할당 실패는 OutOfMemory이고 버퍼는 그대로다.
    Result<void> Append(StringView text) noexcept;
    // revision이 지금 판과 다르면 모든 줄을 줄바꿈으로 이어 text에 쓰고 revision을 갱신해 참을
    // 돌려준다(같으면 거짓). 할당 실패는 OutOfMemory다.
    Result<bool> Read(String& text, uint64& revision) noexcept;
    void Clear() noexcept;
    Allocator& GetAllocator() const noexcept;

private:
    Allocator& allocator_;
    platform::Mutex mutex_;
    // 고리 버퍼다(가득 차면 first_가 가장 오래된 줄).
    Array<String> lines_;
    usize first_ = 0;
    uint64 revision_ = 0;
};

} // namespace rocks::ui::gallery
