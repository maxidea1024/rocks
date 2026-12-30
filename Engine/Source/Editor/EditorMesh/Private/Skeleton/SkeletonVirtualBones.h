#pragma once

#include <Animation/Skeleton.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

// 스켈레톤의 가상 본 배열을 고치는 규칙이다(Docs/Design/MeshEditor 17.9절 MX9e1). 배열의 차례는
// 지킨다: 가상 본의 소스와 타깃은 본이거나 앞에 있는 가상 본이다.
namespace rocks::editor {

// name인 가상 본이다(없으면 null).
const VirtualBone* FindVirtualBone(Span<const VirtualBone> bones, Name name) noexcept;

// source에서 target으로 가는 가상 본이 있는지다.
bool HasVirtualBone(Span<const VirtualBone> bones, Name source, Name target) noexcept;

// 소스와 타깃이 모두 같은 가상 본이 둘 있는지다. 스켈레톤 검증이 거절하는 배열이다.
bool HasRepeatedVirtualBone(Span<const VirtualBone> bones) noexcept;

// from의 이름을 to로 바꾼다. from을 소스나 타깃으로 쓰는 가상 본도 to를 쓴다.
void RenameVirtualBone(Span<VirtualBone> bones, Name from, Name to) noexcept;

// name을 빼고 뺀 것을 돌려준다(없으면 빈 값). name을 소스로 쓰던 것은 뺀 것의 소스를, 타깃으로 쓰던
// 것은 뺀 것의 타깃을 쓴다. 같은 쌍이 둘이 될 수 있으므로 HasRepeatedVirtualBone으로 본다.
Optional<VirtualBone> RemoveVirtualBone(Array<VirtualBone>& bones, Name name) noexcept;

// 가상 본의 이름을 접두사 글자("VB")와 사용자가 고치는 뒷부분으로 나눈다. 접두사가 없는 이름이면
// 앞은 비고 뒤가 이름 전체다.
//
// 사용 예:
//   const VirtualBoneNameParts parts = SplitVirtualBoneName("VB hand"); // "VB", "hand"
struct VirtualBoneNameParts {
    StringView prefix;
    StringView rest;
};
VirtualBoneNameParts SplitVirtualBoneName(StringView name) noexcept;

} // namespace rocks::editor
