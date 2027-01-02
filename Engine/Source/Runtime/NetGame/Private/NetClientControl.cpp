#include "NetClientControl.h"

#include "NetControlStep.h"

namespace rocks::net {

void NetClientControl::Sync(const NetStepSubsystem& steps, const NetControlLayout& layout,
                            const NetSchemaTable& schemas, NetReferenceCodec& references) noexcept {
    Member found[NetMaxInputMembers];
    usize count = 0;
    bool isSame = true;
    for (const NetControlMember& told : layout.Members()) {
        const auto object = references.ObjectOf(told.object, {});
        const TypeId* type = object ? steps.FindInputType(object.Value()) : nullptr;
        // 한쪽만 입력 타입을 바꿔 등록한 동안에는 뺀다.
        if (type != nullptr && NetControlInput(schemas, *type) == told.input) {
            found[count] = {.object = object.Value(), .told = told};
            isSame = isSame && count < group_.Count() && members_[count] == found[count];
            ++count;
        }
    }

    if (isSame && count == group_.Count()) {
        return;
    }

    // 입력은 스텝마다 새로 담으므로 옮길 것이 없다.
    group_.Clear();
    for (usize index = 0; index < count; ++index) {
        const NetControlMember& told = found[index].told;
        auto schema = told.input != 0 ? schemas.Inputs()[told.input - 1] : nullptr;
        // 메모리가 모자라 빠진 것은 다음 스텝에 다시 넣는다. 그동안 서버에서는 중립으로 돈다.
        if (group_.TryAdd(told.slot, Move(schema))) {
            members_[group_.Count() - 1] = found[index];
        }
    }
}

void NetClientControl::Run(NetStepSubsystem& steps, const NetControlLayout& layout,
                           const NetSchemaTable& schemas, NetStepContext step,
                           NetReferenceCodec& references, NetInputPieces& inputs) noexcept {
    Sync(steps, layout, schemas, references);
    const NetTick tick(step.tick);
    const NetValueContext values{.references = &references};
    for (usize index = 0; index < group_.Count(); ++index) {
        const NetInputSchema* schema = group_.At(index).schema.Get();
        if (schema == nullptr) {
            continue;
        }

        const ObjectHandle object = members_[index].object;
        // 꺼진 구성원은 만들지 않는다. 서버가 앞의 것을 되풀이하지 않게 중립을 보낸다.
        const void* input = steps.ProduceInput(object, schema->Type().Id());
        input = input != nullptr ? input : steps.ResetInput(object, schema->Type().Id());
        if (input != nullptr) {
            (void)group_.Capture(index, tick, input, values);
        }
    }

    // 담지 못하면 비어 있고, 서버는 잃은 입력으로 본다.
    (void)group_.Record(inputs, values);

    step.flags = NetStepFlags::FirstRun | NetStepFlags::InputReal;
    StepMembers(steps, step, values);
}

void NetClientControl::Replay(NetStepSubsystem& steps, NetStepContext step,
                              NetReferenceCodec& references, const NetInputPieces* recorded,
                              NetInputPieces* repeated) noexcept {
    const NetValueContext values{.references = &references};
    group_.Advance(NetTick(step.tick), recorded, values);
    if (recorded == nullptr && repeated != nullptr) {
        (void)group_.Record(*repeated, values);
    }

    StepMembers(steps, step, values);
}

void NetClientControl::StepMembers(NetStepSubsystem& steps, NetStepContext step,
                                   const NetValueContext& values) noexcept {
    // 줄인 값으로 돌아야 서버와 결과가 같다.
    for (usize index = 0; index < group_.Count(); ++index) {
        const NetInputSchema* schema = group_.At(index).schema.Get();
        if (schema == nullptr) {
            continue;
        }

        // 앞의 ProduceInput이 다른 타입으로 다시 등록했으면 null이다.
        const ObjectHandle object = members_[index].object;
        void* const input = steps.ResetInput(object, schema->Type().Id());
        if (input != nullptr && !schema->Store(group_.StateOf(index), input, values)) {
            (void)steps.ResetInput(object, schema->Type().Id());
        }
    }

    for (usize index = 0; index < group_.Count(); ++index) {
        step.randomSeed = NetControlSeed(members_[index].told.object);
        (void)steps.Step(members_[index].object, step);
    }
}

} // namespace rocks::net
