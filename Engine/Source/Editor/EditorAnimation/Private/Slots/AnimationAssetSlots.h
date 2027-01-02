#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class NamePool;

} // namespace rocks

namespace rocks::editor {

// 열린 컴포지션이나 애니메이션 그래프가 지금 쓰는 슬롯이다(ReadAnimationAssetSlots).
struct AnimationAssetSlots {
    explicit AnimationAssetSlots(Allocator& allocator) noexcept : slots(allocator) {
    }

    // 비었을 수 있다.
    ObjectHandle skeleton{};
    // 같은 이름이 여러 번 있을 수 있다. 이름 pool에 없는 이름은 어느 스켈레톤에도 없으므로 뺀다.
    Array<Name> slots;
    // slots에 없는 슬롯을 더 쓸 수 있다. 읽을 수 없는 노드가 있는 그래프나, 부모를 쓸 수 없는 파생
    // 컴포지션이다.
    bool isIncomplete = false;
};

// 슬롯을 쓰는 에셋의 타입인지다: 컴포지션과 애니메이션 그래프.
bool UsesAnimationSlots(TypeId type) noexcept;

// text의 이름을 slots에 더한다. 빈 이름과 pool에 없는 이름은 더하지 않는다.
Result<void> AddAnimationSlotName(const NamePool& names, StringView text,
                                  Array<Name>& slots) noexcept;

// 열린 에셋의 대표 객체에서 읽는다. 파생 컴포지션은 부모의 슬롯을 쓴다. out은 새로 만든 것이다.
// 오류: UsesAnimationSlots가 거짓인 타입 InvalidArgument, 이름 pool이 없음 NotReady, 풀리지 않는
// 객체, 할당 실패.
//
// 사용 예:
//   AnimationAssetSlots used(allocator);
//   if (auto read = ReadAnimationAssetSlots(packages, object, type, used); !read) { return read; }
Result<void> ReadAnimationAssetSlots(EditorPackageSet& packages, ObjectHandle object, TypeId type,
                                     AnimationAssetSlots& out) noexcept;

} // namespace rocks::editor
