#pragma once

#include <Base/Types.h>
#include <ControlRig/RigArray.h>
#include <ControlRig/RigValueType.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 에셋과 문서에 적는 rig 값이나 배열이다(Docs/Design/ControlRig 8.1절). 타입은 이것을 갖는 쪽이
// 안다. 둘 다 비어 있으면 값은 타입의 기본값이고 배열은 빈 배열이다.
//
// 예: Vec3 배열 {(1, 2, 3), (4, 5, 6)}은 numbers가 여섯이고 names는 비어 있다. 요소 하나는
// numbers가 종류 하나이고 names가 이름 하나다.
ROCKS_STRUCT()
struct ControlRigValue {
    ROCKS_GENERATED_BODY()

    explicit ControlRigValue(Allocator& allocator) noexcept : numbers(allocator), names(allocator) {
    }

    // 원소마다 RigValueLayout::numberCount개다. Name은 없고 Element는 종류 하나다.
    ROCKS_PROPERTY(MaxElements = 1048576) Array<double> numbers;
    // Name과 Element의 원소마다 하나다.
    ROCKS_PROPERTY() Array<Name> names;
};

// 적은 값을 읽어 out을 채운다. 배열이 아니면 out의 원소는 하나다. out의 타입은 type으로 바뀐다.
//
// 오류: InvalidArgument(개수가 타입과 맞지 않음, 타입의 값이 될 수 없는 수, 배열이
// RigArray::MaxCount보다 김), 할당 실패. 실패하면 out의 내용은 정해지지 않는다.
ROCKS_CONTROLRIG_API Result<void> ReadControlRigValue(const ControlRigValue& value,
                                                      RigValueType type, bool isArray,
                                                      RigArray& out) noexcept;

} // namespace rocks
