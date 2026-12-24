#include "SoundGraphToolsTestEnv.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>
#include <TestSupport/Test.h>

// AU10h4a 모든 노드 종류의 상태 잇기 시험이다(Docs/Design/AudioSystem 3.60b.6절): 재생 중에 같은
// 그래프의 새 인스턴스로 상태를 이으면, 잇지 않고 계속 돈 인스턴스와 표본·값·trigger가 모두 같다.
// 이은 뒤 옛 인스턴스를 없애고 그 메모리를 쓰레기 값으로 채운다 — 이은 상태에 옛 버퍼 주소가 남아
// 있으면 결과가 달라진다. 문서 노드 종류 테이블을 그대로 돌아 새로 더한 종류도 저절로 시험한다.
using namespace rocks;
namespace sound_graph_carry_all_nodes_tests_file {

using namespace rocks::soundgraph;
using namespace sound_graph_tools_test_env;

namespace {

// 잇기 전과 뒤에 도는 블록 수다. 딜레이·엔벌로프·반복 trigger가 모두 값을 낼 만큼 길다.
constexpr uint32 BlocksBefore = 40;
constexpr uint32 BlocksAfter = 40;
constexpr double DriverPeriodSeconds = 0.011;
constexpr float ArrayValues[] = {0.25f, -0.5f, 0.75f};
constexpr uint32 MaxCarryAudioOutputs = audio::MaxOutputChannels;

// 놓은 메모리를 쓰레기 값으로 채우고 끝날 때까지 돌려주지 않는 allocator다. 놓은 뒤에 읽으면 엉뚱한
// 값이 나온다.
class PoisonAllocator final : public Allocator {
public:
    explicit PoisonAllocator(Allocator& allocator) noexcept
        : allocator_(allocator), blocks_(allocator) {
    }

