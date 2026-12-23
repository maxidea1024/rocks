#include <AudioAssets/WaveTableBankData.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphParameterValue.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <TestSupport/Test.h>

// AU10f10d1 WaveTable 핀 타입 런타임 시험이다(Docs/Design/AudioSystem 3.57.47절): 타입 표(칸
// 크기·배열 짝·빈 값·16 byte view), 빌더 bank 칸 상한·값 검사, 인스턴스 bank 표(상수·배열 상수·입력
// 기본값을 표로 풂, 표 없음·수 다름 InvalidArgument, Reset 뒤 같은 주소), 형식 9 왕복·손상,
// 파라미터 값 셋, 변수 노드 WaveTable 거부, WaveTable 표 유한값(빌더·SetValue·형식).
namespace sound_graph_wave_table_type_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

// bank 하나(표 수 count)를 만든다.
WaveTableBankRef MakeBank(Allocator& allocator, uint32 count) noexcept {
    auto made = SharedPtr<WaveTableBankData>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    for (uint32 index = 0; index < count; ++index) {
        (void)made.Value()->tables.TryPushBack(audio::WaveTableData(allocator));
    }

    return WaveTableBankRef(Move(made.Value()));
}

SharedPtr<const SoundGeneratorWaveTableBanks>
MakeTable(Allocator& allocator, Span<const WaveTableBankRef> banks) noexcept {
    auto made = SharedPtr<SoundGeneratorWaveTableBanks>::TryMake(allocator);
    if (!made) {
        return {};
    }

    for (const WaveTableBankRef& bank : banks) {
        made.Value()->banks[made.Value()->count++] = bank;
    }

    return SharedPtr<const SoundGeneratorWaveTableBanks>(Move(made.Value()));
}

SoundValue BankSlot(int32 slot) noexcept {
    SoundValue value = SoundValue::Of(SoundPinType::WaveTableBank);
    value.intValue = slot;
    return value;
}

SoundNodeSettings VariableOf(SoundPinType type) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = static_cast<int32>(type);
    return settings;
}

// bank 칸 둘인 그래프다: 값 출력 0 = 상수 bank 칸 1, 1 = bank 배열 상수 [1, 없음, 0], 2 = 그래프
// 입력 "Bank"(기본 칸 0)다(모두 VariableStore로 지난다). 입력 "Table"은 WaveTable(기본 [0.5,
// −0.5])다.
SharedPtr<const SoundGraphProgram> BankGraph(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    const uint32 oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{}).Value();
    const uint32 single =
        builder.AddNode("Sound.VariableStore", VariableOf(SoundPinType::WaveTableBank)).Value();
    const uint32 array =
        builder.AddNode("Sound.VariableStore", VariableOf(SoundPinType::WaveTableBankArray))
            .Value();
    const uint32 passed =
        builder.AddNode("Sound.VariableStore", VariableOf(SoundPinType::WaveTableBank)).Value();
    const bool slots =
        builder.AddWaveTableBankSlot().IsOk() && builder.AddWaveTableBankSlot().IsOk();
    const SoundValue elements[] = {BankSlot(1), BankSlot(NoSoundClip), BankSlot(0)};
    const uint32 arrayIndex =
        builder.AddArray(SoundPinType::WaveTableBankArray, Span<const SoundValue>(elements))
            .Value();
    SoundValue arrayValue = SoundValue::Of(SoundPinType::WaveTableBankArray);
    arrayValue.intValue = static_cast<int32>(arrayIndex);
    const SoundValue samples[] = {SoundValue::Float(0.5f), SoundValue::Float(-0.5f)};
    const uint32 floats =
        builder.AddArray(SoundPinType::FloatArray, Span<const SoundValue>(samples)).Value();
    SoundValue table = SoundValue::Of(SoundPinType::WaveTable);
    table.intValue = static_cast<int32>(floats);
    const uint32 bankInput =
        builder.AddInput("Bank", SoundPinType::WaveTableBank, BankSlot(0)).Value();
    const bool ok =
        slots && builder.AddInput("Table", SoundPinType::WaveTable, table).IsOk() &&
        builder.SetDefault(single, 0, BankSlot(1)).IsOk() &&
        builder.SetDefault(array, 0, arrayValue).IsOk() &&
        builder.ConnectInput(bankInput, passed, 0).IsOk() &&
        builder
            .ConnectValueOutput(
                builder.AddValueOutput("Single", SoundPinType::WaveTableBank).Value(), single, 0)
            .IsOk() &&
        builder
            .ConnectValueOutput(
                builder.AddValueOutput("Array", SoundPinType::WaveTableBankArray).Value(), array, 0)
            .IsOk() &&
        builder
            .ConnectValueOutput(
                builder.AddValueOutput("Input", SoundPinType::WaveTableBank).Value(), passed, 0)
            .IsOk() &&
        builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
        builder.ConnectOutput(0, oscillator, 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    return ok && built ? built.Value() : SharedPtr<const SoundGraphProgram>();
}

