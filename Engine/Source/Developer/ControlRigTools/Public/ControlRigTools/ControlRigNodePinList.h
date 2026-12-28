#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRigTools/ControlRigNodePin.h>
#include <ControlRigTools/ControlRigPinTypeTable.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 문서의 노드 하나가 갖는 rig 핀의 목록이다. 성분의 핀은 들어 있지 않다. 목록은 핀의 글도 갖는다.
class ROCKS_CONTROLRIGTOOLS_API ControlRigNodePinList {
public:
    ControlRigNodePinList(Allocator& allocator, const ControlRigPinTypeTable& types) noexcept
        : types_(types), pins_(allocator), texts_(allocator), source_(allocator) {
    }

    // 끝에 더한다. 타입 번호는 pin에서 구한다. 오류: 핀이 너무 많음 InvalidArgument, 할당 실패.
    Result<void> Add(const RigNodePin& pin) noexcept;

    // 열거형을 이름으로만 아는 핀을 더한다. 나머지는 위와 같다.
    Result<void> Add(const RigNodePin& pin, nodegraph::PinTypeId type) noexcept;

    // 두 글을 이은 글이다. 목록이 갖는다. 오류: 할당 실패.
    Result<StringView> Join(StringView first, StringView second) noexcept;

    // 글 뒤에 번호를 붙인 글이다. 예: Join("Value", 2)는 "Value2"다.
    Result<StringView> Join(StringView text, uint32 number) noexcept;

    Span<const ControlRigNodePin> View() const noexcept {
        return pins_.View();
    }

    const ControlRigPinTypeTable& Types() const noexcept {
        return types_;
    }

    // 실행 등록표의 노드가 핀을 모으는 자리다. 여기에 모은 뒤 Add로 옮긴다.
    RigNodePinList& Source() noexcept {
        return source_;
    }

    void Clear() noexcept {
        pins_.Clear();
        texts_.Clear();
        source_.Clear();
    }

private:
    const ControlRigPinTypeTable& types_;
    Array<ControlRigNodePin> pins_;
    // 글마다 따로 할당하므로 목록이 커져도 앞의 글이 옮겨지지 않는다.
    Array<Array<char>> texts_;
    RigNodePinList source_;
};

} // namespace rocks
