#include <AudioAssets/SoundPcm.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraph/SoundGraphServices.h>
#include <TestSupport/Test.h>

// AU10f7b Send·Receive 시험이다(Docs/Design/AudioSystem 3.57.44절): 빌더 주소 표(중복은 같은 번호,
// 빈 이름·보낼 수 없는 형식·한도 초과는 오류), 직렬화 왕복, 두 인스턴스 사이 값·trigger 전달,
// 보내기 전 Default, 채널 없음(서비스 없음)도 Default, 인스턴스 소멸 때 채널을 놓는다.
namespace sound_graph_transmit_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

constexpr uint32 FakeTransmitSlots = 4;
constexpr usize FakeTransmitNameBytes = 32;
constexpr float SentValue = 3.5f;
constexpr float DefaultValue = 7.0f;
constexpr int32 SentTriggers = 3;

// 시험용 채널 표다(주소 이름은 짧다 — 엔진 GraphTransmitTable과 같은 참조 계수 규칙).
class FakeTransmitter final : public SoundGraphTransmitter {
public:
    Result<SoundGraphTransmitChannel*> Acquire(StringView address,
                                               SoundPinType type) noexcept override {
        using Acquired = Result<SoundGraphTransmitChannel*>;
        ++acquires;
        Slot* free = nullptr;
        for (Slot& slot : slots_) {
            if (slot.refs != 0 && slot.type == type && slot.Name() == address) {
                ++slot.refs;
                return Acquired::Success(&slot.channel);
            }

            free = free == nullptr && slot.refs == 0 ? &slot : free;
        }

        if (free == nullptr || address.ByteCount() > FakeTransmitNameBytes) {
            return Acquired::Failure(ErrorCode::CapacityExceeded);
        }

        platform::MemoryCopy(free->name, address.Data(), address.ByteCount());
        free->length = address.ByteCount();
        free->type = type;
        free->refs = 1;
        free->channel = SoundGraphTransmitChannel{};
        return Acquired::Success(&free->channel);
    }

    void Release(SoundGraphTransmitChannel* channel) noexcept override {
        ++releases;
        for (Slot& slot : slots_) {
            if (&slot.channel == channel && slot.refs != 0) {
                --slot.refs;
            }
        }
    }

    uint32 acquires = 0;
    uint32 releases = 0;

private:
    struct Slot {
        StringView Name() const noexcept {
            return StringView(name, length);
        }

        char name[FakeTransmitNameBytes] = {};
        usize length = 0;
        SoundPinType type = SoundPinType::Float;
        uint32 refs = 0;
        SoundGraphTransmitChannel channel;
    };

    Slot slots_[FakeTransmitSlots];
};

SoundNodeSettings TransmitSettings(SoundPinType type, uint32 address) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = static_cast<int32>(type);
    settings.ints[1] = static_cast<int32>(address);
    return settings;
}

SharedPtr<const SoundGraphProgram> Finish(SoundGraphBuilder& builder, uint32 oscillator, bool ok,
                                          Allocator& allocator) noexcept {
    ok = ok && builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
         builder.ConnectOutput(0, oscillator, 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph transmit test graph was not built");
    }

    return built.Value();
}