const SoundGraphWaveTableBank* BankOutput(const SoundGraphInstance& instance,
                                          uint32 output) noexcept {
    return *static_cast<const SoundGraphWaveTableBank* const*>(instance.ValueOutput(output));
}

// 인스턴스가 bank 표로 상수·배열·입력 기본값을 푸는지 본다.
void CheckBankOutputs(const SharedPtr<const SoundGraphProgram>& program, Allocator& allocator) {
    const WaveTableBankRef first = MakeBank(allocator, 1);
    const WaveTableBankRef second = MakeBank(allocator, 2);
    const WaveTableBankRef banks[] = {first, second};
    auto instance =
        SoundGraphInstance::TryCreate(program, SoundNodeEnvironment{}, allocator, {},
                                      MakeTable(allocator, Span<const WaveTableBankRef>(banks)));
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    CHECK(BankOutput(*instance.Value(), 0) == second.Get());
    const SoundArrayView view =
        *static_cast<const SoundArrayView*>(instance.Value()->ValueOutput(1));
    REQUIRE(view.count == 3);
    const auto* elements = view.Elements<const SoundGraphWaveTableBank*>();
    CHECK(elements[0] == second.Get() && elements[1] == nullptr && elements[2] == first.Get());
    CHECK(BankOutput(*instance.Value(), 2) == first.Get());

    // 게임 쪽 bank 파라미터는 주소를 그대로 쓴다.
    const WaveTableBankRef other = MakeBank(allocator, 3);
    auto parameter = SoundGraphParameterValue::MakeWaveTableBank(allocator, other);
    REQUIRE(parameter);
    REQUIRE(instance.Value()->SetValue(program->FindInput("Bank"), parameter.Value()->Value()));
    instance.Value()->RenderBlock();
    CHECK(BankOutput(*instance.Value(), 2) == other.Get());
}

} // namespace

// 타입 표: 칸 크기, 배열 짝, 빈 값, view 왕복(Pcm16 표지).
TEST(SoundGraphWaveTable_Types) {
    CHECK(SoundSlotBytes(SoundPinType::WaveTable) == 16);
    CHECK(SoundSlotBytes(SoundPinType::WaveTableBank) == sizeof(void*));
    CHECK(SoundSlotBytes(SoundPinType::WaveTableBankArray) == sizeof(SoundArrayView));
    CHECK(IsSoundArrayType(SoundPinType::WaveTableBankArray) &&
          !IsSoundArrayType(SoundPinType::WaveTable));
    CHECK(SoundArrayElementType(SoundPinType::WaveTableBankArray) == SoundPinType::WaveTableBank);
    CHECK(SoundArrayTypeOf(SoundPinType::WaveTableBank) == SoundPinType::WaveTableBankArray);
    CHECK(SoundArrayTypeOf(SoundPinType::WaveTable) == SoundPinType::Audio);
    CHECK(SoundValue::Of(SoundPinType::WaveTable).intValue == NoSoundArray &&
          SoundValue::Of(SoundPinType::WaveTableBank).intValue == NoSoundClip);

    const int16 samples[] = {1, 2, 3};
    audio::WaveTableView view;
    view.data = samples;
    view.count = 3;
    view.bitDepth = audio::WaveTableBitDepth::Pcm16;
    view.finalValue = 0.25f;
    const audio::WaveTableView back = SoundWaveTableView::From(view).View();
    CHECK(back.data == samples && back.count == 3 &&
          back.bitDepth == audio::WaveTableBitDepth::Pcm16 && back.finalValue == 0.25f);
    view.bitDepth = audio::WaveTableBitDepth::Float;
    CHECK(SoundWaveTableView::From(view).View().bitDepth == audio::WaveTableBitDepth::Float);
}

