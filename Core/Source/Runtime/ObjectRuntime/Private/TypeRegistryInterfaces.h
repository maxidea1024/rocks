#pragma once

#include <Object/RuntimeTypeOps.h>

// 클래스 등록의 interface 구현 표 검사·블록 배치·복사다(Docs/Design/InterfaceReflection.ko.md
// IR-D4·IR-D5 — 정의는 TypeRegistryInterfaces.cpp). 레코드가 필요한 검사(등록된 interface·slot
// 수·조상 항목·EditorOnly)는 TypeRegistry::Register가 잠금 안에서 한다.
namespace rocks::detail {

// 레코드 블록 안 interface 배열의 배치다. ValidateInterfaceList가 수를 세고, Place가 주어진 위치
// 뒤에 세 배열(InterfaceImplSchema·slot FunctionId·interface 레코드 포인터)의 위치를 정해 끝 위치를
// 돌려준다.
struct InterfaceBlockLayout {
    usize count = 0;
    usize slotCount = 0;
    usize schemaOffset = 0;
    usize slotsOffset = 0;
    // interface 레코드 포인터 배열(의존 계수 — TypeRegistry::Record::interfaceTypes)이다.
    usize typesOffset = 0;

    usize Place(usize offset) noexcept;
};

// 구현 표의 모양을 검사한다. 표가 MaxClassInterfaces를 넘으면 CapacityExceeded, 그 밖의
// 위반(0 interface ID, 같은 interface 두 번, 알 수 없는·IF3 전의 플래그, 0 slot ID,
// -ops.size < thisOffset < ops.size 밖)은 InvalidArgument다.
Result<InterfaceBlockLayout> ValidateInterfaceList(const TypeSchema& schema,
                                                   const RuntimeTypeOps& ops) noexcept;

// derived의 구현 표가 base 표를 앞부분으로 그대로(interface·offset·slot·flag) 싣는지다.
bool InheritsInterfaces(const TypeSchema& base, const TypeSchema& derived) noexcept;

// 검사를 마친 구현 표를 block(layout으로 배치한 레코드 블록)에 복사하고 복사본의 span을
// interfaces에 둔다(항목의 slots도 블록 안 복사본을 가리킨다).
void CopyInterfaces(const InterfaceBlockLayout& layout, uint8* block, const TypeSchema& schema,
                    Span<const InterfaceImplSchema>& interfaces) noexcept;

} // namespace rocks::detail
