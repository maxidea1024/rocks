#include "SoundGraphToolsTestEnv.h"

#include <Core/Move.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraphTools/SoundGraphAssetTools.h>

// AU10f5d1 String·배열 문서 컴파일 시험이다(Docs/Design/AudioSystem 3.57.29절): 배열 상수는 런타임
// 노드 없이 받는 핀 기본값, 배열 변수 Get Delayed(깊은 복사), Clip 배열 원소의 clip 수집, String
// 변수 처음 값 비교(같은 값은 같은 번호).
namespace sound_graph_array_compile_tests_file {

using namespace sound_graph_tools_test_env;

namespace {

constexpr Guid ArrayClipAsset{0x534e44434c495032ull, 3};

Array<uint8> FloatArrayConstant(SoundToolsEnv& env, Span<const float> values) noexcept {
    Allocator& allocator = env.objects.ObjectAllocator();
    SoundConstantProperties properties(allocator);
    for (const float value : values) {
        SoundArrayElementValue element(allocator);
        element.floatValue = value;
        if (!properties.arrayValue.TryPushBack(Move(element))) {
            platform::Fatal("Sound graph array test element was not added");
        }
    }

    return env.Save(properties);
}

Array<uint8> StringVariable(SoundToolsEnv& env, StringView name, StringView text) noexcept {
    SoundVariableProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name) || !properties.stringValue.TryAssign(text)) {
        platform::Fatal("Sound graph array test variable was not assigned");
    }

    return env.Save(properties);
}

Array<uint8> ArrayVariable(SoundToolsEnv& env, StringView name) noexcept {
    SoundVariableProperties properties(env.objects.ObjectAllocator());
    if (!properties.name.TryAssign(name)) {
        platform::Fatal("Sound graph array test variable was not assigned");
    }

    return env.Save(properties);
}

// Float 값 → Gain(Float → Audio) → mono 출력이다.
void OutputFloat(SoundDocument& document, Guid from, StringView pin) noexcept {
    const Guid gain = document.Add("Sound.Gain");
    const Guid output = document.Add("Sound.Output.Mono");
    document.Connect(from, pin, gain, "In");
    document.Connect(gain, "Out", output, "Out 0");
}

UniquePtr<SoundGraphInstance> Instantiate(SharedPtr<const SoundGraphProgram> program,
                                          Allocator& allocator) noexcept {
    auto made = SoundGraphInstance::TryCreate(Move(program), SoundNodeEnvironment{}, allocator);
    if (!made) {
        platform::Fatal("Sound graph array test instance was not created");
    }

    return Move(made.Value());
}

} // namespace

// 배열 상수 → Get(Index 1) → 출력: 런타임 상수 노드 없이 0.25가 나온다.
TEST(SoundGraphTools_ArrayConstantFeedsGet) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const float values[] = {0.5f, 0.25f};
    const Guid constant = document.Add("Sound.Constant.FloatArray",
                                       FloatArrayConstant(env, Span<const float>(values)));
    const Guid get = document.Add("Sound.ArrayGet.Float");
    SoundPinValue index(env.objects.ObjectAllocator());
    index.intValue = 1;
    document.SetValue(get, "Index", index);
    document.Connect(constant, "Value", get, "Array");
    OutputFloat(document, get, "Element");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    for (const SoundGraphNodeRecord& node : compiled.Value()->Nodes()) {
        CHECK(!node.type->id.StartsWith("Sound.Constant"));
    }

    UniquePtr<SoundGraphInstance> instance = Instantiate(compiled.Value(), env.allocator);
    instance->RenderBlock();
    CHECK(instance->Output(0)[0] == 0.25f);
}

// 배열 변수: Set ← 상수 {1, 2}, Get Delayed → Num → 출력. 첫 블록은 처음 값(빈 배열 0), 다음은 2다.
TEST(SoundGraphTools_ArrayVariableDelayed) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    const float values[] = {1.0f, 2.0f};
    const Guid constant = document.Add("Sound.Constant.FloatArray",
                                       FloatArrayConstant(env, Span<const float>(values)));
    const Guid set = document.Add("Sound.VariableSet.FloatArray", ArrayVariable(env, "list"));
    const Guid delayed =
        document.Add("Sound.VariableGetDelayed.FloatArray", ArrayVariable(env, "list"));
    const Guid num = document.Add("Sound.ArrayNum.Float");
    const Guid toFloat = document.Add("Sound.Add.Float");
    document.Connect(constant, "Value", set, "Value");
    document.Connect(delayed, "Value", num, "Array");
    document.Connect(num, "Num", toFloat, "A");
    OutputFloat(document, toFloat, "Out");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    UniquePtr<SoundGraphInstance> instance = Instantiate(compiled.Value(), env.allocator);
    instance->RenderBlock();
    CHECK(instance->Output(0)[0] == 0.0f);
    instance->RenderBlock();
    CHECK(instance->Output(0)[0] == 2.0f);
}

