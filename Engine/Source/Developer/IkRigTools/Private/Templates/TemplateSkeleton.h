#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class Allocator;
class IkHierarchy;
class NamePool;

// 템플릿과 견줄 수 있게 이름을 다듬은 뼈대다(Docs/Design/IkRig 6.5절 — UE FAbstractHierarchy). 모든
// 본에 든 앞부분("mixamorig:" 등)을 뺀다. 가상 본은 넣지 않는다. 이름은 대소문자를 가리지 않고
// 견준다.
//
//   TemplateSkeleton skeleton(allocator);
//   if (auto filled = skeleton.Fill(hierarchy, names); !filled) { return filled; }
//   const int32 hips = skeleton.Find("Hips");
class TemplateSkeleton {
public:
    explicit TemplateSkeleton(Allocator& allocator) noexcept;

    // names는 hierarchy의 이름을 만든 pool이다. 오류: 이름을 읽지 못함(pool의 오류), OutOfMemory.
    // 실패하면 비어 있다.
    Result<void> Fill(const IkHierarchy& hierarchy, NamePool& names) noexcept;

    // 본의 번호는 hierarchy의 것과 같다.
    uint32 BoneCount() const noexcept {
        return static_cast<uint32>(bones_.Size());
    }

    // 앞부분을 뺀 이름이다. 다음 Fill까지 유효하다.
    StringView BoneName(uint32 bone) const noexcept;

    int32 ParentIndex(uint32 bone) const noexcept {
        return bones_[bone].parent;
    }

    // 없으면 −1이다. O(본 수).
    int32 Find(StringView name) const noexcept;

    // ancestor가 bone의 조상이거나 같은 본이면 참이다.
    bool IsAncestorOrSelf(uint32 ancestor, uint32 bone) const noexcept;

private:
    struct Bone {
        uint32 begin = 0;
        uint32 bytes = 0;
        int32 parent = -1;
    };

    Result<void> ReadNames(const IkHierarchy& hierarchy, NamePool& names) noexcept;
    void RemoveCommonPrefix() noexcept;

    String text_;
    Array<Bone> bones_;
};

} // namespace rocks
