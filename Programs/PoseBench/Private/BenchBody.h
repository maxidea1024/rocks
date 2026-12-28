#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <IkRig/IkHierarchyInput.h>

namespace rocks::pose_bench {

// UE 마네킹과 짜임이 같은 본 70개의 몸이다(Docs/Design/IkRig 5.6절). 앞은 +X, 위는 +Z다. 실패하면
// IsReady가 거짓이다.
class BenchBody {
public:
    static constexpr usize BoneCount = 70;

    // limbScale은 팔다리의 길이에 곱한다.
    BenchBody(NamePool& names, Allocator& allocator, float limbScale) noexcept;

    bool IsReady() const noexcept {
        return isReady_ && parents_.Size() == BoneCount;
    }

    IkHierarchyInput Input() const noexcept;

    Name Intern(StringView text) noexcept;

    // 없는 이름이면 0이고 IsReady가 거짓이 된다.
    uint32 Find(StringView name) noexcept;

    Span<const Transform3f> Reference() const noexcept {
        return local_.View();
    }

    Span<const int32> Parents() const noexcept {
        return parents_.View();
    }

private:
    // side는 빈 글자, "_l", "_r"이다.
    int32 Add(StringView name, StringView side, int32 parent, const Vec3& offset) noexcept;
    void AddSpine() noexcept;
    void AddArm(double side) noexcept;
    void AddLeg(double side) noexcept;
    void AddIkBones() noexcept;

    NamePool& names_;
    Allocator& allocator_;
    Array<Name> boneNames_;
    Array<int32> parents_;
    Array<Transform3f> local_;
    float limbScale_;
    int32 pelvis_ = 0;
    int32 chest_ = 0;
    bool isReady_ = true;
};

} // namespace rocks::pose_bench
