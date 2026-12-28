#pragma once

#include "RigNodeSettings.h"
#include "RigTestProgram.h"
#include <TestSupport/NFailAllocator.h>

namespace rocks::rig_test {

// 노드 하나의 입력과 출력을 모두 변수로 잇고 부른다. 연결은 한 번만 하고 값을 바꿔 여러 번 돌린다.
// 상수로 적을 수 없는 NaN도 넣을 수 있다. 처음 입력은 핀의 기본값이다.
struct RigNodeProbe : RigScene {
    // settings는 노드의 속성이다. 없으면 모두 기본값이다. event는 노드를 부르는 이벤트다.
    RigNodeProbe(StringView key, RigValueType any, const RigNodeSettings& settings = {},
                 RigEvent runEvent = RigEvent::Forward) noexcept
        : counting(allocator), tables(allocator), program(allocator), runner(counting),
          inputs(allocator), outputs(allocator), event(runEvent) {
        const RegisteredRigNode* node = EngineRigNodes().Find(key);
        REQUIRE(node != nullptr);
        const uint32 number = tables.Node(node->type.key, any, settings.View());
        RigNodePinList pins(allocator);
        CHECK(CollectRigNodePins(node->type, settings.View(), allocator, pins));
        tables.Event(event);
        (void)tables.Emit(RigOpcode::Call, number, 0);
        for (const RigNodePin& pin : pins.View()) {
            if (pin.kind == RigPinKind::Execution) {
                continue;
            }

            const RigValueType type = pin.kind == RigPinKind::Any ? any : pin.type;
            const RigOperand place = AddVariable(pin, type);
            CHECK(tables.operands.TryPushBack(place));
            Array<uint32>& list = pin.direction == RigPinDirection::Input ? inputs : outputs;
            CHECK(list.TryPushBack(place.Index()));
        }

        (void)tables.Emit(RigOpcode::End);
        const auto linked = program.Link(tables.View(), EngineRigNodes(), names);
        REQUIRE(linked);
        REQUIRE(runner.Create(program, hierarchy));
    }

    RigValueSlot Input(uint32 index) noexcept {
        return runner.Variable(inputs[index]);
    }

    RigValueSlot Output(uint32 index) noexcept {
        return runner.Variable(outputs[index]);
    }

    RigExecuteResult Run() noexcept {
        return runner.Execute(program.FindEvent(event), input);
    }

    // 요소의 핀에 계층의 요소를 넣는다. NoElement면 빈 이름이다.
    void Aim(uint32 pin, uint32 element) noexcept {
        Input(pin).Get<RigElementRef>() = RefTo(element);
    }

    template <typename... Elements>
    void AimAll(uint32 pin, Elements... elements) noexcept {
        const uint32 list[] = {elements...};
        const RigValueSlot slot = Input(pin);
        CHECK(slot.Resize(sizeof...(elements)));
        for (uint32 index = 0; index < sizeof...(elements); ++index) {
            slot.Values<RigElementRef>()[index] = RefTo(list[index]);
        }
    }

    RigElementRef RefTo(uint32 element) const noexcept {
        return element == NoElement ? RigElementRef() : RigElementRef{hierarchy.Key(element)};
    }

    // Item 배열의 출력에 적힌 요소가 차례로 elements인지다. 찾은 번호도 맞아야 한다.
    template <typename... Elements>
    bool Gives(uint32 pin, Elements... elements) noexcept {
        const uint32 list[] = {elements..., NoElement};
        const Span<const RigElementRef> found = Output(pin).AsArray().Values<RigElementRef>();
        bool isSame = found.Size() == sizeof...(elements);
        for (uint32 index = 0; isSame && index < found.Size(); ++index) {
            isSame = found[index].key == hierarchy.Key(list[index]) &&
                     found[index].lastFound == list[index];
        }

        return isSame;
    }

    template <typename... Texts>
    void NameAll(uint32 pin, Texts... texts) noexcept {
        const StringView list[] = {texts..., StringView()};
        const RigValueSlot slot = Input(pin);
        CHECK(slot.Resize(sizeof...(texts)));
        for (uint32 index = 0; index < sizeof...(texts); ++index) {
            slot.Values<Name>()[index] = Text(list[index]);
        }
    }

    // 이름은 번호로 적는다. 0은 빈 이름이고 나머지는 서로 다르다.
    Name NameOf(double number) noexcept {
        constexpr StringView Texts[] = {"", "first", "second"};
        return Text(Texts[static_cast<uint32>(number)]);
    }

    // 시험이 값 하나를 적는 수의 개수다. 자세는 상수로 적을 수 없지만 여기서는 번호 하나로 적는다.
    static uint32 NumberCountOf(RigValueType type) noexcept {
        return type == RigValueType::PoseItem ? 1 : RigValueLayoutOf(type).numberCount;
    }

    // 번호마다 한 곳만 기본값과 다른 자세다. 0은 기본값이다. TakePoseNumber가 번호를 되돌린다.
    static RigPoseItem PoseNumber(double number) noexcept {
        RigPoseItem item;
        double* const places[] = {
            &item.local.translation.x,  &item.local.scale.y, &item.global.translation.z,
            &item.global.scale.x,       &item.angles.pitch,  &item.curveValue,
            &item.global.translation.y, &item.local.scale.z,
        };
        const bool isIndex = number >= 0.0 && number < 1.0e6;
        *places[isIndex ? static_cast<uint32>(number) % 8 : 0] += number;
        return item;
    }

