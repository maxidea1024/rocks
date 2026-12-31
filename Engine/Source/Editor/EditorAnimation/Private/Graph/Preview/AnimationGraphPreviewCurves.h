#pragma once

#include <AnimationRuntime/CurveValue.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

// 그래프 창의 캐릭터에 덮을 커브의 값이다(Docs/Design/AnimationGraph 27.6절). 이름은 문서의 pool
// 것이다. 에셋에 적지 않는다. UI 스레드 전용이다.
//
// 사용 예(미리 보기):
//   (void)curves.Set(smile, 0.5f);
//   Array<CurveValue> given(allocator);
//   if (curves.Write(documentNames, meshNames, given)) { (void)mesh.DebugOverrideCurves(...); }
class AnimationGraphPreviewCurves final {
public:
    explicit AnimationGraphPreviewCurves(Allocator& allocator) noexcept;

    // 덮은 값이다. 덮지 않았으면 비어 있다.
    Optional<float> Find(Name curve) const noexcept;

    bool IsEmpty() const noexcept {
        return values_.IsEmpty();
    }

    // 덮은 순서의 값이다.
    const Array<CurveValue>& Values() const noexcept {
        return values_;
    }

    // 덮거나 바꾼다. 오류: 빈 이름이나 유한하지 않은 값 InvalidArgument, 할당 실패.
    Result<void> Set(Name curve, float value) noexcept;
    void Remove(Name curve) noexcept;
    void Clear() noexcept;

    // 값이 바뀔 때마다 커진다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 이름을 from에서 to의 것으로 바꿔 out에 더한다. 오류: NamePool의 오류, 할당 실패.
    Result<void> Write(NamePool& from, NamePool& to, Array<CurveValue>& out) const noexcept;

private:
    Array<CurveValue> values_;
    uint64 revision_ = 1;
};

} // namespace rocks::editor
