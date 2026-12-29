#include "ControlRigModuleEditScene.h"

#include <ControlRigTools/ControlRigModuleMirror.h>
#include <Core/Math/RandomStream.h>

// 난수로 고른 명령을 이어 하는 시험이다(Docs/Design/ControlRig 18.13절).
namespace control_rig_module_random_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;

struct RandomScene final : ModuleEditScene {
    explicit RandomScene(uint64 seed) noexcept : random(seed), previous(env.allocator) {
        AddConnector(leg, "extras").isArray = true;
        LastConnector(leg).isOptional = true;
        ready = ready && Compile(leg);
    }

    uint32 Below(usize count) noexcept {
        return random.NextUInt32Below(static_cast<uint32>(count));
    }

    // 목록에 있는 이름이다. 드물게 없는 이름과 빈 이름을 준다.
    Name SomeModule() noexcept {
        const usize count = Rig().modules.Size();
        const uint32 chosen = Below(count + 2);
        return chosen < count ? Rig().modules[chosen].name
                              : (chosen == count ? Name() : env.N("missing"));
    }

    // 바탕의 요소이거나 모듈의 소켓이다. 드물게 이을 수 없는 것이다.
    RigElementKey SomeTarget() noexcept {
        const StringView bones[] = {"root",    "thigh_l", "calf_l", "foot_l",
                                    "thigh_r", "calf_r",  "foot_r", "tail"};
        switch (Below(4)) {
        case 0:
            return Bone(bones[Below(8)]);
        case 1:
            return Socket(Below(2) == 0 ? "hip_l" : "hip_r");
        case 2:
            return Below(4) == 0 ? Key(Kind::Curve, "smile") : Bone(bones[Below(7)]);
        default:
            break;
        }

        const Name owner = SomeModule();
        if (owner.IsNone()) {
            return RigElementKey{};
        }

        StringBuilder<> text(env.allocator);
        auto lease = env.names.Acquire(owner);
        CHECK(lease.IsOk());
        CHECK(text.TryAppendFormat("{}/{}", lease.Value().View(),
                                   StringView(Below(2) == 0 ? "knee" : "ankle")));
        return Socket(text.View());
    }

    bool HasBinding(const ControlRigModuleEntry& module) noexcept {
        return !module.bindings.IsEmpty();
    }

    // 명령 사이에 사람이 값과 변수 잇기를 더한 것처럼 한다. 이미 받는 변수에서는 받지 않으므로 돌고
    // 돌지 않는다.
    void EditVariables() noexcept {
        const usize count = Rig().modules.Size();
        if (count == 0) {
            return;
        }

        ControlRigModuleEntry& module = Rig().modules[Below(count)];
        const ControlRigModuleEntry& source = Rig().modules[Below(count)];
        const bool isLeg = module.rig.Handle() == leg.object;
        if (isLeg && module.values.IsEmpty()) {
            ControlRigModuleValue value(env.allocator);
            value.variable = env.N("offset");
            value.type = RigValueType::Vec3;
            const double numbers[] = {static_cast<double>(1 + Below(9)), 2.0, 3.0};
            CHECK(value.value.numbers.TryAppend(numbers));
            CHECK(module.values.TryPushBack(Move(value)));
        }

        if (HasBinding(module) || HasBinding(source) || &module == &source) {
            return;
        }

        const bool isOwn = Below(2) == 0;
        ControlRigModuleBinding binding;
        binding.variable = env.N("speed");
        binding.sourceModule = isOwn ? Name() : source.name;
        binding.sourceVariable = isOwn ? env.N("pace_l") : env.N("speed");
        CHECK(module.bindings.TryPushBack(binding));
    }

    // 잇지 않은 커넥터와 뒤의 모듈에서 받는 변수만 경고한다.
    bool HasExpectedWarnings() noexcept {
        usize unconnected = 0;
        for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
            const bool isLate = item.message.View().Contains("runs later, so it is");
            const bool isEmpty = item.message.View().Contains("is not connected");
            if (item.severity != nodegraph::GraphDiagnosticSeverity::Warning || isLate == isEmpty) {
                return false;
            }

            unconnected += isEmpty ? 1 : 0;
        }