// 빌더: bank 칸 상한 16(TooManyWaveTableBanks), 칸 밖 bank 값·FloatArray 아닌 WaveTable 값 거부.
TEST(SoundGraphWaveTable_BuilderChecks) {
    SystemAllocator allocator;
    SoundGraphBuilder builder(allocator);
    for (uint32 index = 0; index < MaxSoundGraphWaveTableBanks; ++index) {
        REQUIRE(builder.AddWaveTableBankSlot().Value() == index);
    }

    CHECK(builder.AddWaveTableBankSlot().Error() == ErrorCode::CapacityExceeded);
    CHECK(builder.FirstError().code == SoundGraphBuildCode::TooManyWaveTableBanks);

    SoundGraphBuilder small(allocator);
    REQUIRE(small.AddWaveTableBankSlot());
    CHECK(small.AddInput("Outside", SoundPinType::WaveTableBank, BankSlot(1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(small.AddInput("Inside", SoundPinType::WaveTableBank, BankSlot(0)));
    const SoundValue ints[] = {SoundValue::Int(1)};
    const uint32 intArray =
        small.AddArray(SoundPinType::IntArray, Span<const SoundValue>(ints)).Value();
    SoundValue table = SoundValue::Of(SoundPinType::WaveTable);
    table.intValue = static_cast<int32>(intArray);
    CHECK(small.AddInput("IntTable", SoundPinType::WaveTable, table).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        small.AddInput("Empty", SoundPinType::WaveTable, SoundValue::Of(SoundPinType::WaveTable)));
    // 변수 노드는 WaveTable을 받지 않는다(bank는 받는다).
    CHECK(!small.AddNode("Sound.VariableDelayed", VariableOf(SoundPinType::WaveTable)));
    CHECK(small.AddNode("Sound.VariableStore", VariableOf(SoundPinType::WaveTableBank)));
}

// 인스턴스 bank 표: 상수·bank 배열 상수·입력 기본값을 표로 풀고, 표 없음·수 다름은
// InvalidArgument다.
TEST(SoundGraphWaveTable_InstanceBanks) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> program = BankGraph(allocator);
    REQUIRE(program && program->WaveTableBankSlots() == 2);
    CHECK(SoundGraphInstance::TryCreate(program, SoundNodeEnvironment{}, allocator).Error() ==
          ErrorCode::InvalidArgument);
    const WaveTableBankRef one[] = {MakeBank(allocator, 1)};
    CHECK(SoundGraphInstance::TryCreate(program, SoundNodeEnvironment{}, allocator, {},
                                        MakeTable(allocator, Span<const WaveTableBankRef>(one)))
              .Error() == ErrorCode::InvalidArgument);
    CheckBankOutputs(program, allocator);

    // WaveTable 입력은 FloatArray 값만 받는다.
    const uint32 tableInput = program->FindInput("Table");
    const WaveTableBankRef two[] = {MakeBank(allocator, 1), MakeBank(allocator, 1)};
    auto instance =
        SoundGraphInstance::TryCreate(program, SoundNodeEnvironment{}, allocator, {},
                                      MakeTable(allocator, Span<const WaveTableBankRef>(two)));
    REQUIRE(instance);
    const float samples[] = {1.0f, 0.0f};
    auto table = SoundGraphParameterValue::MakeWaveTable(allocator, Span<const float>(samples));
    REQUIRE(table);
    CHECK(instance.Value()->SetValue(tableInput, table.Value()->Value()));
    const SoundValue ints[] = {SoundValue::Int(1)};
    auto intArray = SoundGraphParameterValue::MakeScalarArray(allocator, SoundPinType::IntArray,
                                                              Span<const SoundValue>(ints));
    REQUIRE(intArray);
    SoundValue wrong = SoundValue::Of(SoundPinType::WaveTable);
    wrong.arrayValue = intArray.Value()->Value().arrayValue;
    CHECK(instance.Value()->SetValue(tableInput, wrong).Error() == ErrorCode::InvalidArgument);
}

// 형식 9: bank 칸 수·bank 값·bank 배열 원소·WaveTable 리터럴이 왕복한다. 칸 수 밖 번호·상한 넘는 칸
// 수는 CorruptData다.
TEST(SoundGraphWaveTable_Format) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> program = BankGraph(allocator);
    REQUIRE(program);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*program, bytes));
    CHECK(bytes[4] == SoundGraphProgramFormatVersion && SoundGraphProgramFormatVersion == 9);
    auto read = ReadSoundGraphProgram(bytes.View(), Span<const SoundGraphClip>(), allocator);
    REQUIRE(read);
    CHECK(read.Value()->WaveTableBankSlots() == 2);
    const SoundGraphInput& table = read.Value()->Inputs()[read.Value()->FindInput("Table")];
    REQUIRE(table.defaultValue.arrayValue != nullptr);
    CHECK(table.defaultValue.arrayValue->type == SoundPinType::FloatArray &&
          table.defaultValue.arrayValue->count == 2);
    CheckBankOutputs(read.Value(), allocator);

    // 머리의 bank 칸 수(15번째 개수 뒤 — offset 73)를 바꾼다.
    constexpr usize BankSlotsOffset = 73;
    REQUIRE(bytes[BankSlotsOffset] == 2);
    Array<uint8> fewer(allocator);
    REQUIRE(fewer.TryAppend(bytes.View()));
    fewer[BankSlotsOffset] = 1;
    CHECK(ReadSoundGraphProgram(fewer.View(), Span<const SoundGraphClip>(), allocator).Error() ==
          ErrorCode::CorruptData);
    fewer[BankSlotsOffset] = static_cast<uint8>(MaxSoundGraphWaveTableBanks + 1);
    CHECK(ReadSoundGraphProgram(fewer.View(), Span<const SoundGraphClip>(), allocator).Error() ==
          ErrorCode::CorruptData);
}

