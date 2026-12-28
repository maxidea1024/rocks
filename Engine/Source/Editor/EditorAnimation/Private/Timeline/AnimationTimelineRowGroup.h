#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 머리 줄 하나와 거기 딸린 줄들의 접기와 거르기다(Docs/Design/AnimationComposition 13.14.5절). 줄의
// 소스(AnimationTimelineRowSource)가 하나씩 쥐고, 보이는 줄의 자리를 자기 자료의 번호로 바꾼다.
//
// 사용 예(소스의 Revision):
//   if (hasChanged) { group_.Invalidate(); }
//   const bool isBuilt = !isEditing && group_.Update(count, passes);
//   revision_ += hasChanged || isBuilt ? 1u : 0u;
//
// UI 스레드 전용이다.
class AnimationTimelineRowGroup final {
public:
    // 줄의 보이는 이름이 맞는지다(Matches). row는 딸린 줄의 번호이거나 Header다.
    using RowFilter = Delegate<bool(uint32 row)>;

    // 머리 줄을 가리키는 번호다.
    static constexpr uint32 Header = NumericLimits<uint32>::Max();

    explicit AnimationTimelineRowGroup(Allocator& allocator) noexcept;

    // 다음 Update가 줄을 다시 짓는다.
    void Invalidate() noexcept {
        needsRows_ = true;
    }

    // 지을 것이 있으면 딸린 줄 count개에서 보일 줄을 고르고 참을 돌려준다. passes는 거르는 동안에만
    // 부른다. 할당하지 못하면 줄을 비우고 Warning을 남긴 뒤 다음에 다시 짓는다. 편집 묶음이 열린
    // 동안에는 부르지 않는다. 줄의 수가 바뀌면 화면이 되돌릴 줄을 잃는다.
    bool Update(uint32 count, const RowFilter& passes) noexcept;

    // 보이는 줄의 수다. 머리 줄도 센다.
    usize Count() const noexcept {
        return rows_.Size();
    }

    bool IsHeader(usize lane) const noexcept {
        return lane < rows_.Size() && rows_[lane] == Header;
    }

    // lane에 있는 딸린 줄의 번호다. 머리 줄이거나 없는 줄이면 비어 있다.
    Optional<uint32> RowAt(usize lane) const noexcept;
    // 접히거나 걸러져 보이지 않으면 비어 있다.
    Optional<usize> LaneOf(uint32 row) const noexcept;
    Optional<usize> HeaderLane() const noexcept;

    // 머리 줄에 접는 화살표가 있는지다. 거르는 동안에는 접은 것도 펼쳐 보이므로 없다.
    bool HasArrow(uint32 count) const noexcept {
        return filter_.IsEmpty() && count > 0;
    }

    bool IsCollapsed() const noexcept {
        return isCollapsed_;
    }

    // 이름에 거르는 글이 있는지다. 대소문자를 가리지 않는다.
    bool Matches(StringView name) const noexcept {
        return name.Contains(filter_.View());
    }

    // ---- 다음 Update부터 보인다 ----

    // 머리 줄이 아니거나 거르는 중이면 아무 일도 하지 않는다.
    void SetCollapsed(usize lane, bool collapsed) noexcept;
    // 거르기를 풀고 펼친다.
    void ShowAll() noexcept;
    // 오류: 할당 실패. 이때 앞의 것이 남는다.
    Result<void> SetFilter(StringView text) noexcept;

private:
    Result<void> Build(uint32 count, const RowFilter& passes) noexcept;

    // 보이는 줄마다 딸린 줄의 번호나 Header다.
    Array<uint32> rows_;
    String filter_;
    bool isCollapsed_ = false;
    bool needsRows_ = true;
};

} // namespace rocks::editor
