#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <ControlRig/ControlRigBones.h>
#include <ControlRig/RigAttributeAccess.h>
#include <ControlRig/RigAttributeType.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SharedPtr.h>
#include <Platform/PlatformMath.h>

// pose의 애니메이션 속성을 읽고 쓰는 노드를 가짜 상대로 시험한다(Docs/Design/ControlRig 17.7절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_attribute_node_tests_file {

namespace {

using Type = RigValueType;

constexpr double Infinite = platform::PlatformMath::Infinity<double>();

constexpr StringView GetNode = "Rig.GetAnimationAttribute";
constexpr StringView SetNode = "Rig.SetAnimationAttribute";
constexpr StringView AttributeNodeNames[] = {GetNode, SetNode};

enum AttributeInput : uint32 {
    NameInput,
    BoneInput,
    ValueInput
};

// 속성을 수와 글로 적어 둔다.
class FakeAttributes final : public RigAttributeAccess {
public:
    struct Entry {
        uint32 bone = 0;
        Name name;
        Type type = Type::Float;
        double numbers[10] = {};
        char text[RigNodeContext::MaxNameBytes + 1] = {};
        usize textBytes = 0;
    };

    explicit FakeAttributes(RigNodeProbe& owner) noexcept : probe(owner) {
    }

    bool Read(uint32 bone, Name name, const RigValueSlot& value) const noexcept override {
        const Entry* const found = Find(bone, name, value.Type());
        if (found != nullptr) {
            (void)probe.WriteValue(value.Type(), found->numbers, value.Data());
        }

        return found != nullptr;
    }

    bool ReadText(uint32 bone, Name name, StringView& text) const noexcept override {
        const Entry* const found = Find(bone, name, Type::Name);
        if (found != nullptr) {
            text = StringView(found->text, found->textBytes);
        }

        return found != nullptr;
    }

    Result<void> Write(uint32 bone, Name name, const RigValueView& value) noexcept override {
        Entry* const entry = Add(bone, name, value.Type());
        if (entry == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)RigNodeProbe::ReadValue(value.Type(), value.Data(), entry->numbers);
        return Result<void>::Success();
    }

    Result<void> WriteText(uint32 bone, Name name, StringView text) noexcept override {
        Entry* const entry = Add(bone, name, Type::Name);
        if (entry == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        CHECK(text.ByteCount() <= sizeof(entry->text));
        platform::MemoryCopy(entry->text, text.Data(), text.ByteCount());
        entry->textBytes = text.ByteCount();
        return Result<void>::Success();
    }

    const Entry* Find(uint32 bone, Name name, Type type) const noexcept {
        for (uint32 index = 0; index < count; ++index) {
            const Entry& entry = entries[index];
            if (entry.bone == bone && entry.name == name && entry.type == type) {
                return &entry;
            }
        }

        return nullptr;
    }

    static constexpr uint32 MaxEntries = 8;

    Entry entries[MaxEntries];
    uint32 count = 0;
    // 거짓이면 쓰기가 할당에 실패한 것처럼 답한다.
    bool hasMemory = true;

private:
    Entry* Add(uint32 bone, Name name, Type type) noexcept {
        if (!hasMemory || count == MaxEntries) {
            return nullptr;
        }

        if (const Entry* const found = Find(bone, name, type); found != nullptr) {
            return &entries[found - entries];
        }

        Entry& entry = entries[count++];
        entry = Entry{bone, name, type};
        return &entry;
    }

    RigNodeProbe& probe;
};

// 메시의 본은 root와 hand이고 grip은 소켓이다. 처음에는 hand의 Step을 다룬다.
struct AttributeScene : RigNodeProbe {
    explicit AttributeScene(StringView key, RigAttributeType type = RigAttributeType::Float,
                            RigEvent runEvent = RigEvent::Forward) noexcept
        : RigNodeProbe(key, Type::Float, type, runEvent), attributes(*this), step(Text("Step")) {
        const ControlRigBone list[] = {{Text("root"), -1, At(0.0, 0.0, 0.0), false},
                                       {Text("hand"), 0, At(1.0, 0.0, 0.0), false},
                                       {Text("grip"), 1, At(0.0, 0.0, 1.0), true}};
        auto made = ControlRigBones::Create(list, {}, allocator);
        REQUIRE(made);
        bones = Move(made.Value());
        input.bones = bones.Get();
        input.attributes = &attributes;
        Input(NameInput).Get<Name>() = step;
        Input(BoneInput).Get<Name>() = Text("hand");
    }

