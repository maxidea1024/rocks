#pragma once

#include <Base/TypeTraits.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

// 편집기가 값이 같은지 알아보는 해시에 값 하나를 더한다. 실수는 비트로 센다. 저장하지 않는다.
// Name의 번호는 실행할 때마다 다르다.
//
// 사용 예:
//   ContentHasher hasher;
//   AddHashedValue(hasher, event.time);
//   AddHashedValue(hasher, event.name);
//   const ContentHash hash = hasher.Finish();
namespace rocks::editor {

// 구조체는 받지 않는다. 사이의 빈 byte는 값이 정해져 있지 않다.
template <class T>
    requires(IsFloatingPointV<T> || IsIntegralV<T> || IsEnumV<T>)
void AddHashedValue(ContentHasher& hasher, const T& value) noexcept {
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)));
}

// 보이는 글의 대소문자까지 센다.
inline void AddHashedValue(ContentHasher& hasher, const Name& name) noexcept {
    AddHashedValue(hasher, name.domain);
    AddHashedValue(hasher, name.id);
    AddHashedValue(hasher, name.displayId);
    AddHashedValue(hasher, name.number);
    AddHashedValue(hasher, name.kind);
}

} // namespace rocks::editor
