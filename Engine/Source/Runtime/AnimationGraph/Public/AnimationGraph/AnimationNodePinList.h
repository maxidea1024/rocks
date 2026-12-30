#pragma once

#include <AnimationGraph/AnimationNodePin.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

// 노드 하나의 핀 목록이다(고정 핀 뒤에 속성에서 나온 핀). CollectAnimationNodePins가 채우고,
// AnimationNodeType::describePins가 Add로 더한다.
//
// 수명: 핀의 글자는 복사하지 않는다. 노드 모듈의 정적 자료, 속성 바이트, JoinText의 글을 가리킨다.
class ROCKS_ANIMATIONGRAPH_API AnimationNodePinList {
public:
    // 노드 하나의 핀 수 상한이다.
    static constexpr uint32 MaxPins = 256;

    explicit AnimationNodePinList(Allocator& allocator) noexcept
        : pins_(allocator), texts_(allocator) {
    }

    // 핀을 끝에 더한다. 오류: key가 비었거나 이미 있거나(대소문자 무시) 상한을 넘으면
    // InvalidArgument, 할당 실패. 실패하면 목록은 그대로다.
    Result<void> Add(const AnimationNodePin& pin) noexcept;

    // 두 글자를 이은 글이다. 핀의 key와 displayName에 쓴다. 목록을 비우거나 없앨 때까지 유효하고,
    // 목록을 옮기면 함께 간다. 오류: 할당 실패.
    //
    //   auto key = pins.JoinText(goal, ".Position");       // "LeftHand.Position"
    //   if (!key) { return Result<void>::Failure(key.Error()); }
    //   return pins.Add(AnimationInputPin(key.Value(), AnimationPinType::Vec3));
    Result<StringView> JoinText(StringView first, StringView second) noexcept;

    Span<const AnimationNodePin> View() const noexcept {
        return pins_.View();
    }

    void Clear() noexcept {
        pins_.Clear();
        texts_.Clear();
    }

private:
    Array<AnimationNodePin> pins_;
    // 글마다 따로 할당하므로 목록이 커져도 앞의 글이 옮겨지지 않는다.
    Array<Array<char>> texts_;
};

} // namespace rocks