    // 돌리고 오류가 없었으면 참/거짓 핀의 값이다.
    bool Works(uint32 resultPin) noexcept {
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
        return Output(resultPin).Get<bool>();
    }

    bool Finds() noexcept {
        return Works(1);
    }

    bool Sets() noexcept {
        return Works(0);
    }

    // 이 본의 오류를 알리고 아무것도 쓰지 않는지다.
    bool Refuses(RigNodeError error, StringView bone = "hand") noexcept {
        const uint32 before = attributes.count;
        const bool isRight =
            IsFailure(Run(), error, RigElementKey{RigElementKind::Bone, Text(bone)});
        return isRight && !Output(0).Get<bool>() && attributes.count == before;
    }

    SharedPtr<const ControlRigBones> bones;
    FakeAttributes attributes;
    Name step;
};

constexpr RigAttributeType NumberTypes[] = {RigAttributeType::Float, RigAttributeType::Int,
                                            RigAttributeType::Vector, RigAttributeType::Quaternion,
                                            RigAttributeType::Transform};

// 타입마다 쓸 수 있는 값이다. 회전의 길이는 1이다.
struct TypedNumbers {
    explicit TypedNumbers(RigAttributeType type) noexcept {
        const bool isTurned =
            type == RigAttributeType::Quaternion || type == RigAttributeType::Transform;
        for (uint32 index = 0; index < 10; ++index) {
            values[index] = 7.0 + index;
        }

        if (isTurned) {
            const double turned[] = {0.0, 0.0, 1.0, 0.0};
            platform::MemoryCopy(values, turned, sizeof(turned));
        }
    }

    double values[10];
};

bool HasNumbers(const RigValueSlot& slot, const TypedNumbers& expected,
                double tolerance = 0.0) noexcept {
    double found[10] = {};
    const uint32 count = RigNodeProbe::ReadValue(slot, found);
    for (uint32 index = 0; index < count; ++index) {
        if (!(math::Abs(found[index] - expected.values[index]) <= tolerance)) {
            return false;
        }
    }

    return count > 0;
}

} // namespace

} // namespace rig_attribute_node_tests_file

namespace rocks::rig_test {

Span<const StringView> AttributeNodeTests() noexcept {
    return rig_attribute_node_tests_file::AttributeNodeNames;
}

} // namespace rocks::rig_test