// Clip 배열 원소의 clip도 clip 표 수집에 든다.
TEST(SoundGraphTools_ArrayClipCollected) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    SoundConstantProperties properties(env.objects.ObjectAllocator());
    SoundArrayElementValue element(env.objects.ObjectAllocator());
    element.clipAsset = AssetId{ArrayClipAsset};
    REQUIRE(properties.arrayValue.TryPushBack(Move(element)));
    (void)document.Add("Sound.Constant.ClipArray", env.Save(properties));
    REQUIRE(document.ready);
    Array<Guid> clips(env.allocator);
    REQUIRE(CollectSoundGraphClipIds(document.document, env.allocator, clips));
    CHECK(clips.Size() == 1 && clips[0] == ArrayClipAsset);
}

// String 변수: 같은 처음 값은 한 변수, 다르면 VariableMismatch다.
TEST(SoundGraphTools_StringVariableInitials) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    const auto compileWith = [&](StringView second, bool& mismatch) noexcept {
        SoundDocument document(env);
        const Guid first = document.Add("Sound.VariableGet.String", StringVariable(env, "s", "a"));
        const Guid other =
            document.Add("Sound.VariableGet.String", StringVariable(env, "s", second));
        const Guid value = document.Add("Sound.Value.String");
        document.Connect(first, "Value", value, "Init Value");
        document.Connect(other, "Value", value, "Target Value");
        const Guid onPlay = document.Add("Sound.OnPlay");
        const Guid player = document.Add("Sound.ClipPlayer.Mono");
        const Guid output = document.Add("Sound.Output.Mono");
        document.Connect(onPlay, "On Play", player, "Play");
        document.Connect(value, "On Set", player, "Stop");
        document.Connect(player, "Out 0", output, "Out 0");
        nodegraph::GraphDiagnosticList diagnostics(env.allocator);
        auto compiled = document.Compile(diagnostics, {});
        mismatch = HasDiagnostic(diagnostics, SoundGraphDiagnosticCode::VariableMismatch);
        return static_cast<bool>(compiled);
    };

    bool mismatch = false;
    CHECK(compileWith("a", mismatch));
    CHECK(!mismatch);
    CHECK(!compileWith("b", mismatch));
    CHECK(mismatch);
}

// 배열 그래프 입력(3.57.31절): 기본값은 값 Record의 arrayValue이고 파라미터 이름으로 찾는다.
TEST(SoundGraphTools_ArrayGraphInput) {
    SoundToolsEnv env;
    REQUIRE(env.ready);
    SoundDocument document(env);
    Allocator& allocator = env.objects.ObjectAllocator();
    SoundGraphInputProperties properties(allocator);
    REQUIRE(properties.name.TryAssign("Levels"));
    SoundArrayElementValue element(allocator);
    element.floatValue = 0.5f;
    REQUIRE(properties.arrayValue.TryPushBack(Move(element)));
    const Guid input = document.Add("Sound.Input.FloatArray", env.Save(properties));
    const Guid get = document.Add("Sound.ArrayGet.Float");
    document.Connect(input, "Value", get, "Array");
    OutputFloat(document, get, "Element");
    REQUIRE(document.ready);
    nodegraph::GraphDiagnosticList diagnostics(env.allocator);
    auto compiled = document.Compile(diagnostics, {});
    REQUIRE(compiled);
    const uint32 found = compiled.Value()->FindInput("Levels");
    REQUIRE(found != NoSoundSlot);
    CHECK(compiled.Value()->Inputs()[found].type == SoundPinType::FloatArray);
    UniquePtr<SoundGraphInstance> instance = Instantiate(compiled.Value(), env.allocator);
    instance->RenderBlock();
    CHECK(instance->Output(0)[0] == 0.5f);
}

} // namespace sound_graph_array_compile_tests_file
