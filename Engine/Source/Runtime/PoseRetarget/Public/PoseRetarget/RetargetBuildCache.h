#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <IkRig/IkRigTemplate.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 에셋 하나의 실행 사본을 여러 번 만드는 동안 함께 쓰는 것이다. RetargetVariants가 갖는다.
struct RetargetBuildCache {
    // 만든 rig다. 사본들이 함께 쓰므로 rig의 경고도 한 번만 나온다.
    struct Rig {
        ObjectHandle handle;
        SharedPtr<const IkRigTemplate> rig;
    };

    explicit RetargetBuildCache(Allocator& allocator) noexcept
        : rigs(allocator), unknownProfiles(allocator) {
    }

    Array<Rig> rigs;
    // 없다고 이미 알린 프로필의 이름이다.
    Array<Name> unknownProfiles;
    // 에셋의 잘못을 이미 알렸는지다.
    bool hasWarnedIssues = false;
};

} // namespace rocks