namespace rig_attribute_node_tests_file {

TEST(RigAttributeNodes_EveryTypeComesBack) {
    for (const RigAttributeType chosen : NumberTypes) {
        const Type type = RigPinValueTypeOf(chosen);
        const TypedNumbers numbers(chosen);
        AttributeScene set(SetNode, chosen);
        CHECK(set.Input(ValueInput).Type() == type);
        (void)set.WriteValue(type, numbers.values, set.Input(ValueInput).Data());
        CHECK(set.Sets() && set.attributes.count == 1);
        const FakeAttributes::Entry* const stored = set.attributes.Find(1, set.step, type);
        REQUIRE(stored != nullptr);

        AttributeScene get(GetNode, chosen);
        CHECK(get.Output(0).Type() == type);
        // 없으면 Default다. 타입이 다른 속성은 없는 것이다.
        const Type other = type == Type::Int ? Type::Float : Type::Int;
        const double one[10] = {1.0};
        alignas(32) double place[10] = {};
        (void)get.WriteValue(other, one, place);
        CHECK(get.attributes.Write(1, get.step, RigValueView(other, place)));
        (void)get.WriteValue(type, numbers.values, get.Input(ValueInput).Data());
        CHECK(!get.Finds() && HasNumbers(get.Output(0), numbers));

        (void)get.WriteValue(type, stored->numbers, place);
        CHECK(get.attributes.Write(1, get.step, RigValueView(type, place)));
        const TypedNumbers fallback(RigAttributeType::Quaternion);
        (void)get.WriteValue(type, fallback.values, get.Input(ValueInput).Data());
        CHECK(get.Finds() && HasNumbers(get.Output(0), numbers));
    }
}

TEST(RigAttributeNodes_TextComesAsNames) {
    AttributeScene set(SetNode, RigAttributeType::Text);
    CHECK(set.Input(ValueInput).Type() == Type::Name);
    set.Input(ValueInput).Get<Name>() = set.Text("Left hand");
    CHECK(set.Sets());
    const FakeAttributes::Entry* const stored = set.attributes.Find(1, set.step, Type::Name);
    REQUIRE(stored != nullptr);
    CHECK(StringView(stored->text, stored->textBytes) == "Left hand");
    // 빈 이름은 빈 글이다.
    set.Input(ValueInput).Get<Name>() = Name();
    CHECK(set.Sets() && stored->textBytes == 0);

    AttributeScene get(GetNode, RigAttributeType::Text);
    const Name fallback = get.Text("fallback");
    get.Input(ValueInput).Get<Name>() = fallback;
    CHECK(!get.Finds() && get.Output(0).Get<Name>() == fallback);
    // 처음 보는 글로 이름을 만든다.
    CHECK(get.attributes.WriteText(1, get.step, "Never seen before"));
    CHECK(get.Finds() && get.Output(0).Get<Name>() == get.Text("Never seen before"));
    CHECK(get.attributes.WriteText(1, get.step, StringView()));
    CHECK(get.Finds() && get.Output(0).Get<Name>().IsNone());
    // 이름이 될 수 없는 글은 알리고 Default다.
    CHECK(get.attributes.WriteText(1, get.step, "_7"));
    CHECK(IsFailure(get.Run(), RigNodeError::InvalidValue,
                    RigElementKey{RigElementKind::Bone, get.Text("hand")}));
    CHECK(!get.Output(1).Get<bool>() && get.Output(0).Get<Name>() == fallback);
    // 이름보다 긴 글도 같다.
    char letters[RigNodeContext::MaxNameBytes + 1];
    for (char& letter : letters) {
        letter = 'a';
    }

    CHECK(get.attributes.WriteText(1, get.step, StringView(letters, sizeof(letters))));
    CHECK(IsFailure(get.Run(), RigNodeError::LimitExceeded,
                    RigElementKey{RigElementKind::Bone, get.Text("hand")}));
    CHECK(!get.Output(1).Get<bool>() && get.Output(0).Get<Name>() == fallback);
    CHECK(get.attributes.WriteText(1, get.step, StringView(letters, sizeof(letters) - 1)));
    CHECK(get.Finds());
}

// 대소문자만 다른 이름이 먼저 있어도 글은 그대로 지나간다.
TEST(RigAttributeNodes_TextKeepsItsLetters) {
    AttributeScene get(GetNode, RigAttributeType::Text);
    (void)get.Text("Attack");
    CHECK(get.attributes.WriteText(1, get.step, "attack") && get.Finds());
    const auto shown = get.names.Acquire(get.Output(0).Get<Name>());
    CHECK(shown && shown.Value().View() == "attack");

    AttributeScene set(SetNode, RigAttributeType::Text);
    (void)set.Text("Attack");
    set.Input(ValueInput).Get<Name>() = set.Text("attack");
    CHECK(set.Sets());
    const FakeAttributes::Entry* const stored = set.attributes.Find(1, set.step, Type::Name);
    REQUIRE(stored != nullptr);
    CHECK(StringView(stored->text, stored->textBytes) == "attack");
}

// 글은 이름 풀에 가므로 다른 이름 노드처럼 명령을 더 쓴다. 빈 글은 가지 않는다.
TEST(RigAttributeNodes_TextCostsInstructions) {
    for (const StringView key : AttributeNodeNames) {
        AttributeScene scene(key, RigAttributeType::Text);
        CHECK(scene.attributes.WriteText(1, scene.step, StringView()));
        scene.input.maxInstructions = 60;
        CHECK(scene.Run().isComplete);
        CHECK(scene.attributes.WriteText(1, scene.step, "walk"));
        scene.Input(ValueInput).Get<Name>() = scene.Text("run");
        CHECK(!scene.Run().isComplete);
        const FakeAttributes::Entry* const stored =
            scene.attributes.Find(1, scene.step, Type::Name);
        REQUIRE(stored != nullptr);
        CHECK(StringView(stored->text, stored->textBytes) == "walk");
        scene.input.maxInstructions = 120;
        CHECK(scene.Run().isComplete && scene.Output(key == GetNode ? 1 : 0).Get<bool>());
    }
}

TEST(RigAttributeNodes_BonesAreThoseOfTheMesh) {
    AttributeScene set(SetNode);
    AttributeScene get(GetNode);
    set.Input(ValueInput).Get<double>() = 2.0;
    get.Input(ValueInput).Get<double>() = 9.0;
    // 이름이 비면 뿌리다.
    set.Input(BoneInput).Get<Name>() = Name();
    get.Input(BoneInput).Get<Name>() = Name();
    CHECK(set.Sets() && set.attributes.Find(0, set.step, Type::Float) != nullptr);
    CHECK(!get.Finds());
    const double value = 4.0;
    CHECK(get.attributes.Write(0, get.step, RigValueView(Type::Float, &value)));
    CHECK(get.Finds() && get.Output(0).Get<double>() == 4.0);

    // 없는 본과 소켓이다. 읽기는 알리지 않는다.
    for (const StringView missing : {"foot", "grip"}) {
        set.Input(BoneInput).Get<Name>() = set.Text(missing);
        CHECK(set.Refuses(RigNodeError::MissingElement, missing));
        get.Input(BoneInput).Get<Name>() = get.Text(missing);
        CHECK(!get.Finds() && get.Output(0).Get<double>() == 9.0);
    }
}

// 속성이나 메시가 없는 rig, 빈 속성 이름은 알리지 않는다.
TEST(RigAttributeNodes_AreQuietWithoutAMesh) {
    for (uint32 lacking = 0; lacking < 3; ++lacking) {
        AttributeScene set(SetNode);
        AttributeScene get(GetNode);
        get.Input(ValueInput).Get<double>() = 9.0;
        const double value = 4.0;
        CHECK(get.attributes.Write(1, get.step, RigValueView(Type::Float, &value)));
        for (AttributeScene* const scene : {&set, &get}) {
            if (lacking == 0) {
                scene->input.attributes = nullptr;
            } else if (lacking == 1) {
                scene->input.bones = nullptr;
            } else {
                scene->Input(NameInput).Get<Name>() = Name();
            }
        }

        CHECK(!set.Sets() && set.attributes.count == 0);
        CHECK(!get.Finds() && get.Output(0).Get<double>() == 9.0);
    }

    // 본이 하나도 없는 메시에는 뿌리도 없다.
    AttributeScene empty(SetNode);
    const auto none = ControlRigBones::Create({}, {}, empty.allocator);
    REQUIRE(none);
    empty.input.bones = none.Value().Get();
    empty.Input(BoneInput).Get<Name>() = Name();
    CHECK(empty.Refuses(RigNodeError::MissingElement, StringView()));
}

TEST(RigAttributeNodes_BadValuesAreNotWritten) {
    AttributeScene number(SetNode);
    number.Input(ValueInput).Get<double>() = NotNumber;
    CHECK(number.Refuses(RigNodeError::NotFinite));
    number.Input(ValueInput).Get<double>() = -Huge;
    CHECK(number.Refuses(RigNodeError::InvalidValue));

    AttributeScene vector(SetNode, RigAttributeType::Vector);
    vector.Input(ValueInput).Get<Vec3d>() = Vec3d(0.0, 0.0, NotNumber);
    CHECK(vector.Refuses(RigNodeError::NotFinite));
    vector.Input(ValueInput).Get<Vec3d>() = Vec3d(0.0, Huge, 0.0);
    CHECK(vector.Refuses(RigNodeError::InvalidValue));

    AttributeScene rotation(SetNode, RigAttributeType::Quaternion);
    rotation.Input(ValueInput).Get<Quatd>() = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(rotation.Refuses(RigNodeError::InvalidValue));
    rotation.Input(ValueInput).Get<Quatd>() = Quatd(0.0, NotNumber, 0.0, 1.0);
    CHECK(rotation.Refuses(RigNodeError::NotFinite));

    AttributeScene transform(SetNode, RigAttributeType::Transform);
    const Transform3d good = At(1.0, 2.0, 3.0);
    Transform3d& value = transform.Input(ValueInput).Get<Transform3d>();
    value = good;
    value.scale.y = NotNumber;
    CHECK(transform.Refuses(RigNodeError::NotFinite));
    value = good;
    value.translation.x = Huge;
    CHECK(transform.Refuses(RigNodeError::InvalidValue));
    value = good;
    value.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(transform.Refuses(RigNodeError::InvalidValue));

    // 쓸 메모리가 없다.
    AttributeScene full(SetNode);
    full.attributes.hasMemory = false;
    CHECK(full.Refuses(RigNodeError::OutOfMemory));
    AttributeScene fullText(SetNode, RigAttributeType::Text);
    fullText.attributes.hasMemory = false;
    CHECK(fullText.Refuses(RigNodeError::OutOfMemory));
}

// 회전의 길이를 맞춰 준다.
TEST(RigAttributeNodes_RotationsAreNormalized) {
    AttributeScene rotation(SetNode, RigAttributeType::Quaternion);
    rotation.Input(ValueInput).Get<Quatd>() = Quatd(0.0, 0.0, 3.0, 4.0);
    CHECK(rotation.Sets());
    const FakeAttributes::Entry* found =
        rotation.attributes.Find(1, rotation.step, Type::Quaternion);
    REQUIRE(found != nullptr);
    CHECK(math::Abs(found->numbers[2] - 0.6) < 1.0e-12 &&
          math::Abs(found->numbers[3] - 0.8) < 1.0e-12);

    AttributeScene transform(SetNode, RigAttributeType::Transform);
    transform.Input(ValueInput).Get<Transform3d>().rotation = Quatd(0.0, 0.0, 3.0, 4.0);
    CHECK(transform.Sets());
    found = transform.attributes.Find(1, transform.step, Type::Transform);
    REQUIRE(found != nullptr);
    CHECK(math::Abs(found->numbers[2] - 0.6) < 1.0e-12 &&
          math::Abs(found->numbers[3] - 0.8) < 1.0e-12);
}

// 아무 값을 주어도 적히는 수는 float에 드는 유한한 수이고 회전의 길이는 1이다.
TEST(RigAttributeNodes_WrittenValuesAreAlwaysUsable) {
    constexpr double Edges[] = {0.0,    -0.0,     1.0,  -1.0,  1.0e-9,   1.0e30,    5.0e-324,
                                3.0e38, -1.0e200, Huge, -Huge, Infinite, -Infinite, NotNumber};
    constexpr int32 EdgeCount = static_cast<int32>(sizeof(Edges) / sizeof(Edges[0]));
    RandomStream random(20261229);
    for (const RigAttributeType chosen : NumberTypes) {
        AttributeScene scene(SetNode, chosen);
        const Type type = RigPinValueTypeOf(chosen);
        // 변환에서 회전이 앞이다.
        const bool isTurned = type == Type::Quaternion || type == Type::Transform;
        uint32 writtenCount = 0;
        for (uint32 round = 0; round < 2000; ++round) {
            double numbers[10] = {};
            for (double& number : numbers) {
                const int32 edge = random.NextInt32InRange(0, EdgeCount * 6);
                number = edge < EdgeCount && type != Type::Int
                             ? Edges[edge]
                             : -10.0 + 20.0 * random.NextDouble01();
            }

            scene.attributes.count = 0;
            (void)scene.WriteValue(type, numbers, scene.Input(ValueInput).Data());
            const RigExecuteResult result = scene.Run();
            const bool isWritten = scene.Output(0).Get<bool>();
            CHECK(result.isComplete && (result.failureCount == 0) == isWritten &&
                  scene.attributes.count == (isWritten ? 1 : 0));
            if (!isWritten) {
                continue;
            }

            ++writtenCount;
            const FakeAttributes::Entry& entry = scene.attributes.entries[0];
            double length = 0.0;
            for (uint32 index = 0; index < 10; ++index) {
                CHECK(math::Abs(entry.numbers[index]) <= 3.5e38);
                length += index < 4 ? entry.numbers[index] * entry.numbers[index] : 0.0;
            }

            CHECK(!isTurned || math::Abs(length - 1.0) < 1.0e-9);
        }

        CHECK(writtenCount > 50 && (writtenCount < 2000 || type == Type::Int));
    }
}

// 만들기에서도 읽고 쓴다.
TEST(RigAttributeNodes_WorkInTheConstructionEvent) {
    AttributeScene set(SetNode, RigAttributeType::Float, RigEvent::Construction);
    set.Input(ValueInput).Get<double>() = 2.5;
    CHECK(set.Sets() && set.attributes.count == 1);
    AttributeScene get(GetNode, RigAttributeType::Float, RigEvent::Construction);
    const double value = 4.0;
    CHECK(get.attributes.Write(1, get.step, RigValueView(Type::Float, &value)));
    CHECK(get.Finds() && get.Output(0).Get<double>() == 4.0);
}

} // namespace rig_attribute_node_tests_file
