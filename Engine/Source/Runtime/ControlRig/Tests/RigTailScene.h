#pragma once

#include "RigNodeCase.h"
#include "RigSpatialRandom.h"

#include <Core/Containers/Span.h>

namespace rocks::rig_test {

// 몸통 하나에 본을 차례로 이은 꼬리와, 그것을 첫 입력으로 받는 노드 하나다. 실행 핀을 뺀 첫 핀이
// Items여야 한다.
struct TailScene : RigNodeProbe {
    static constexpr uint32 MaxLinks = 8;

    // locals는 부모에서 본 본들의 변환이다. +X로 떨어뜨리면 본의 +X가 다음 본을 본다.
    TailScene(StringView key, Span<const Transform3d> locals,
              const RigNodeSettings& settings = {}) noexcept
        : RigNodeProbe(key, RigValueType::Float, settings),
          count(static_cast<uint32>(locals.Size())) {
        body = Bone("body", NoElement, Turned(10.0, 20.0, 30.0, 5.0));
        for (uint32 link = 0; link < count; ++link) {
            links[link] =
                Bone(Numbered("link", link), link == 0 ? body : links[link - 1], locals[link]);
            before[link] = Global(links[link]);
        }

        AimLinks(count);
    }

    // 처음부터 used개를 Items에 넣는다.
    void AimLinks(uint32 used) noexcept {
        const RigValueSlot items = Input(0);
        CHECK(items.Resize(used));
        for (uint32 link = 0; link < used; ++link) {
            items.Values<RigElementRef>()[link] = RefTo(links[link]);
        }
    }

    Transform3d Link(uint32 link) noexcept {
        return Global(links[link]);
    }

    Vec3d Place(uint32 link) noexcept {
        return Link(link).translation;
    }

    void MustRun() noexcept {
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
    }

    // 이 오류로 끝나고 꼬리는 그대로인지다.
    bool Refuses(RigNodeError error) noexcept {
        const RigExecuteResult result = Run();
        return result.isComplete && result.failureCount == 1 &&
               result.firstFailure.error == error && IsUnchanged();
    }

    bool IsUnchanged() noexcept {
        for (uint32 link = 0; link < count; ++link) {
            const Transform3d now = Link(link);
            if (now.translation != before[link].translation ||
                now.rotation != before[link].rotation || now.scale != before[link].scale) {
                return false;
            }
        }

        return true;
    }

    uint32 count = 0;
    uint32 body = 0;
    uint32 links[MaxLinks] = {};
    Transform3d before[MaxLinks];
};

// 굽은 꼬리의 본들이다. 마디의 길이는 5에서 15다. 짝수 번째마다 비틀려 있다.
struct RandomTail {
    explicit RandomTail(SpatialRandom& random) noexcept {
        for (uint32 link = 0; link < Count; ++link) {
            locals[link] = Turned(random.Between(-50.0, 50.0), random.Between(-50.0, 50.0),
                                  link % 2 == 0 ? random.Between(-60.0, 60.0) : 0.0,
                                  random.Between(5.0, 15.0));
        }
    }

    static constexpr uint32 Count = 6;
    Transform3d locals[Count];
};

} // namespace rocks::rig_test
