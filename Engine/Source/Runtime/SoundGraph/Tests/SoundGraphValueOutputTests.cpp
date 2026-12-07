#include <AudioAssets/SoundPcm.h>
#include <Core/Memory/SystemAllocator.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <TestSupport/Test.h>

// AU10f7a1 이름 붙은 값 출력 시험이다(Docs/Design/AudioSystem 3.57.44절): 빌더 값 출력 칸을
// 인스턴스가 블록 뒤 읽게 한다, 이름 빈·Audio·중복·연결 누락·형식 다름은 빌드 오류, 직렬화 왕복이
// 이름·형식·칸을 지킨다.
namespace sound_graph_value_output_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

// 오실레이터 → mono 출력, Float 더하기(1.5 + 2) → 값 출력 "Sum"이다.
SharedPtr<const SoundGraphProgram> SumGraph(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    const uint32 oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{}).Value();
    const uint32 add = builder.AddNode("Sound.Add.Float", SoundNodeSettings{}).Value();
    const uint32 output = builder.AddValueOutput("Sum", SoundPinType::Float).Value();
    const bool ok = builder.SetDefault(add, 0, SoundValue::Float(1.5f)).IsOk() &&
                    builder.SetDefault(add, 1, SoundValue::Float(2.0f)).IsOk() &&
                    builder.ConnectValueOutput(output, add, 0).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, oscillator, 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph value output test graph was not built");
    }

    return built.Value();
}

float FirstValue(const SharedPtr<const SoundGraphProgram>& program, Allocator& allocator) noexcept {
    auto instance = SoundGraphInstance::TryCreate(program, SoundNodeEnvironment{}, allocator);
    if (!instance) {
        platform::Fatal("Sound graph value output test instance was not created");
    }

    instance.Value()->RenderBlock();
    return *static_cast<const float*>(instance.Value()->ValueOutput(0));
}

} // namespace

// 값 출력은 이름으로 찾고 블록 뒤 그 칸에 노드 출력 값이 있다.
TEST(SoundGraph_ValueOutputReadsSlot) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> program = SumGraph(allocator);
    REQUIRE(program->ValueOutputs().Size() == 1);
    CHECK(program->FindValueOutput("Sum") == 0);
    CHECK(program->FindValueOutput("Other") == NoSoundSlot);
    CHECK(program->ValueOutputs()[0].type == SoundPinType::Float);
    CHECK(FirstValue(program, allocator) == 3.5f);
}

// 빈 이름·Audio 형식·이름 중복·형식 다른 연결·연결 누락은 오류다.
TEST(SoundGraph_ValueOutputErrors) {
    SystemAllocator allocator;
    {
        SoundGraphBuilder builder(allocator);
        CHECK(!builder.AddValueOutput("", SoundPinType::Float));
        CHECK(builder.FirstError().code == SoundGraphBuildCode::TypeMismatch);
    }

    {
        SoundGraphBuilder builder(allocator);
        CHECK(!builder.AddValueOutput("Level", SoundPinType::Audio));
    }

    {
        SoundGraphBuilder builder(allocator);
        CHECK(builder.AddValueOutput("Level", SoundPinType::Float));
        CHECK(!builder.AddValueOutput("Level", SoundPinType::Int));
        CHECK(builder.FirstError().code == SoundGraphBuildCode::DuplicateOutputName);
    }

    {
        SoundGraphBuilder builder(allocator);
        const uint32 add = builder.AddNode("Sound.Add.Float", SoundNodeSettings{}).Value();
        const uint32 output = builder.AddValueOutput("Count", SoundPinType::Int).Value();
        CHECK(!builder.ConnectValueOutput(output, add, 0));
        CHECK(builder.FirstError().code == SoundGraphBuildCode::TypeMismatch);
    }

    {
        SoundGraphBuilder builder(allocator);
        const uint32 oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{}).Value();
        CHECK(builder.AddValueOutput("Loose", SoundPinType::Float));
        CHECK(builder.SetOutputFormat(audio::ChannelLayout::Mono));
        CHECK(builder.ConnectOutput(0, oscillator, 0));
        SoundGraphBuildError error;
        CHECK(!builder.Build(allocator, error));
        CHECK(error.code == SoundGraphBuildCode::MissingValueOutput);
        CHECK(error.pin == 0);
    }
}

// 직렬화 왕복이 값 출력(이름·형식·칸)을 지키고 다시 읽은 프로그램도 같은 값을 낸다.
TEST(SoundGraph_ValueOutputFormatRoundTrip) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> original = SumGraph(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*original, bytes));
    auto read =
        ReadSoundGraphProgram(bytes.View(), Span<const SharedPtr<const SoundPcm>>(), allocator);
    REQUIRE(read);
    REQUIRE(read.Value()->ValueOutputs().Size() == 1);
    CHECK(read.Value()->ValueOutputs()[0].name.View() == "Sum");
    CHECK(read.Value()->ValueOutputs()[0].slot == original->ValueOutputs()[0].slot);
    CHECK(FirstValue(read.Value(), allocator) == 3.5f);
}

} // namespace sound_graph_value_output_tests_file