// 파라미터 값: WaveTable(유한·256 상한), bank, bank 배열, SameContent.
TEST(SoundGraphWaveTable_ParameterValues) {
    SystemAllocator allocator;
    const float samples[] = {0.25f, -0.25f};
    auto table = SoundGraphParameterValue::MakeWaveTable(allocator, Span<const float>(samples));
    REQUIRE(table);
    CHECK(table.Value()->Value().type == SoundPinType::WaveTable &&
          table.Value()->Value().arrayValue->count == 2);
    auto same = SoundGraphParameterValue::MakeWaveTable(allocator, Span<const float>(samples));
    REQUIRE(same);
    CHECK(table.Value()->SameContent(*same.Value()));
    const float other[] = {0.25f, 0.0f};
    auto changed = SoundGraphParameterValue::MakeWaveTable(allocator, Span<const float>(other));
    REQUIRE(changed);
    CHECK(!table.Value()->SameContent(*changed.Value()));

    float infinite[] = {0.0f, 0.0f};
    infinite[1] = static_cast<float>(platform::PlatformMath::Exp(1000.0));
    CHECK(SoundGraphParameterValue::MakeWaveTable(allocator, Span<const float>(infinite)).Error() ==
          ErrorCode::InvalidArgument);
    Array<float> large(allocator);
    REQUIRE(large.TryResize(MaxSoundGraphArray + 1));
    CHECK(SoundGraphParameterValue::MakeWaveTable(allocator, large.View()).Error() ==
          ErrorCode::CapacityExceeded);

    const WaveTableBankRef bank = MakeBank(allocator, 1);
    auto first = SoundGraphParameterValue::MakeWaveTableBank(allocator, bank);
    auto second = SoundGraphParameterValue::MakeWaveTableBank(allocator, bank);
    auto empty = SoundGraphParameterValue::MakeWaveTableBank(allocator, WaveTableBankRef());
    REQUIRE(first && second && empty);
    CHECK(first.Value()->Value().waveTableBankValue == bank.Get());
    CHECK(first.Value()->SameContent(*second.Value()) &&
          !first.Value()->SameContent(*empty.Value()));

    const WaveTableBankRef banks[] = {bank, WaveTableBankRef()};
    auto array = SoundGraphParameterValue::MakeWaveTableBankArray(
        allocator, Span<const WaveTableBankRef>(banks));
    REQUIRE(array);
    const SoundArrayView view = array.Value()->Value().arrayValue->View();
    REQUIRE(view.count == 2);
    CHECK(view.Elements<const SoundGraphWaveTableBank*>()[0] == bank.Get() &&
          view.Elements<const SoundGraphWaveTableBank*>()[1] == nullptr);
    const SoundValue elements[] = {SoundValue::Of(SoundPinType::WaveTableBank)};
    CHECK(SoundGraphParameterValue::MakeScalarArray(allocator, SoundPinType::WaveTableBankArray,
                                                    Span<const SoundValue>(elements))
              .Error() == ErrorCode::InvalidArgument);
    Array<WaveTableBankRef> tooMany(allocator);
    REQUIRE(tooMany.TryResize(MaxSoundGraphArray + 1));
    CHECK(SoundGraphParameterValue::MakeWaveTableBankArray(allocator, tooMany.View()).Error() ==
          ErrorCode::CapacityExceeded);
}

