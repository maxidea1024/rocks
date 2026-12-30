#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

class TypeRegistry;

// 진단에 쓰는 enum 이름이다. 비었으면 "none", 등록되지 않았으면 id다(할당이 실패하면 비어 있다).
String StateTreeEnumLabel(TypeRegistry& types, Allocator& allocator, const Guid& type) noexcept;

} // namespace rocks
