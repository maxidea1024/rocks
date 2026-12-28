#pragma once

#include <Base/Types.h>

// cluster나 계층 노드의 칸이 쓰는 본의 집합이다(Docs/Design/Polyte 8.3절).
namespace rocks::polyte_build {

// 한 집합에 적는 본의 수다. 넘치면 목록을 두지 않고 인스턴스의 상자로 거른다.
inline constexpr uint32 PolyteBoneSetSize = 16;

// 본 번호의 오름차순 목록이다.
//
// 사용 예:
//   BoneSet bones;
//   bones.Add(3);
//   bones.Merge(other);
//   for (uint32 index = 0; index < bones.Count(); ++index) { Use(bones[index]); }
class ROCKS_POLYTEBUILD_API BoneSet {
public:
    // 넘쳤으면 0이다.
    uint32 Count() const noexcept {
        return overflow_ ? 0 : count_;
    }

    uint16 operator[](uint32 index) const noexcept {
        return bones_[index];
    }

    void Add(uint16 bone) noexcept;

    // 어느 한쪽이 넘쳤으면 합친 것도 넘친 것이다.
    void Merge(const BoneSet& other) noexcept;

private:
    uint16 bones_[PolyteBoneSetSize] = {};
    uint32 count_ = 0;
    bool overflow_ = false;
};

} // namespace rocks::polyte_build
