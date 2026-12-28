#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 미리 보기 화면에 잠시 보이는 애니메이션 이벤트의 이름이다(Docs/Design/AnimationGraph 23.5절).
// World를 모른다. 이름마다 2초 보이고, 같은 이름이 이어지면 한 줄에 수를 센다. 새것이 아래다.
//
// 사용 예:
//   (void)events.Add("Footstep");   // clipEvent의 처리기
//   events.Advance(seconds);         // 재생하는 동안 흐른 실제 시간
//   if (events.Revision() != shown) { String text(allocator); (void)events.Write(text); ... }
//
// 스레드: UI 스레드 전용이다.
class AnimationPreviewEvents final {
public:
    static constexpr usize MaxLines = 5;
    static constexpr double ShownSeconds = 2.0;

    explicit AnimationPreviewEvents(Allocator& allocator) noexcept;

    AnimationPreviewEvents(const AnimationPreviewEvents&) = delete;
    AnimationPreviewEvents& operator=(const AnimationPreviewEvents&) = delete;

    // name을 새로 보인다. 마지막 줄과 같은 이름이면 그 줄의 수를 늘리고 시간을 다시 센다. 줄이
    // 넘치면 가장 오래된 것을 지운다. 오류: 할당 실패(이 이름만 보이지 않는다).
    Result<void> Add(StringView name) noexcept;

    // seconds만큼 지났다. 시간이 다 된 줄을 지운다.
    void Advance(double seconds) noexcept;

    void Clear() noexcept;

    bool IsEmpty() const noexcept {
        return lines_.IsEmpty();
    }

    // 보일 글이 바뀔 때마다 커진다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 줄을 줄바꿈으로 이어 out에 쓴다. 이어진 것은 "Footstep x3"이다. 오류: 할당 실패.
    Result<void> Write(String& out) const noexcept;

private:
    struct Line {
        String name;
        uint32 count = 1;
        double left = 0.0;
    };

    Allocator& allocator_;
    Array<Line> lines_;
    uint64 revision_ = 0;
};

} // namespace rocks::editor
