#pragma once

#include "RigNodeProbe.h"

#include <ControlRig/RigConnections.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::rig_test {

// 모듈의 요소를 더한다. 이름은 "모듈/shortName"이다.
inline uint32 AddOwned(RigScene& scene, uint32 module, RigElementKind kind, StringView shortName,
                       uint32 parent, const Transform3d& local) noexcept {
    StringBuilder<64> text(scene.allocator);
    const auto owner = scene.names.Acquire(scene.hierarchy.ModuleName(module));
    CHECK(owner && text.TryAppendFormat("{}/{}", owner.Value().View(), shortName));
    const Name full = scene.Text(text.View());
    const auto added = kind == RigElementKind::Bone ? scene.builder.AddBone(full, parent, local)
                       : kind == RigElementKind::Socket
                           ? scene.builder.AddSocket(full, parent, local)
                           : scene.builder.AddPivot(full, parent, local);
    CHECK(added && scene.builder.SetModule(added.Value(), module, scene.Text(shortName)));
    return added ? added.Value() : NoElement;
}

// 바탕의 본 둘에 팔 모듈 둘을 붙인 계층에서 노드 하나를 부른다. 두 팔의 요소는 짧은 이름이 같고,
// hand는 바탕에도 있다. spine이 두 팔의 부모 모듈이다.
struct RigModuleScene : RigNodeProbe {
    explicit RigModuleScene(StringView key, RigValueType any = RigValueType::Float,
                            const RigNodeSettings& settings = {},
                            RigEvent runEvent = RigEvent::Forward) noexcept
        : RigNodeProbe(key, any, settings, runEvent), connections(allocator) {
        const RigElementKey target = hierarchy.Key(rightHand);
        CHECK(connections.Add(Text("grip"), Span<const RigElementKey>(&target, 1)));
        const RigElementKey both[] = {hierarchy.Key(leftHand), hierarchy.Key(rightHand)};
        CHECK(connections.Add(Text("both"), both));
        input.connections = &connections;
    }

    RigExecuteResult RunIn(uint32 module) noexcept {
        input.module = module;
        return Run();
    }

    // 그래프에 적은 키처럼 찾은 번호가 없다.
    RigElementRef Written(StringView name, RigElementKind kind = RigElementKind::Bone) noexcept {
        RigElementRef item;
        item.key = RigElementKey{kind, Text(name)};
        return item;
    }

    // 노드가 낸 요소처럼 찾은 번호가 있다. 이름만으로는 바탕의 hand가 자기 모듈의 것에 가려진다.
    RigElementRef Found(uint32 element) const noexcept {
        return RigElementRef{hierarchy.Key(element), element};
    }

    void Write(uint32 pin, StringView name, RigElementKind kind = RigElementKind::Bone) noexcept {
        Input(pin).Get<RigElementRef>() = Written(name, kind);
    }

    template <typename... Items>
    void WriteAll(uint32 pin, const Items&... items) noexcept {
        const RigElementRef list[] = {items...};
        const RigValueSlot slot = Input(pin);
        CHECK(slot.Resize(sizeof...(items)));
        for (uint32 index = 0; index < sizeof...(items); ++index) {
            slot.Values<RigElementRef>()[index] = list[index];
        }
    }

    // 출력 Item의 전체 이름이 element의 것인지다.
    bool GivesOne(uint32 pin, uint32 element) noexcept {
        return Output(pin).Get<RigElementRef>().key == hierarchy.Key(element);
    }

    // 배열 출력이 비었는지다.
    bool GivesNothing(uint32 pin) noexcept {
        return Output(pin).AsArray().Count() == 0;
    }

    uint32 Module(StringView name, uint32 parent) noexcept {
        const auto added = builder.AddModule(Text(name), parent);
        CHECK(added);
        return added ? added.Value() : NoModule;
    }

    static constexpr uint32 NoModule = RigHierarchy::NoModule;
    static constexpr auto BoneKind = RigElementKind::Bone;

    uint32 root = Bone("root", NoElement, At(0.0, 0.0, 0.0));
    uint32 hand = Bone("hand", root, At(1.0, 0.0, 0.0));
    uint32 spine = Module("spine", NoModule);
    uint32 left = Module("arm_l", spine);
    uint32 right = Module("arm_r", spine);
    uint32 leftHand = AddOwned(*this, left, BoneKind, "hand", root, At(0.0, 1.0, 0.0));
    uint32 leftFinger = AddOwned(*this, left, BoneKind, "finger_l", leftHand, At(1.0, 0.0, 0.0));
    uint32 leftOther = AddOwned(*this, left, BoneKind, "finger_r", leftHand, At(2.0, 0.0, 0.0));
    uint32 rightHand = AddOwned(*this, right, BoneKind, "hand", root, At(0.0, 2.0, 0.0));
    uint32 rightFinger = AddOwned(*this, right, BoneKind, "finger_l", rightHand, At(3.0, 0.0, 0.0));
    RigConnections connections;
};

} // namespace rocks::rig_test