    ~PoisonAllocator() {
        for (const BlockRecord& block : blocks_) {
            CHECK(block.released);
            CHECK(allocator_.Deallocate(block.address));
        }
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        auto made = allocator_.Allocate(bytes, alignment, tag);
        if (made && !blocks_.TryPushBack(BlockRecord{made.Value(), bytes, false})) {
            (void)allocator_.Deallocate(made.Value());
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return made;
    }

    Result<void> Deallocate(void* address) noexcept override {
        for (BlockRecord& block : blocks_) {
            if (block.address == address && !block.released) {
                platform::MemorySet(address, PoisonByte, block.bytes);
                block.released = true;
                return Result<void>::Success();
            }
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

private:
    static constexpr uint8 PoisonByte = 0xCD;

    struct BlockRecord {
        void* address = nullptr;
        usize bytes = 0;
        bool released = false;
    };

    Allocator& allocator_;
    Array<BlockRecord> blocks_;
};

// type 입력에 넣을 상수다(Clip·배열은 빌더 테이블 번호). 기본값을 쓸 타입이면 false다.
bool DriverValue(SoundGraphBuilder& builder, SoundPinType type,
                 const SharedPtr<const SoundPcm>& clip, SoundValue& out) noexcept {
    out = SoundValue::Of(type);
    if (type == SoundPinType::Clip) {
        out.intValue = static_cast<int32>(builder.AddClip(clip).Value());
        return true;
    }

    if (!IsSoundArrayType(type) || type == SoundPinType::WaveTableBankArray) {
        return false;
    }

    SoundValue elements[3];
    const SoundPinType element = SoundArrayElementType(type);
    for (uint32 index = 0; index < 3; ++index) {
        elements[index] = SoundValue::Of(element);
        elements[index].floatValue = ArrayValues[index];
        elements[index].timeValue = ArrayValues[index];
        elements[index].boolValue = index == 1;
        elements[index].intValue = static_cast<int32>(index);
        if (element == SoundPinType::Clip) {
            elements[index].intValue = static_cast<int32>(builder.AddClip(clip).Value());
        } else if (element == SoundPinType::String) {
            elements[index].intValue = static_cast<int32>(
                builder.AddString(index == 0 ? "a" : (index == 1 ? "b" : "c")).Value());
        }
    }

    auto added = builder.AddArray(type, Span<const SoundValue>(elements));
    out.intValue = added ? static_cast<int32>(added.Value()) : -1;
    return added.IsOk();
}

bool IsComparedValue(SoundPinType type) noexcept {
    return type == SoundPinType::Float || type == SoundPinType::Int || type == SoundPinType::Bool ||
           type == SoundPinType::Time || type == SoundPinType::Trigger;
}

// 노드 하나에 잡음(Audio)과 반복 trigger를 넣고 모든 출력을 그래프 출력으로 내는 프로그램이다.
SharedPtr<const SoundGraphProgram> NodeGraph(const SoundDocumentNodeType& type,
                                             const SharedPtr<const SoundPcm>& clip,
                                             Allocator& allocator) noexcept {
    const SoundNodeType* runtime = FindSoundNodeType(type.runtimeId);
    SoundNodeLayout layout;
    if (runtime == nullptr || !runtime->describe(type.settings, layout)) {
        return {};
    }

    SoundGraphBuilder builder(allocator);
    const uint32 node = builder.AddNode(type.runtimeId, type.settings).Value();
    const uint32 noise = builder.AddNode("Sound.Noise", SoundNodeSettings{}).Value();
    const uint32 repeat = builder.AddNode("Sound.TriggerRepeat", SoundNodeSettings{}).Value();
    bool ok = builder.ConnectInput(SoundGraphOnPlayInput, repeat, 0).IsOk() &&
              builder.SetDefault(repeat, 2, SoundValue::Time(DriverPeriodSeconds)).IsOk() &&
              builder.SetDefault(noise, 0, SoundValue::Int(7)).IsOk() &&
              builder.SetOutputFormat(audio::ChannelLayout::Surround71).IsOk();
    bool firstTrigger = true;
    for (uint32 pin = 0; pin < layout.inputCount; ++pin) {
        const SoundPinType input = layout.inputs[pin].type;
        SoundValue value;
        if (input == SoundPinType::Audio) {
            ok = builder.Connect(noise, 0, node, pin).IsOk() && ok;
        } else if (input == SoundPinType::Trigger) {
            // 첫 trigger는 반복, 나머지(Stop·Reset류)는 시작 때 한 번이다.
            ok = (firstTrigger ? builder.Connect(repeat, 0, node, pin)
                               : builder.ConnectInput(SoundGraphOnPlayInput, node, pin))
                     .IsOk() &&
                 ok;
            firstTrigger = false;
        } else if (DriverValue(builder, input, clip, value)) {
            ok = builder.SetDefault(node, pin, value).IsOk() && ok;
        }
    }

    uint32 channel = 0;
    char name[] = "v00";
    for (uint32 pin = 0; pin < layout.outputCount; ++pin) {
        const SoundPinType output = layout.outputs[pin].type;
        if (output == SoundPinType::Audio && channel < MaxCarryAudioOutputs) {
            ok = builder.ConnectOutput(channel++, node, pin).IsOk() && ok;
        } else if (IsComparedValue(output)) {
            name[1] = static_cast<char>('0' + pin / 10);
            name[2] = static_cast<char>('0' + pin % 10);
            auto added = builder.AddValueOutput(StringView(name, 3), output);
            ok = added && builder.ConnectValueOutput(added.Value(), node, pin).IsOk() && ok;
        }
    }

    for (uint32 index = 0; index < 3; ++index) {
        ok = builder.SetNodeKey(index, Guid{1, index + 1}).IsOk() && ok;
    }

    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    return ok && built ? built.Value() : SharedPtr<const SoundGraphProgram>{};
}

bool SameBlock(const SoundGraphInstance& left, const SoundGraphInstance& right) noexcept {
    for (uint32 channel = 0; channel < left.Program().OutputChannels(); ++channel) {
        if (platform::MemoryCompare(left.Output(channel), right.Output(channel),
                                    SoundGraphBlockFrames * sizeof(float)) != 0) {
            return false;
        }
    }

    const Span<const SoundGraphValueOutput> values = left.Program().ValueOutputs();
    for (uint32 index = 0; index < values.Size(); ++index) {
        const void* a = left.ValueOutput(index);
        const void* b = right.ValueOutput(index);
        if (values[index].type == SoundPinType::Trigger) {
            const TriggerBuffer& first = *static_cast<const TriggerBuffer*>(a);
            const TriggerBuffer& second = *static_cast<const TriggerBuffer*>(b);
            if (first.count != second.count ||
                platform::MemoryCompare(first.frames, second.frames,
                                        first.count * sizeof(first.frames[0])) != 0) {
                return false;
            }

            continue;
        }

        const usize bytes = values[index].type == SoundPinType::Bool   ? sizeof(bool)
                            : values[index].type == SoundPinType::Time ? sizeof(double)
                                                                       : sizeof(float);
        if (platform::MemoryCompare(a, b, bytes) != 0) {
            return false;
        }
    }

    return true;
}

} // namespace

// 등록된 모든 런타임 종류에 규칙이 있다(없으면 교체 때 부를 함수가 없다).
TEST(SoundGraphCarry_EveryTypeHasRule) {
    for (const SoundNodeType* type : SoundNodeTypes()) {
        CHECK(type->carry != nullptr);
    }
}

TEST(SoundGraphCarry_EveryTypeContinues) {
    SystemAllocator allocator;
    const SharedPtr<const SoundPcm> clip = RampClip(allocator);
    SoundNodeEnvironment environment;
    environment.seed = 11;
    uint32 tested = 0;
    for (const SoundDocumentNodeType& type : SoundDocumentNodeTypes()) {
        if (type.role != SoundDocumentRole::Runtime) {
            continue;
        }

        const SharedPtr<const SoundGraphProgram> program = NodeGraph(type, clip, allocator);
        if (!program) {
            Log::Error(LogCategory{"Test"}, "Sound node {Type} has no carry test graph", type.type);
            CHECK(false);
            continue;
        }

        auto steady = SoundGraphInstance::TryCreate(program, environment, allocator);
        auto next = SoundGraphInstance::TryCreate(program, environment, allocator);
        REQUIRE(steady && next);
        for (uint32 block = 0; block < BlocksBefore; ++block) {
            steady.Value()->RenderBlock();
        }

        PoisonAllocator poison(allocator);
        {
            auto old = SoundGraphInstance::TryCreate(program, environment, poison);
            REQUIRE(old);
            for (uint32 block = 0; block < BlocksBefore; ++block) {
                old.Value()->RenderBlock();
            }

            REQUIRE(next.Value()->PrepareCarry(*old.Value()));
            CHECK(next.Value()->CarriedNodes() == program->Nodes().Size());
            next.Value()->CarryFrom(*old.Value());
            next.Value()->AdoptPrevious(*old.Value());
        }

        bool same = true;
        for (uint32 block = 0; block < BlocksAfter && same; ++block) {
            steady.Value()->RenderBlock();
            next.Value()->RenderBlock();
            same = SameBlock(*steady.Value(), *next.Value());
        }

        if (!same) {
            Log::Error(LogCategory{"Test"}, "Sound node {Type} does not continue after a carry",
                       type.type);
        }

        CHECK(same);
        ++tested;
    }

    CHECK(tested >= SoundNodeTypes().Size());
}

} // namespace sound_graph_carry_all_nodes_tests_file