// Float 더하기(1.5 + 2) → Send.Float "Level", OnPlay → TriggerRepeat(64 frame 간격 세 번) →
// Send.Trigger "Hit"이다.
SharedPtr<const SoundGraphProgram> SenderGraph(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    const uint32 level = builder.AddAddress("Level", SoundPinType::Float).Value();
    const uint32 hit = builder.AddAddress("Hit", SoundPinType::Trigger).Value();
    const uint32 oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{}).Value();
    const uint32 add = builder.AddNode("Sound.Add.Float", SoundNodeSettings{}).Value();
    const uint32 sendLevel =
        builder.AddNode("Sound.Send", TransmitSettings(SoundPinType::Float, level)).Value();
    const uint32 repeat = builder.AddNode("Sound.TriggerRepeat", SoundNodeSettings{}).Value();
    const uint32 sendHit =
        builder.AddNode("Sound.Send", TransmitSettings(SoundPinType::Trigger, hit)).Value();
    constexpr double PeriodSeconds = 64.0 / static_cast<double>(audio::DefaultMixSampleRate);
    const bool ok = builder.SetDefault(add, 0, SoundValue::Float(1.5f)).IsOk() &&
                    builder.SetDefault(add, 1, SoundValue::Float(2.0f)).IsOk() &&
                    builder.Connect(add, 0, sendLevel, 0).IsOk() &&
                    builder.SetDefault(repeat, 2, SoundValue::Time(PeriodSeconds)).IsOk() &&
                    builder.SetDefault(repeat, 3, SoundValue::Int(SentTriggers)).IsOk() &&
                    builder.ConnectInput(SoundGraphOnPlayInput, repeat, 0).IsOk() &&
                    builder.Connect(repeat, 0, sendHit, 0).IsOk();
    return Finish(builder, oscillator, ok, allocator);
}

// Receive.Float "Level"(Default 7) → 값 출력 "Level", Receive.Trigger "Hit" → 값 출력 "Hit"이다.
SharedPtr<const SoundGraphProgram> ReceiverGraph(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    const uint32 level = builder.AddAddress("Level", SoundPinType::Float).Value();
    const uint32 hit = builder.AddAddress("Hit", SoundPinType::Trigger).Value();
    const uint32 oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{}).Value();
    const uint32 receiveLevel =
        builder.AddNode("Sound.Receive", TransmitSettings(SoundPinType::Float, level)).Value();
    const uint32 receiveHit =
        builder.AddNode("Sound.Receive", TransmitSettings(SoundPinType::Trigger, hit)).Value();
    const uint32 levelOutput = builder.AddValueOutput("Level", SoundPinType::Float).Value();
    const uint32 hitOutput = builder.AddValueOutput("Hit", SoundPinType::Trigger).Value();
    const bool ok = builder.SetDefault(receiveLevel, 0, SoundValue::Float(DefaultValue)).IsOk() &&
                    builder.ConnectValueOutput(levelOutput, receiveLevel, 0).IsOk() &&
                    builder.ConnectValueOutput(hitOutput, receiveHit, 0).IsOk();
    return Finish(builder, oscillator, ok, allocator);
}

float LevelOf(const SoundGraphInstance& instance) noexcept {
    return *static_cast<const float*>(instance.ValueOutput(0));
}

} // namespace

// 주소 표: 같은 (이름, 형식)은 같은 번호, 빈 이름·Audio·String은 TypeMismatch, 한도 초과는
// TooManyAddresses다.
TEST(SoundGraph_TransmitAddressTable) {
    SystemAllocator allocator;
    {
        SoundGraphBuilder builder(allocator);
        const auto first = builder.AddAddress("Level", SoundPinType::Float);
        const auto again = builder.AddAddress("Level", SoundPinType::Float);
        const auto other = builder.AddAddress("Level", SoundPinType::Int);
        REQUIRE(first);
        REQUIRE(again);
        REQUIRE(other);
        CHECK(first.Value() == again.Value());
        CHECK(other.Value() != first.Value());
    }

    {
        SoundGraphBuilder builder(allocator);
        CHECK(!builder.AddAddress("", SoundPinType::Float));
        CHECK(builder.FirstError().code == SoundGraphBuildCode::TypeMismatch);
    }

    {
        SoundGraphBuilder builder(allocator);
        CHECK(!builder.AddAddress("Wave", SoundPinType::Audio));
        CHECK(!builder.AddAddress("Text", SoundPinType::String));
    }

    {
        SoundGraphBuilder builder(allocator);
        char name[8] = {};
        for (uint32 index = 0; index < MaxSoundGraphAddresses; ++index) {
            name[0] = static_cast<char>('A' + index % 26);
            name[1] = static_cast<char>('A' + index / 26);
            REQUIRE(builder.AddAddress(StringView(name, 2), SoundPinType::Float));
        }

        CHECK(!builder.AddAddress("Overflow", SoundPinType::Float));
        CHECK(builder.FirstError().code == SoundGraphBuildCode::TooManyAddresses);
    }
}