        return unconnected == EmptyConnectors();
    }

    ErrorCode Step() noexcept {
        const ControlRigModuleEditContext context = Context();
        const ObjectHandle owner = rig.object;
        const StringView connectors[] = {"base", "end", "pole", "extras"};
        const uint32 chosen = Below(4);
        const Name connector = env.N(connectors[chosen]);
        const Name module = SomeModule();
        // 목록이 길어지면 뺀다.
        const uint32 kind = Rig().modules.Size() > 9 ? 0 : Below(10);
        switch (kind) {
        case 0:
            return RemoveControlRigModule(context, owner, module, result).Error();
        case 1:
            return DisconnectControlRigModule(context, owner, module, connector, result).Error();
        case 2:
            return RenameControlRigModule(context, owner, module, SomeModule(), result).Error();
        case 3:
            return ReplaceControlRigModule(context, owner, module,
                                           Below(2) == 0 ? leg.object : toe.object, result)
                .Error();
        case 4:
        case 5:
            return MoveControlRigModule(context, owner, module, SomeModule(), SomeModule(), result)
                .Error();
        case 6: {
            ControlRigModuleMirrorOptions options;
            options.search = Below(2) == 0 ? "_l" : "_r";
            options.replacement = options.search == StringView("_l") ? "_r" : "_l";
            return MirrorControlRigModule(context, owner, module, options, result).Error();
        }
        case 7: {
            const RigElementKey targets[] = {SomeTarget(), SomeTarget()};
            const usize count = chosen == 3 ? 1 + Below(2) : 1;
            return ConnectControlRigModule(context, owner, module, connector,
                                           Span<const RigElementKey>(targets, count), result)
                .Error();
        }
        default:
            break;
        }

        const StringView names[] = {"leg_l", "leg_r", "toe"};
        return Add(Below(3) == 0 ? toe : leg, names[Below(3)], SomeTarget());
    }

    // 꼭 이어야 하는데 비어 있는 커넥터의 수다.
    usize EmptyConnectors() noexcept {
        usize count = 0;
        for (usize index = 0; index < Rig().modules.Size(); ++index) {
            const ControlRigModuleEntry& module = Rig().modules[index];
            const bool isLeg = module.rig.Handle() == leg.object;
            usize connected = 0;
            for (const ControlRigModuleConnection& connection : module.connections) {
                const bool isOptional = connection.connector == env.N("pole") ||
                                        connection.connector == env.N("extras");
                connected += isOptional ? 0 : 1;
            }

            count += (isLeg ? 2 : 1) - connected;
        }

        return count;
    }

    RandomStream random;
    ModuleListContent previous;
};

// 명령은 잘못을 남기지 않고, 실패하면 아무것도 바꾸지 않는다.
TEST(ControlRigModuleRandom_CommandsLeaveNoErrors) {
    uint32 done = 0;
    uint32 refused = 0;
    for (uint64 seed = 1; seed <= 6; ++seed) {
        RandomScene scene(seed);
        REQUIRE(scene.ready);
        for (uint32 round = 0; round < 120; ++round) {
            if (round % 5 == 0) {
                scene.EditVariables();
            }

            scene.previous = scene.Content();
            const ErrorCode error = scene.Step();
            if (error != ErrorCode::None) {
                ++refused;
                REQUIRE(error == ErrorCode::InvalidArgument || error == ErrorCode::NotFound ||
                        error == ErrorCode::AlreadyExists || error == ErrorCode::CycleDetected);
                REQUIRE(scene.Content() == scene.previous);
                REQUIRE(scene.result.changes.IsEmpty() && scene.result.module.IsNone());
                continue;
            }

            ++done;
            REQUIRE(scene.Compile(scene.rig));
            REQUIRE(scene.HasExpectedWarnings());
        }
    }

    // 거절만 하거나 받기만 하면 시험이 아니다.
    CHECK(done > 200 && refused > 100);
}

} // namespace control_rig_module_random_tests
