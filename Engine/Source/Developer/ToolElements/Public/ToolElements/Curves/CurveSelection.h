#pragma once

#include <Core/Containers/HashSet.h>
#include <ToolElements/Curves/CurveKeyRef.h>

namespace rocks::ui {

// 곡선 화면에서 고른 키와 접선 손잡이다(Docs/Design/UiToolkit 53.12.4절 — UE
// FCurveEditorSelection). 핸들만 갖고 있어 키를 옮겨도 그대로다. 사라진 키를 빼는 일은 CurveView가
// 한다.
//
// 사용 예:
//   CurveSelection selection(allocator);
//   (void)selection.Add({curve, key});
//   if (selection.Contains({curve, key})) { ... }
class ROCKS_TOOLELEMENTS_API CurveSelection {
public:
    explicit CurveSelection(Allocator& allocator) noexcept;

    bool IsEmpty() const noexcept;
    usize Size() const noexcept;
    bool Contains(const CurveKeyRef& ref) const noexcept;
    // 키 자신이나 그 접선 손잡이 가운데 하나라도 골랐는지다. 키 단위 명령(삭제·맞춤·접선 방식)은
    // 이것으로 고른 키를 정한다(UE와 같다).
    bool ContainsKey(CurveId curve, CurveKeyHandle key) const noexcept;
    // 고른 키의 수다. 한 키의 손잡이를 여럿 골라도 하나로 센다.
    usize KeyCount() const noexcept;

    // 이미 있으면 그대로 성공이다. 오류: 할당 실패 OutOfMemory.
    Result<void> Add(const CurveKeyRef& ref) noexcept;
    // 없으면 아무 일도 하지 않는다.
    void Remove(const CurveKeyRef& ref) noexcept;
    // 있으면 빼고 없으면 더한다.
    Result<void> Toggle(const CurveKeyRef& ref) noexcept;
    void RemoveCurve(CurveId curve) noexcept;
    void Clear() noexcept;

    // 고른 자리마다 부른다(순서는 정해져 있지 않다). 부르는 동안 선택을 바꾸지 않는다.
    template <typename Callback>
    void ForEach(Callback&& callback) const noexcept {
        refs_.ForEach(callback);
    }

private:
    HashSet<CurveKeyRef> refs_;
};

} // namespace rocks::ui
