#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

// 덮어쓴 morph 가중치 하나다.
struct MorphTargetWeight {
    Name target{};
    float weight = 0.0f;
};

// 메시 창이 미리보기에 덮어쓴 morph 가중치들이다(Docs/Design/MeshEditor 17.10절 MX9f1 4). 여기 없는
// morph는 Auto다. 순수한 값이라 에셋을 고치지 않는다.
//
// 사용 예:
//   MorphTargetWeights weights(allocator);
//   ROCKS_RETURN_IF_ERROR(weights.Set(selected, 0.5f));
//   const Optional<float> smile = weights.Find(smileName);   // 비었으면 Auto
class MorphTargetWeights final {
public:
    explicit MorphTargetWeights(Allocator& allocator) noexcept : values_(allocator) {
    }

    Span<const MorphTargetWeight> View() const noexcept {
        return values_.View();
    }

    // target의 덮어쓴 값이다. 빈 값이면 Auto다.
    Optional<float> Find(Name target) const noexcept;

    // targets 모두에 weight를 쓴다. 달라진 것이 있으면 참이다. 오류: 할당 실패(아무것도 바꾸지
    // 않는다).
    Result<bool> Set(Span<const Name> targets, float weight) noexcept;

    // targets를 Auto로 되돌린다. 달라진 것이 있으면 참이다.
    bool Remove(Span<const Name> targets) noexcept;

private:
    usize IndexOf(Name target) const noexcept;

    Array<MorphTargetWeight> values_;
};

} // namespace rocks::editor
