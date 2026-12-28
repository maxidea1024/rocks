#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueComponent.h>
#include <ControlRigTools/ControlRigNodePin.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks {

// 문서의 핀 이름이 가리키는 것이다. 이름의 모양은 "핀[.Out][.성분]"이다. ".Out"은 InOut 핀의
// 출력이다. 문서의 핀은 이름이 하나뿐이어야 해서 입력과 다르게 적는다.
//
// 예: "Transform.Translation.X", "Values.Out"
struct ControlRigPinPath {
    // 핀의 목록에서의 번호다.
    uint32 pin = 0;
    bool isOutput = false;
    RigValueComponent component = RigValueComponent::Whole;
};

// InOut 핀의 출력의 이름에 붙는 글이다.
inline constexpr StringView ControlRigOutputSuffix = ".Out";

// key가 가리키는 핀을 pins에서 찾는다(대소문자 무시). 없으면 거짓이다.
ROCKS_CONTROLRIGTOOLS_API bool FindControlRigPin(Span<const ControlRigNodePin> pins, StringView key,
                                                 ControlRigPinPath& out) noexcept;

// pin의 문서 핀을 모두 out에 더한다: 입력, 입력의 성분, 출력, 출력의 성분이다. copiesNames면 화면의
// 이름을 out이 갖는다.
//
// 오류: 이름을 만들 수 없음, 핀이 너무 많거나 이름이 겹침, 할당 실패.
ROCKS_CONTROLRIGTOOLS_API Result<void> AddControlRigDocumentPins(const ControlRigNodePin& pin,
                                                                 NamePool& names, bool copiesNames,
                                                                 nodegraph::PinList& out) noexcept;

} // namespace rocks
