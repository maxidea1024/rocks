#include "SoundNodeHarness.h"

#include <SoundGraph/SoundGraphProgram.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphParameterValue.h>
#include <TestSupport/Test.h>

// AU10f5d1 배열·String 노드와 값 칸 시험이다(Docs/Design/AudioSystem 3.57.29절 — UE 5.8 의미): Num·
// Last Index, Get(번호 밖은 그대로), Set(자기 사본·제자리), Concatenate(상한 자름), Subset(양 끝
// 포함), Random Get(가중치·반복 금지·Reset 되감기), Shuffle(순열·끝 다시 섞기·직전 값 피함·trigger
// 통과), Value(String), 빌더 String·배열 상수와 형식 왕복.
namespace sound_graph_array_node_tests_file {

using namespace sound_node_harness;

namespace {

constexpr int32 FixedSeed = 7;
constexpr uint32 RandomDraws = 64;
constexpr uint32 ShuffleElements = 5;
constexpr uint32 ShuffleRounds = 6;
constexpr uint32 LongArray = 200;

SoundNodeSettings ArrayOf(SoundPinType type) noexcept {
    return Ints(static_cast<int32>(type));
}

SoundArrayView View(const float* values, uint32 count) noexcept {
    return SoundArrayView{values, count};
}

float FloatAt(const SoundArrayView& view, uint32 index) noexcept {
    return view.Elements<float>()[index];
}

} // namespace

// Num·Get Last Index는 블록마다 원소 수, 빈 배열은 0과 −1이다.
TEST(SoundGraph_ArrayNumAndLastIndex) {
    const float values[] = {1.0f, 2.0f, 3.0f};
    NodeHarness num("Sound.ArrayNum", ArrayOf(SoundPinType::FloatArray));
    num.SetArray(0, View(values, 3));
    num.Run();
    CHECK(num.IntOut(0) == 3);
    NodeHarness last("Sound.ArrayLastIndex", ArrayOf(SoundPinType::FloatArray));
    last.Run();
    CHECK(last.IntOut(0) == -1);
    last.SetArray(0, View(values, 3));
    last.Run();
    CHECK(last.IntOut(0) == 2);
}

// Get: 첫 블록은 trigger 없이 번호가 맞으면 복사(UE 생성자), 그 뒤는 trigger가 있을 때만, 번호 밖은
// 그대로다.
TEST(SoundGraph_ArrayGet) {
    const float values[] = {1.0f, 2.0f, 3.0f};
    NodeHarness get("Sound.ArrayGet", ArrayOf(SoundPinType::FloatArray));
    get.SetArray(1, View(values, 3));
    get.SetInt(2, 1);
    get.Run();
    CHECK(get.FloatOut(0) == 2.0f);
    get.SetInt(2, 2);
    get.Run();
    CHECK(get.FloatOut(0) == 2.0f);
    get.TriggerIn(0).Add(0);
    get.Run();
    CHECK(get.FloatOut(0) == 3.0f);
    get.SetInt(2, 9);
    get.TriggerIn(0).Add(0);
    get.Run();
    CHECK(get.FloatOut(0) == 3.0f);
}

// Set: 첫 블록에 Init Array를 사본으로, trigger마다 제자리 쓰기(번호 밖 무시), 그 뒤 Init Array는
// 보지 않는다.
TEST(SoundGraph_ArraySet) {
    const float values[] = {1.0f, 2.0f, 3.0f};
    const float other[] = {7.0f};
    NodeHarness set("Sound.ArraySet", ArrayOf(SoundPinType::FloatArray));
    set.SetArray(1, View(values, 3));
    set.SetInt(2, 1);
    set.SetFloat(3, 9.0f);
    set.Run();
    CHECK(set.ArrayOut(0).count == 3 && FloatAt(set.ArrayOut(0), 1) == 2.0f);
    set.TriggerIn(0).Add(4);
    set.Run();
    CHECK(FloatAt(set.ArrayOut(0), 1) == 9.0f && values[1] == 2.0f);
    set.SetArray(1, View(other, 1));
    set.SetInt(2, 5);
    set.TriggerIn(0).Add(0);
    set.Run();
    CHECK(set.ArrayOut(0).count == 3 && FloatAt(set.ArrayOut(0), 2) == 3.0f);
}

// Concatenate: trigger 전은 빈 배열, trigger 때 Left + Right, 상한(256)에서 자른다.
TEST(SoundGraph_ArrayConcatenate) {
    float left[LongArray] = {};
    float right[LongArray] = {};
    for (uint32 index = 0; index < LongArray; ++index) {
        left[index] = static_cast<float>(index);
        right[index] = -static_cast<float>(index);
    }

    NodeHarness concat("Sound.ArrayConcatenate", ArrayOf(SoundPinType::FloatArray));
    concat.SetArray(1, View(left, 2));
    concat.SetArray(2, View(right, 3));
    concat.Run();
    CHECK(concat.ArrayOut(0).count == 0);
    concat.TriggerIn(0).Add(0);
    concat.Run();
    CHECK(concat.ArrayOut(0).count == 5 && FloatAt(concat.ArrayOut(0), 1) == 1.0f &&
          FloatAt(concat.ArrayOut(0), 4) == -2.0f);
    concat.SetArray(1, View(left, LongArray));
    concat.SetArray(2, View(right, LongArray));
    concat.TriggerIn(0).Add(0);
    concat.Run();
    CHECK(concat.ArrayOut(0).count == MaxSoundGraphArray);
    CHECK(FloatAt(concat.ArrayOut(0), LongArray) == 0.0f &&
          FloatAt(concat.ArrayOut(0), MaxSoundGraphArray - 1) ==
              -static_cast<float>(MaxSoundGraphArray - 1 - LongArray));
}

// Subset: 양 끝 포함(기본 0..0은 원소 하나), 범위는 자르고 Start > End는 빈 배열이다.
TEST(SoundGraph_ArraySubset) {
    const float values[] = {1.0f, 2.0f, 3.0f};
    NodeHarness subset("Sound.ArraySubset", ArrayOf(SoundPinType::FloatArray));
    subset.SetArray(1, View(values, 3));
    subset.TriggerIn(0).Add(0);
    subset.Run();
    CHECK(subset.ArrayOut(0).count == 1 && FloatAt(subset.ArrayOut(0), 0) == 1.0f);
    subset.SetInt(2, 1);
    subset.SetInt(3, 99);
    subset.TriggerIn(0).Add(0);
    subset.Run();
    CHECK(subset.ArrayOut(0).count == 2 && FloatAt(subset.ArrayOut(0), 1) == 3.0f);
    subset.SetInt(2, 2);
    subset.SetInt(3, 1);
    subset.TriggerIn(0).Add(0);
    subset.Run();
    CHECK(subset.ArrayOut(0).count == 0);
}

// Random Get: 가중치 0인 원소는 나오지 않는다, 반복 금지 1이면 연속 같은 번호가 없다, Reset은
// 수열을 되감는다(창은 유지 — 같은 seed면 같은 수열), 빈 배열은 trigger만 통과한다.
TEST(SoundGraph_ArrayRandomGet) {
    const float values[] = {10.0f, 20.0f, 30.0f, 40.0f};
    const float weights[] = {0.0f, 1.0f};
    NodeHarness weighted("Sound.ArrayRandomGet", ArrayOf(SoundPinType::FloatArray));
    weighted.SetArray(2, View(values, 4));
    weighted.SetArray(3, View(weights, 2));
    weighted.SetInt(4, FixedSeed);
    weighted.SetInt(5, 0);
    bool odd = true;
    for (uint32 draw = 0; draw < RandomDraws; ++draw) {
        weighted.TriggerIn(0).Add(0);
        weighted.Run();
        odd = odd && (weighted.IntOut(3) % 2) == 1;
    }

    CHECK(odd);

    NodeHarness spread("Sound.ArrayRandomGet", ArrayOf(SoundPinType::FloatArray));
    spread.SetArray(2, View(values, 4));
    spread.SetInt(4, FixedSeed);
    int32 previous = -1;
    bool repeated = false;
    for (uint32 draw = 0; draw < RandomDraws; ++draw) {
        spread.TriggerIn(0).Add(0);
        spread.Run();
        repeated = repeated || spread.IntOut(3) == previous;
        previous = spread.IntOut(3);
        CHECK(spread.FloatOut(2) == values[previous]);
    }

    CHECK(!repeated);

    NodeHarness empty("Sound.ArrayRandomGet", ArrayOf(SoundPinType::FloatArray));
    empty.TriggerIn(0).Add(3);
    empty.TriggerIn(1).Add(1);
    empty.Run();
    CHECK(SameFrames(empty.TriggerOut(0), {3}) && SameFrames(empty.TriggerOut(1), {1}));
    CHECK(empty.IntOut(3) == -1);
}

// Shuffle: 한 바퀴는 순열, 끝에서 다시 섞고 On Shuffle(직전 값이 첫 원소가 되지 않는다), On Next·On
// Reset Seed는 입력 trigger 그대로, Auto Shuffle 끄면 같은 순서를 되풀이한다.
TEST(SoundGraph_ArrayShuffle) {
    const float values[ShuffleElements] = {0.0f, 1.0f, 2.0f, 3.0f, 4.0f};
    NodeHarness shuffle("Sound.ArrayShuffle", ArrayOf(SoundPinType::FloatArray));
    shuffle.SetArray(3, View(values, ShuffleElements));
    shuffle.SetInt(4, FixedSeed);
    float previous = -1.0f;
    bool permutations = true;
    bool boundaryRepeat = false;
    for (uint32 round = 0; round < ShuffleRounds; ++round) {
        bool seen[ShuffleElements] = {};
        for (uint32 draw = 0; draw < ShuffleElements; ++draw) {
            shuffle.TriggerIn(0).Add(draw);
            shuffle.TriggerIn(2).Add(draw == 0 ? 7 : 0);
            shuffle.Run();
            CHECK(SameFrames(shuffle.TriggerOut(0), {draw}));
            CHECK(shuffle.TriggerOut(2).count == 1);
            CHECK(shuffle.TriggerOut(1).count == (round != 0 && draw == 0 ? 1u : 0u));
            const float value = shuffle.FloatOut(3);
            boundaryRepeat = boundaryRepeat || (draw == 0 && value == previous);
            seen[static_cast<uint32>(value)] = true;
            previous = value;
        }

        for (const bool hit : seen) {
            permutations = permutations && hit;
        }
    }

    CHECK(permutations);
    CHECK(!boundaryRepeat);

    NodeHarness fixed("Sound.ArrayShuffle", ArrayOf(SoundPinType::FloatArray));
    fixed.SetArray(3, View(values, ShuffleElements));
    fixed.SetInt(4, FixedSeed);
    fixed.SetBool(5, false);
    float order[ShuffleElements] = {};
    for (uint32 draw = 0; draw < ShuffleElements * 2; ++draw) {
        fixed.TriggerIn(0).Add(0);
        fixed.Run();
        if (draw < ShuffleElements) {
            order[draw] = fixed.FloatOut(3);
        } else {
            CHECK(fixed.FloatOut(3) == order[draw - ShuffleElements]);
            CHECK(fixed.TriggerOut(1).count == 0);
        }
    }
}

// Value(String): 처음 Init, Reset 뒤 Set이 이긴다(UE 블록 단위), 값은 주소다.
TEST(SoundGraph_ValueString) {
    SystemAllocator allocator;
    SoundGraphString initial(allocator);
    SoundGraphString target(allocator);
    REQUIRE(initial.text.TryAssign("init"));
    REQUIRE(target.text.TryAssign("target"));
    NodeHarness value("Sound.Value", ArrayOf(SoundPinType::String));
    value.SetString(2, &initial);
    value.SetString(3, &target);
    value.Run();
    CHECK(value.StringOut(2) == &initial);
    value.TriggerIn(0).Add(5);
    value.TriggerIn(1).Add(9);
    value.Run();
    CHECK(value.StringOut(2) == &target);
    value.TriggerIn(1).Add(0);
    value.Run();
    CHECK(value.StringOut(2) == &initial);
}

// 빌더 String·배열 상수: 같은 값은 같은 번호, 칸에 view·주소로 들어가고 형식 왕복 뒤도 같다(Num
// 3 → Float → Audio 출력, String 배열 Get).
TEST(SoundGraph_ArrayConstantsRoundTrip) {
    SystemAllocator allocator;
    SoundGraphBuilder builder(allocator);
    const uint32 hello = builder.AddString("hello").Value();
    CHECK(builder.AddString("hello").Value() == hello);
    SoundValue text = SoundValue::Of(SoundPinType::String);
    text.intValue = static_cast<int32>(hello);
    const SoundValue elements[] = {SoundValue::Float(1.0f), SoundValue::Float(2.0f),
                                   SoundValue::Float(3.0f)};
    const uint32 floats =
        builder.AddArray(SoundPinType::FloatArray, Span<const SoundValue>(elements)).Value();
    CHECK(builder.AddArray(SoundPinType::FloatArray, Span<const SoundValue>(elements)).Value() ==
          floats);
    const SoundValue strings[] = {text, SoundValue::Of(SoundPinType::String)};
    const uint32 stringArray =
        builder.AddArray(SoundPinType::StringArray, Span<const SoundValue>(strings)).Value();
    CHECK(!builder.AddArray(SoundPinType::FloatArray, Span<const SoundValue>(strings)));

    const uint32 num = builder.AddNode("Sound.ArrayNum", ArrayOf(SoundPinType::FloatArray)).Value();
    SoundNodeSettings intToFloat;
    intToFloat.ints[0] = static_cast<int32>(SoundPinType::Int);
    intToFloat.ints[1] = static_cast<int32>(SoundPinType::Float);
    SoundNodeSettings floatToAudio;
    floatToAudio.ints[0] = static_cast<int32>(SoundPinType::Float);
    floatToAudio.ints[1] = static_cast<int32>(SoundPinType::Audio);
    const uint32 toFloat = builder.AddNode("Sound.Convert", intToFloat).Value();
    const uint32 toAudio = builder.AddNode("Sound.Convert", floatToAudio).Value();
    const uint32 get =
        builder.AddNode("Sound.ArrayGet", ArrayOf(SoundPinType::StringArray)).Value();
    SoundValue floatArray = SoundValue::Of(SoundPinType::FloatArray);
    floatArray.intValue = static_cast<int32>(floats);
    SoundValue stringArrayValue = SoundValue::Of(SoundPinType::StringArray);
    stringArrayValue.intValue = static_cast<int32>(stringArray);
    REQUIRE(builder.SetDefault(num, 0, floatArray));
    REQUIRE(builder.SetDefault(get, 1, stringArrayValue));
    REQUIRE(builder.Connect(num, 0, toFloat, 0));
    REQUIRE(builder.Connect(toFloat, 0, toAudio, 0));
    REQUIRE(builder.SetOutputFormat(audio::ChannelLayout::Mono));
    REQUIRE(builder.ConnectOutput(0, toAudio, 0));
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    REQUIRE(built);
    CHECK(built.Value()->Strings().Size() == 1 && built.Value()->Arrays().Size() == 2);

    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*built.Value(), bytes));
    auto read = ReadSoundGraphProgram(bytes.View(), Span<const SoundGraphClip>(), allocator);
    REQUIRE(read);
    const SoundGraphArray& names = read.Value()->Arrays()[1];
    const SoundValue first = SoundArrayElement(names.type, names.View(), 0);
    CHECK(first.stringValue == &read.Value()->Strings()[0]);
    CHECK(first.stringValue->text.View() == "hello");
    CHECK(SoundArrayElement(names.type, names.View(), 1).stringValue == nullptr);
    const auto renders = [&](const SharedPtr<const SoundGraphProgram>& program) noexcept {
        auto instance = SoundGraphInstance::TryCreate(program, SoundNodeEnvironment{}, allocator);
        if (!instance) {
            return false;
        }

        instance.Value()->RenderBlock();
        return instance.Value()->Output(0)[0] == 3.0f;
    };

    CHECK(renders(built.Value()));
    CHECK(renders(read.Value()));
}

