#pragma once

#include "RigModuleScene.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigConnections.h>

namespace rocks::rig_test {

// 노드 하나를 부르는 계층이다. 모듈 rig의 요소가 든 것은 같고, 그것을 혼자 돌리거나 조립 rig의
// 모듈로 돌린다. 바탕에는 본 root만 있다. 모듈로 돌리면 요소의 이름이 같은 다른 모듈 decoy가 앞에
// 있다.
//
// 피벗 p1은 부모가 둘(컨트롤 c0, 본 b1)이다. 커넥터는 하나인 base(root에 잇는다), 여럿인 many, 잇지
// 않은 lost다.
struct RigNodeParityScene : RigNodeProbe {
    RigNodeParityScene(StringView key, RigValueType any, RigEvent runEvent, bool isModule) noexcept
        : RigNodeProbe(key, any, {}, runEvent), connections(allocator) {
        const uint32 root = Bone("root", NoElement, At(3.0, 0.0, 0.0));
        if (isModule) {
            const uint32 decoy = AddModule("decoy");
            Fill(decoy, NoElement);
            decoyEnd = hierarchy.ElementCount();
            own = AddModule("own");
        }

        Fill(own, root);
        const RigElementKey base = hierarchy.Key(root);
        const RigElementKey many[] = {hierarchy.Key(FindOwn(BoneKind, "b1")),
                                      hierarchy.Key(FindOwn(RigElementKind::Pivot, "p0"))};
        CHECK(connections.Add(Text("base"), Span<const RigElementKey>(&base, 1)));
        CHECK(connections.Add(Text("many"), many));
        connections.Refresh(hierarchy);
        input.connections = &connections;
        input.module = own;
        input.deltaSeconds = 0.125;
        input.maxInstructions = 100000;
    }

    // 모듈 안에서 부르는 이름으로 찾는다.
    uint32 FindOwn(RigElementKind kind, StringView name) noexcept {
        return hierarchy.FindFrom(own, RigElementKey{kind, Text(name)});
    }

    // 다른 모듈의 요소인지다.
    bool IsDecoy(uint32 element) const noexcept {
        return element >= 1 && element < decoyEnd;
    }

    static constexpr auto BoneKind = RigElementKind::Bone;

    RigConnections connections;
    // 혼자 돌면 NoModule이다.
    uint32 own = RigHierarchy::NoModule;
    // 바탕의 root 뒤에서 decoy의 요소가 끝나는 번호다.
    uint32 decoyEnd = 0;

private:
    uint32 AddModule(StringView name) noexcept {
        const auto added = builder.AddModule(Text(name), RigHierarchy::NoModule);
        CHECK(added);
        return added ? added.Value() : RigHierarchy::NoModule;
    }

    // module의 요소로 만든다.
    uint32 Own(uint32 module, StringView shortName, const Result<uint32>& added) noexcept {
        CHECK(added);
        if (!added) {
            return NoElement;
        }

        CHECK(module == RigHierarchy::NoModule ||
              builder.SetModule(added.Value(), module, Text(shortName)));
        return added.Value();
    }

    Name FullName(uint32 module, StringView shortName) noexcept {
        if (module == RigHierarchy::NoModule) {
            return Text(shortName);
        }

        const auto owner = names.Acquire(hierarchy.ModuleName(module));
        StringBuilder<64> text(allocator);
        CHECK(owner && text.TryAppendFormat("{}/{}", owner.Value().View(), shortName));
        return Text(text.View());
    }

    void Fill(uint32 module, uint32 root) noexcept {
        uint32 parent = root;
        uint32 second = NoElement;
        for (const StringView name : {"b0", "b1", "b2", "b3"}) {
            parent = Own(module, name,
                         builder.AddBone(FullName(module, name), parent, At(10.0, 1.0, 0.0)));
            second = name == StringView("b1") ? parent : second;
        }

        RigControlSettings settings;
        settings.type = RigControlType::Transform;
        const uint32 control =
            Own(module, "c0",
                builder.AddControl(FullName(module, "c0"), root, settings, At(0.0, 5.0, 0.0)));
        settings.type = RigControlType::Float;
        (void)Own(module, "c1", builder.AddControl(FullName(module, "c1"), control, settings));
        (void)Own(module, "p0",
                  builder.AddPivot(FullName(module, "p0"), control, At(0.0, 0.0, 4.0)));
        const uint32 shared =
            Own(module, "p1", builder.AddPivot(FullName(module, "p1"), control, At(1.0, 0.0, 4.0)));
        CHECK(builder.AddParent(shared, second));
        (void)Own(module, "s0",
                  builder.AddSocket(FullName(module, "s0"), parent, At(0.0, 2.0, 0.0)));
        const uint32 curve = Own(module, "u0", builder.AddCurve(FullName(module, "u0")));
        CHECK(hierarchy.SetCurveValue(curve, 0.5));
    }
};

} // namespace rocks::rig_test