    static double TakePoseNumber(const RigPoseItem& item) noexcept {
        const auto sum = [](const Transform3d& value) noexcept {
            return value.translation.x + value.translation.y + value.translation.z + value.scale.x +
                   value.scale.y + value.scale.z - 3.0;
        };
        return sum(item.local) + sum(item.global) + item.angles.pitch + item.curveValue;
    }

    // numbers의 앞에서 값 하나를 읽어 data에 쓰고 쓴 수의 개수를 돌려준다.
    uint32 WriteValue(RigValueType type, const double* numbers, void* data) noexcept {
        const uint32 count = NumberCountOf(type);
        const auto put = [data]<typename T>(const T& value) noexcept {
            *static_cast<T*>(data) = value;
        };
        switch (type) {
        case RigValueType::Bool:
            put(numbers[0] != 0.0);
            break;
        case RigValueType::Int:
        case RigValueType::Enum:
            put(static_cast<int32>(numbers[0]));
            break;
        case RigValueType::Name:
            put(NameOf(numbers[0]));
            break;
        case RigValueType::Element:
            put(RigElementRef{{static_cast<RigElementKind>(static_cast<uint32>(numbers[0])),
                               NameOf(numbers[1])}});
            break;
        case RigValueType::PoseItem:
            put(PoseNumber(numbers[0]));
            break;
        case RigValueType::Transform:
            put(Transform3d(Quatd(numbers[0], numbers[1], numbers[2], numbers[3]),
                            Vec3d(numbers[4], numbers[5], numbers[6]),
                            Vec3d(numbers[7], numbers[8], numbers[9])));
            break;
        case RigValueType::Color:
            put(LinearColor(static_cast<float>(numbers[0]), static_cast<float>(numbers[1]),
                            static_cast<float>(numbers[2]), static_cast<float>(numbers[3])));
            break;
        default:
            // 나머지는 double을 붙여 놓은 것이다.
            platform::MemoryCopy(data, numbers, count * sizeof(double));
            break;
        }

        return count;
    }

    // 값 하나를 수로 읽는다. 이름과 요소는 읽지 않는다.
    static uint32 ReadValue(RigValueType type, const void* data, double* numbers) noexcept {
        const uint32 count = NumberCountOf(type);
        switch (type) {
        case RigValueType::Bool:
            numbers[0] = *static_cast<const bool*>(data) ? 1.0 : 0.0;
            break;
        case RigValueType::Int:
        case RigValueType::Enum:
            numbers[0] = *static_cast<const int32*>(data);
            break;
        case RigValueType::PoseItem:
            numbers[0] = TakePoseNumber(*static_cast<const RigPoseItem*>(data));
            break;
        case RigValueType::Transform: {
            const auto& transform = *static_cast<const Transform3d*>(data);
            platform::MemoryCopy(numbers, &transform.rotation, 4 * sizeof(double));
            platform::MemoryCopy(numbers + 4, &transform.translation, 3 * sizeof(double));
            platform::MemoryCopy(numbers + 7, &transform.scale, 3 * sizeof(double));
            break;
        }
        case RigValueType::Color: {
            const auto& color = *static_cast<const LinearColor*>(data);
            const double channels[] = {color.r, color.g, color.b, color.a};
            platform::MemoryCopy(numbers, channels, sizeof(channels));
            break;
        }
        default:
            platform::MemoryCopy(numbers, data, count * sizeof(double));
            break;
        }

        return count;
    }

    static uint32 ReadValue(const RigValueSlot& value, double* numbers) noexcept {
        return ReadValue(value.Type(), value.Data(), numbers);
    }

    // 실행기의 할당을 센다. 실패시키지는 않는다.
    test::NFailAllocator counting;
    RigTestTables tables;
    RigProgram program;
    RigProgramRunner runner;
    Array<uint32> inputs;
    Array<uint32> outputs;
    RigEvent event;
    RigExecuteInput input;

private:
    RigOperand AddVariable(const RigNodePin& pin, RigValueType type) noexcept {
        const RigPinDefault initial = RigPinDefaultAs(pin, type);
        double numbers[RigPinDefault::MaxNumbers] = {};
        platform::MemoryCopy(numbers, initial.numbers, sizeof(numbers));
        const usize firstName = tables.names.Size();
        const uint32 count = pin.isArray ? 0 : RigValueLayoutOf(type).numberCount;
        if (type == RigValueType::Name || type == RigValueType::Element) {
            CHECK(tables.names.TryPushBack(Name()));
            numbers[count == 0 ? 0 : count - 1] = static_cast<double>(firstName);
        }

        StringBuilder<> name(allocator);
        CHECK(name.TryAppendFormat("pin{}", tables.variables.Size()));
        return tables.Variable(Text(name.View()),
                               tables.AddConstant(type, pin.isArray, pin.isArray ? 0 : 1,
                                                  Span<const double>(numbers, count)));
    }
};

} // namespace rocks::rig_test