// 직렬화 왕복이 주소(이름·형식·순서)를 지킨다.
TEST(SoundGraph_TransmitFormatRoundTrip) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> original = SenderGraph(allocator);
    REQUIRE(original->Addresses().Size() == 2);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*original, bytes));
    auto read =
        ReadSoundGraphProgram(bytes.View(), Span<const SharedPtr<const SoundPcm>>(), allocator);
    REQUIRE(read);
    const Span<const SoundGraphAddress> addresses = read.Value()->Addresses();
    REQUIRE(addresses.Size() == 2);
    CHECK(addresses[0].name.View() == "Level");
    CHECK(addresses[0].type == SoundPinType::Float);
    CHECK(addresses[1].name.View() == "Hit");
    CHECK(addresses[1].type == SoundPinType::Trigger);
}

// 두 인스턴스가 같은 표로 값·trigger를 주고받는다. 보내기 전은 Default다.
TEST(SoundGraph_TransmitBetweenInstances) {
    SystemAllocator allocator;
    auto transmitter = SharedPtr<FakeTransmitter>::TryMake(allocator);
    REQUIRE(transmitter);
    {
        const SharedPtr<const SoundGraphProgram> sender = SenderGraph(allocator);
        const SharedPtr<const SoundGraphProgram> receiver = ReceiverGraph(allocator);
        const uint32 hit = receiver->FindValueOutput("Hit");
        REQUIRE(hit != NoSoundSlot);

        SoundGraphServices senderServices;
        senderServices.transmitter = transmitter.Value();
        SoundNodeEnvironment senderEnvironment;
        senderEnvironment.services = &senderServices;
        SoundGraphServices receiverServices;
        receiverServices.transmitter = transmitter.Value();
        receiverServices.watches[hit].program = receiver.Get();
        SoundNodeEnvironment receiverEnvironment;
        receiverEnvironment.services = &receiverServices;

        auto receiving = SoundGraphInstance::TryCreate(receiver, receiverEnvironment, allocator);
        auto sending = SoundGraphInstance::TryCreate(sender, senderEnvironment, allocator);
        REQUIRE(receiving);
        REQUIRE(sending);
        CHECK(transmitter.Value()->acquires == 4);

        // 보낸 적이 없으면 Default다.
        receiving.Value()->RenderBlock();
        CHECK(LevelOf(*receiving.Value()) == DefaultValue);
        CHECK(receiverServices.watches[hit].triggers == 0);

        // 보낸 뒤 블록은 마지막 값과 보낸 trigger 수를 본다.
        sending.Value()->RenderBlock();
        receiving.Value()->RenderBlock();
        CHECK(LevelOf(*receiving.Value()) == SentValue);
        CHECK(receiverServices.watches[hit].triggers == static_cast<uint64>(SentTriggers));

        // 더 보내지 않으면 trigger는 늘지 않고 값은 남는다.
        receiving.Value()->RenderBlock();
        CHECK(LevelOf(*receiving.Value()) == SentValue);
        CHECK(receiverServices.watches[hit].triggers == static_cast<uint64>(SentTriggers));
    }

    // 인스턴스 소멸 때 잡은 채널을 모두 놓는다.
    CHECK(transmitter.Value()->releases == 4);
}

// 채널 표가 없으면(서비스 없음) Receive는 Default, Trigger는 없다.
TEST(SoundGraph_TransmitWithoutChannels) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> receiver = ReceiverGraph(allocator);
    auto instance = SoundGraphInstance::TryCreate(receiver, SoundNodeEnvironment{}, allocator);
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    CHECK(LevelOf(*instance.Value()) == DefaultValue);
}

} // namespace sound_graph_transmit_tests_file
