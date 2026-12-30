#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Object/SoftObjectRef.h>
#include <World/SoftEntityId.h>

namespace rocks {

class NamePool;

// 메시 포트(StaticMesh·SkeletalMesh)가 같이 쓰는 칸 비교·복사다(Docs/Design/Plume/09-DataPorts/
// 09.20-Pu8g3StaticMeshPort.ko.md 9.20.2절 Equals·CopyToInternal·MakeRuntime).
namespace plume_port_fields {

template <class T>
bool SameRef(const SoftObjectRef<T>& a, const SoftObjectRef<T>& b) noexcept {
    return a.asset == b.asset && a.objectPath.View() == b.objectPath.View();
}

bool SameActor(const SoftEntityId& a, const SoftEntityId& b) noexcept;

template <class T>
bool SameValues(const Array<T>& a, const Array<T>& b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (!(a[index] == b[index])) {
            return false;
        }
    }

    return true;
}

// to를 from 값으로 바꾼다. 오류: 할당 실패(to는 빈 채로 남을 수 있다).
template <class T>
Result<void> CopyValues(const Array<T>& from, Array<T>& to) noexcept {
    to.Clear();
    return to.TryAppend(from.View());
}

// 오류: 할당 실패.
Result<void> CopyActor(const SoftEntityId& from, SoftEntityId& to) noexcept;

// 이름표 names의 name을 글 out으로 옮긴다(None이면 빈 글). 오류: None이 아닌데 names가 null이면
// InvalidArgument, 이름표 lease·할당 실패.
Result<void> NameText(NamePool* names, Name name, String& out) noexcept;

// 이름마다 NameText로 옮겨 out을 바꾼다(차례 그대로 — None은 빈 글). 오류는 NameText와 같다.
Result<void> NameTexts(NamePool* names, Span<const Name> from, Array<String>& out) noexcept;

} // namespace plume_port_fields

} // namespace rocks