// 파라미터 값 소유자(3.57.31절): 원소·주소가 안에 있고, 같은 내용 비교, 잘못된 타입·상한은 오류,
// 인스턴스 String 배열 입력에 넣으면 Num이 원소 수다.
TEST(SoundGraph_ParameterValueHolders) {
    SystemAllocator allocator;
    const StringView names[] = {"a", "b"};
    auto strings =
        SoundGraphParameterValue::MakeStringArray(allocator, Span<const StringView>(names));
    auto again =
        SoundGraphParameterValue::MakeStringArray(allocator, Span<const StringView>(names));
    REQUIRE(strings && again);
    const SoundValue& value = strings.Value()->Value();
    CHECK(value.type == SoundPinType::StringArray && value.arrayValue != nullptr);
    CHECK(SoundArrayElement(value.type, value.arrayValue->View(), 1).stringValue->text.View() ==
          "b");
    CHECK(strings.Value()->SameContent(*again.Value()));
    auto other = SoundGraphParameterValue::MakeString(allocator, "a");
    REQUIRE(other);
    CHECK(!strings.Value()->SameContent(*other.Value()));
    const SoundValue wrong[] = {SoundValue::Int(1)};
    CHECK(SoundGraphParameterValue::MakeScalarArray(allocator, SoundPinType::FloatArray,
                                                    Span<const SoundValue>(wrong))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(SoundGraphParameterValue::MakeScalarArray(allocator, SoundPinType::StringArray,
                                                    Span<const SoundValue>())
              .Error() == ErrorCode::InvalidArgument);
    auto noClip = SoundGraphParameterValue::MakeClip(allocator, SoundGraphClip{});
    REQUIRE(noClip);
    CHECK(noClip.Value()->Value().clipValue == nullptr);

    SoundGraphBuilder builder(allocator);
    const uint32 input =
        builder
            .AddInput("Names", SoundPinType::StringArray, SoundValue::Of(SoundPinType::StringArray))
            .Value();
    const uint32 num =
        builder.AddNode("Sound.ArrayNum", ArrayOf(SoundPinType::StringArray)).Value();
    SoundNodeSettings intToFloat;
    intToFloat.ints[0] = static_cast<int32>(SoundPinType::Int);
    intToFloat.ints[1] = static_cast<int32>(SoundPinType::Float);
    SoundNodeSettings floatToAudio;
    floatToAudio.ints[0] = static_cast<int32>(SoundPinType::Float);
    floatToAudio.ints[1] = static_cast<int32>(SoundPinType::Audio);
    const uint32 toFloat = builder.AddNode("Sound.Convert", intToFloat).Value();
    const uint32 toAudio = builder.AddNode("Sound.Convert", floatToAudio).Value();
    REQUIRE(builder.ConnectInput(input, num, 0));
    REQUIRE(builder.Connect(num, 0, toFloat, 0));
    REQUIRE(builder.Connect(toFloat, 0, toAudio, 0));
    REQUIRE(builder.SetOutputFormat(audio::ChannelLayout::Mono));
    REQUIRE(builder.ConnectOutput(0, toAudio, 0));
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    REQUIRE(built);
    auto instance = SoundGraphInstance::TryCreate(built.Value(), SoundNodeEnvironment{}, allocator);
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    CHECK(instance.Value()->Output(0)[0] == 0.0f);
    REQUIRE(instance.Value()->SetValue(input, value));
    instance.Value()->RenderBlock();
    CHECK(instance.Value()->Output(0)[0] == 2.0f);
}

} // namespace sound_graph_array_node_tests_file
