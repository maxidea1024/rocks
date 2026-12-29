#include "ControlRigModuleEditScene.h"

#include <ControlRigTools/ControlRigModuleMirror.h>
#include <Core/Math/RandomStream.h>

// 난수로 고른 명령을 이어 하는 시험이다(Docs/Design/ControlRig 18.13절).
namespace control_rig_module_random_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;

// 모듈 목록의 내용이다.
struct ListContent {
    explicit ListContent(Allocator& allocator) noexcept : names(allocator), numbers(allocator) {
    }

    void AddName(Name name) noexcept {
        CHECK(names.TryPushBack(name));
    }

    void AddNumber(double number) noexcept {
        CHECK(numbers.TryPushBack(number));
    }

    bool operator==(const ListContent& other) const noexcept {
        bool isSame = names.Size() == other.names.Size() && numbers.Size() == other.numbers.Size();
        for (usize index = 0; isSame && index < names.Size(); ++index) {
            isSame = names[index] == other.names[index];
        }

        for (usize index = 0; isSame && index < numbers.Size(); ++index) {
            isSame = numbers[index] == other.numbers[index];
        }

        return isSame;
    }

    Array<Name> names;
    Array<double> numbers;
};

struct RandomScene final : ModuleEditScene {
    explicit RandomScene(uint64 seed) noexcept : random(seed), previous(env.allocator) {
    }

    uint32 Below(usize count) noexcept {
        return random.NextUInt32Below(static_cast<uint32>(count));
    }

    ListContent Content() noexcept {
        ListContent content(env.allocator);
        for (usize index = 0; index < Rig().modules.Size(); ++index) {
            const ControlRigModuleEntry& module = Rig().modules[index];
            content.AddName(module.name);
            content.AddName(module.parent);
            content.AddNumber(module.rig.Handle() == leg.object ? 1.0 : 0.0);
            content.AddNumber(static_cast<double>(module.values.Size()));
            content.AddNumber(static_cast<double>(module.connections.Size()));
            content.AddNumber(static_cast<double>(module.bindings.Size()));
            for (const ControlRigModuleValue& value : module.values) {
                content.AddName(value.variable);
                for (const double number : value.value.numbers) {
                    content.AddNumber(number);
                }
            }

            for (const ControlRigModuleConnection& connection : module.connections) {
                content.AddName(connection.connector);
                for (const ControlRigTarget& target : connection.targets) {
                    content.AddNumber(static_cast<double>(target.kind));
                    content.AddName(target.name);
                }
            }

            for (const ControlRigModuleBinding& binding : module.bindings) {
                content.AddName(binding.variable);
                content.AddName(binding.sourceModule);
                content.AddName(binding.sourceVariable);
            }
        }

        return content;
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

    ErrorCode Step() noexcept {
        const ControlRigModuleEditContext context = Context();
        const ObjectHandle owner = rig.object;
        const StringView connectors[] = {"base", "end", "pole"};
        const Name connector = env.N(connectors[Below(3)]);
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
            const RigElementKey target = SomeTarget();
            return ConnectControlRigModule(context, owner, module, connector,
                                           Span<const RigElementKey>(&target, 1), result)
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
                connected += connection.connector == env.N("pole") ? 0 : 1;
            }

            count += (isLeg ? 2 : 1) - connected;
        }

        return count;
    }

    RandomStream random;
    ListContent previous;
};

// 명령은 잘못을 남기지 않고, 실패하면 아무것도 바꾸지 않는다.
TEST(ControlRigModuleRandom_CommandsLeaveNoErrors) {
    uint32 done = 0;
    uint32 refused = 0;
    for (uint64 seed = 1; seed <= 6; ++seed) {
        RandomScene scene(seed);
        REQUIRE(scene.ready);
        for (uint32 round = 0; round < 120; ++round) {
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
            REQUIRE(scene.diagnostics.items.Size() == scene.EmptyConnectors());
        }
    }

    // 거절만 하거나 받기만 하면 시험이 아니다.
    CHECK(done > 200 && refused > 100);
}

} // namespace control_rig_module_random_tests
