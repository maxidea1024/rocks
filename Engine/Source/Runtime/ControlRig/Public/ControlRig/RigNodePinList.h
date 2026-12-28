#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodePin.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks {

// 노드 하나의 핀을 모으는 목록이다. 속성에 따라 핀이 달라지는 노드의 describePins가 여기에 더한다.
//
// 사용 예:
//   for (uint32 index = 0; index < count; ++index) {
//       auto key = pins.NumberedKey("Item", index);
//       if (!key) { return Result<void>::Failure(key.Error()); }
//       if (auto added = pins.Add(RigInputPin(key.Value(), RigValueType::Vec3)); !added) {
//           return added;
//       }
//   }
class ROCKS_CONTROLRIG_API RigNodePinList {
public:
    // 노드 하나의 핀 수의 상한이다.
    static constexpr usize MaxPins = 256;
    // 문서에 보이는 핀 수의 상한이다. 성분의 핀도 세고 InOut은 둘로 센다.
    static constexpr usize MaxDocumentPins = nodegraph::MaxPinsPerNode;

    explicit RigNodePinList(Allocator& allocator) noexcept : pins_(allocator), texts_(allocator) {
    }

    // 끝에 더한다. 오류: 핀이 규칙에 맞지 않음(key가 비었거나 겹침, 기본값을 읽을 수 없음, 핀이
    // 너무 많음) InvalidArgument, 할당 실패. 실패하면 목록은 그대로다.
    Result<void> Add(const RigNodePin& pin) noexcept;

    // 글 뒤에 번호를 붙인 이름이다. 예: NumberedKey("Item", 2)는 "Item2"다. 목록이 갖는다.
    Result<StringView> NumberedKey(StringView text, uint32 number) noexcept;

    Span<const RigNodePin> View() const noexcept {
        return pins_.View();
    }

    void Clear() noexcept {
        documentPinCount_ = 0;
        pins_.Clear();
        texts_.Clear();
    }

private:
    usize documentPinCount_ = 0;
    Array<RigNodePin> pins_;
    // 글마다 따로 할당하므로 목록이 커져도 앞의 글이 옮겨지지 않는다.
    Array<Array<char>> texts_;
};

} // namespace rocks