// Reset은 할당 없이 상수 bank·bank 배열 사본·입력 기본값을 다시 푼다(같은 주소).
TEST(SoundGraphWaveTable_ResetKeepsBanks) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> program = BankGraph(allocator);
    REQUIRE(program);
    const WaveTableBankRef first = MakeBank(allocator, 1);
    const WaveTableBankRef second = MakeBank(allocator, 2);
    const WaveTableBankRef banks[] = {first, second};
    auto instance =
        SoundGraphInstance::TryCreate(program, SoundNodeEnvironment{}, allocator, {},
                                      MakeTable(allocator, Span<const WaveTableBankRef>(banks)));
    REQUIRE(instance);
    instance.Value()->RenderBlock();
    const void* copy = static_cast<const SoundArrayView*>(instance.Value()->ValueOutput(1))->data;
    instance.Value()->Reset();
    instance.Value()->RenderBlock();
    CHECK(BankOutput(*instance.Value(), 0) == second.Get());
    const SoundArrayView view =
        *static_cast<const SoundArrayView*>(instance.Value()->ValueOutput(1));
    REQUIRE(view.count == 3);
    CHECK(static_cast<const void*>(view.data) == copy);
    CHECK(view.Elements<const SoundGraphWaveTableBank*>()[0] == second.Get() &&
          view.Elements<const SoundGraphWaveTableBank*>()[2] == first.Get());
    CHECK(BankOutput(*instance.Value(), 2) == first.Get());
}

// WaveTable 표는 늘 유한하다: 빌더는 유한하지 않은 리터럴을, 인스턴스는 그런 표 값을 받지 않고
// 형식 읽기는 CorruptData다.
TEST(SoundGraphWaveTable_FiniteTables) {
    SystemAllocator allocator;
    const float infinity = static_cast<float>(platform::PlatformMath::Exp(1000.0));
    SoundGraphBuilder builder(allocator);
    const SoundValue samples[] = {SoundValue::Float(0.0f), SoundValue::Float(infinity)};
    const uint32 floats =
        builder.AddArray(SoundPinType::FloatArray, Span<const SoundValue>(samples)).Value();
    SoundValue table = SoundValue::Of(SoundPinType::WaveTable);
    table.intValue = static_cast<int32>(floats);
    CHECK(builder.AddInput("Table", SoundPinType::WaveTable, table).Error() ==
          ErrorCode::InvalidArgument);

    const SharedPtr<const SoundGraphProgram> program = BankGraph(allocator);
    REQUIRE(program);
    const WaveTableBankRef banks[] = {MakeBank(allocator, 1), MakeBank(allocator, 1)};
    auto instance =
        SoundGraphInstance::TryCreate(program, SoundNodeEnvironment{}, allocator, {},
                                      MakeTable(allocator, Span<const WaveTableBankRef>(banks)));
    REQUIRE(instance);
    auto raw = SoundGraphParameterValue::MakeScalarArray(allocator, SoundPinType::FloatArray,
                                                         Span<const SoundValue>(samples));
    REQUIRE(raw);
    SoundValue infinite = SoundValue::Of(SoundPinType::WaveTable);
    infinite.arrayValue = raw.Value()->Value().arrayValue;
    CHECK(instance.Value()->SetValue(program->FindInput("Table"), infinite).Error() ==
          ErrorCode::InvalidArgument);

    // 리터럴 [0.5, −0.5]의 0.5 표본 byte를 +무한으로 바꾼다.
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*program, bytes));
    constexpr uint8 Literal[] = {0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0xbf};
    constexpr uint8 PositiveInfinity[] = {0x00, 0x00, 0x80, 0x7f};
    usize found = bytes.Size();
    for (usize at = 0; at + sizeof(Literal) <= bytes.Size() && found == bytes.Size(); ++at) {
        bool same = true;
        for (usize index = 0; index < sizeof(Literal); ++index) {
            same = same && bytes[at + index] == Literal[index];
        }

        found = same ? at : found;
    }

    REQUIRE(found < bytes.Size());
    for (usize index = 0; index < sizeof(PositiveInfinity); ++index) {
        bytes[found + index] = PositiveInfinity[index];
    }

    CHECK(ReadSoundGraphProgram(bytes.View(), Span<const SoundGraphClip>(), allocator).Error() ==
          ErrorCode::CorruptData);
}

} // namespace sound_graph_wave_table_type_tests_file
