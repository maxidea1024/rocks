#include <Base/Compiler.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Move.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeInstanceDataRow.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeRendererParameterReader.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "PlumeParticleTestRows.h"

// PU7c 렌더러 매개변수 리더 시험이다(Docs/Design/Plume/10-Renderers/10.16-Pu7cLightGather.ko.md
// 10.16.2·10.16.7절): 속성 정책(근원 둘·이름 없음·타입 다름·position + vec3·엔진 이름 → Default,
// half·int·bool·position·color 성분, User 번호·LayoutVersion, 버퍼 없음·행 밖 → Zero, 여러 행),
// enabled 정책(bool 근원·bool 아님·엔진 값·이름 없음 → Zero), 할당 실패, 인스턴스 행 접근자.
namespace plume_renderer_parameter_reader_tests_file {

using namespace rocks;
using plume_particle_rows_test::ParticleRows;

namespace {

constexpr int32 ThreeRows = 3;
constexpr float Tints[ThreeRows][PlumeRendererParameterMaxFloats] = {
    {0.25f, 0.5f, 0.75f, 1.0f}, {1.0f, 0.0f, 0.5f, 0.25f}, {0.125f, 0.375f, 0.625f, 0.875f}};
constexpr float FireRadius[] = {40.0f, 80.0f, 120.0f};
constexpr float HalfValues[] = {0.5f, 2.0f, -1.5f};
constexpr float PositionX[] = {1.0f, 4.0f, 7.0f};
constexpr float PositionY[] = {2.0f, 5.0f, 8.0f};
constexpr float PositionZ[] = {3.0f, 6.0f, 9.0f};
constexpr int32 Counts[] = {7, -3, 0};
// bool 행: −1(참)·0(거짓)·2(0이 아니라 참 — UE FNiagaraBool::GetValue).
constexpr int32 Flags[] = {-1, 0, 2};
constexpr int32 PendingOffset = 20;
constexpr float UserSpin = 2.5f;
constexpr int32 MissingRow = 5;

// 인스턴스 데이터셋: System 값과 이미터 값 세 행이다.
void MakeInstances(ParticleRows& rows) noexcept {
    rows.Add("System.Tint", PlumeTypes::Color);
    rows.Add("Fire.Radius", PlumeTypes::Float);
    rows.Add("System.Pos", PlumeTypes::Vec3);
    rows.Add("System.Count", PlumeTypes::Int);
    rows.Add("System.On", PlumeTypes::Bool);
    rows.Add("System.Small", PlumeTypes::Half);
    rows.Add("System.Wrong", PlumeTypes::Float);
    rows.Begin(ThreeRows);
    for (uint32 component = 0; component < PlumeRendererParameterMaxFloats; ++component) {
        const float values[] = {Tints[0][component], Tints[1][component], Tints[2][component]};
        rows.Floats("System.Tint", component, values);
    }

    rows.Floats("Fire.Radius", 0, FireRadius);
    rows.Floats("System.Pos", 0, PositionX);
    rows.Floats("System.Pos", 1, PositionY);
    rows.Floats("System.Pos", 2, PositionZ);
    rows.Ints("System.Count", 0, Counts);
    rows.Ints("System.On", 0, Flags);
    rows.Halves("System.Small", 0, HalfValues);
    rows.Finish();
}

void Bind(Array<PlumeRendererParameterBinding>& out, uint32 slot, StringView name,
          PlumeTypeId type) noexcept {
    PlumeRendererParameterBinding binding(out.GetAllocator());
    binding.slot = slot;
    plume_hand_test::Need(static_cast<bool>(binding.name.TryAssign(name)), "binding name");
    binding.type = type;
    plume_hand_test::Need(static_cast<bool>(out.TryPushBack(Move(binding))), "binding");
}

PlumeSimUserParameter User(StringView name, PlumeTypeId type) noexcept {
    PlumeSimUserParameter user;
    user.name = name;
    user.type = type;
    return user;
}

} // namespace

// 속성 정책: 인스턴스 속성(System·이미터)·User가 근원이고, 이름 없음·타입 다름·엔진 이름은
// Default다. position binding은 vec3 System 속성을 받는다. 세 행은 서로 다른 값이다(bool −1·0·2는
// 값 그대로 — 부르는 쪽이 0이 아니면 참으로 읽는다).
TEST(Plume_RendererParameterReaderAttribute) {
    ParticleRows rows;
    MakeInstances(rows);
    REQUIRE(rows.ready);

    Array<PlumeRendererParameterBinding> bindings(plume_hand_test::TestAllocator());
    Bind(bindings, 0, "System.Tint", PlumeTypes::Color);
    Bind(bindings, 1, "Fire.Radius", PlumeTypes::Float);
    Bind(bindings, 2, "System.Missing", PlumeTypes::Float);
    Bind(bindings, 3, "System.Wrong", PlumeTypes::Int);
    Bind(bindings, 4, "System.Pos", PlumeTypes::Position);
    Bind(bindings, 5, "Engine.Owner.Position", PlumeTypes::Position);
    Bind(bindings, 6, "User.Spin", PlumeTypes::Float);
    Bind(bindings, 7, "User.Other", PlumeTypes::Float);
    Bind(bindings, 8, "System.Small", PlumeTypes::Half);
    Bind(bindings, 9, "System.Count", PlumeTypes::Int);
    Bind(bindings, 10, "System.On", PlumeTypes::Bool);
    Bind(bindings, 11, "System.Count", PlumeTypeId());
    const PlumeSimUserParameter users[] = {User("User.Spin", PlumeTypes::Float),
                                           User("User.Other", PlumeTypes::Int)};

    PlumeRendererParameterReader reader(plume_hand_test::TestAllocator());
    REQUIRE(
        reader.Build(bindings.View(), PlumeRendererParameterPolicy::Attribute, rows.layout, users));
    REQUIRE(reader.Count() == bindings.Size());
    using Kind = PlumeRendererParameterSourceKind;
    const Kind expected[] = {Kind::InstanceAttribute,
                             Kind::InstanceAttribute,
                             Kind::Default,
                             Kind::Default,
                             Kind::InstanceAttribute,
                             Kind::Default,
                             Kind::User,
                             Kind::Default,
                             Kind::InstanceAttribute,
                             Kind::InstanceAttribute,
                             Kind::InstanceAttribute,
                             Kind::Default};
    for (usize index = 0; index < reader.Count(); ++index) {
        CHECK(reader.Reads()[index].kind == expected[index]);
        CHECK(reader.Reads()[index].slot == bindings[index].slot);
    }

    CHECK(reader.Reads()[4].type == PlumeTypes::Vec3);
    CHECK(reader.Reads()[0].variable.name.IsEmpty());
    CHECK(reader.Reads()[6].userName.View() == "User.Spin");

    PlumeParameterStore store;
    REQUIRE(store.AddParameter("User.Spin", PlumeTypes::Float));
    REQUIRE(store.SetFloat("User.Spin", UserSpin));
    Array<int32> indices(plume_hand_test::TestAllocator());
    REQUIRE(indices.TryResize(reader.Count()));
    reader.ResolveUsers(store, indices.View());
    CHECK(indices[6] == 0);
    CHECK(indices[0] == -1 && indices[7] == -1);

    Array<PlumeRendererParameterValue> values(plume_hand_test::TestAllocator());
    REQUIRE(values.TryResize(reader.Count()));
    for (int32 row = 0; row < ThreeRows; ++row) {
        const usize at = static_cast<usize>(row);
        reader.Read(rows.Buffer(), row, nullptr, &store, indices.View(), values.View());
        const float* tint = Tints[at];
        CHECK(values[0].state == PlumeRendererParameterState::Value);
        for (uint32 component = 0; component < PlumeRendererParameterMaxFloats; ++component) {
            CHECK(values[0].floats[component] == tint[component]);
        }

        CHECK(values[1].floats[0] == FireRadius[at]);
        CHECK(values[2].state == PlumeRendererParameterState::Default);
        CHECK(values[3].state == PlumeRendererParameterState::Default);
        CHECK(values[4].floats[0] == PositionX[at] && values[4].floats[1] == PositionY[at] &&
              values[4].floats[2] == PositionZ[at] && values[4].floats[3] == 0.0f);
        CHECK(values[5].state == PlumeRendererParameterState::Default);
        CHECK(values[6].state == PlumeRendererParameterState::Value);
        CHECK(values[6].floats[0] == UserSpin);
        CHECK(values[7].state == PlumeRendererParameterState::Default);
        CHECK(values[8].floats[0] == HalfValues[at]);
        CHECK(values[9].integer == Counts[at]);
        CHECK(values[10].integer == Flags[at]);
        CHECK(values[11].state == PlumeRendererParameterState::Default);
    }

    // 버퍼 없음·행 밖이면 인스턴스 속성은 Zero다(User·Default는 그대로).
    reader.Read(nullptr, 0, nullptr, &store, indices.View(), values.View());
    CHECK(values[0].state == PlumeRendererParameterState::Zero && values[0].floats[0] == 0.0f);
    CHECK(values[6].state == PlumeRendererParameterState::Value);
    CHECK(values[2].state == PlumeRendererParameterState::Default);
    reader.Read(rows.Buffer(), MissingRow, nullptr, &store, indices.View(), values.View());
    CHECK(values[1].state == PlumeRendererParameterState::Zero);
    reader.Read(rows.Buffer(), -1, nullptr, &store, indices.View(), values.View());
    CHECK(values[1].state == PlumeRendererParameterState::Zero);

    // 저장소 없음·번호 −1이면 User는 Zero다.
    reader.Read(rows.Buffer(), 0, nullptr, nullptr, indices.View(), values.View());
    CHECK(values[6].state == PlumeRendererParameterState::Zero);
}

// User 저장소 번호: 저장소에 없으면 −1 → Zero, 매개변수를 더해 LayoutVersion이 바뀐 뒤 다시 풀면
// 값이다. 타입이 다른 저장소 원소는 −1이다.
TEST(Plume_RendererParameterReaderUserIndices) {
    PlumeDataSetLayout instances;
    Array<PlumeRendererParameterBinding> bindings(plume_hand_test::TestAllocator());
    Bind(bindings, 0, "User.Spin", PlumeTypes::Float);
    Bind(bindings, 1, "User.Tint", PlumeTypes::Color);
    const PlumeSimUserParameter users[] = {User("User.Spin", PlumeTypes::Float),
                                           User("User.Tint", PlumeTypes::Color)};
    PlumeRendererParameterReader reader(plume_hand_test::TestAllocator());
    REQUIRE(
        reader.Build(bindings.View(), PlumeRendererParameterPolicy::Attribute, instances, users));

    PlumeParameterStore store;
    REQUIRE(store.AddParameter("User.Tint", PlumeTypes::Vec4));
    Array<int32> indices(plume_hand_test::TestAllocator());
    REQUIRE(indices.TryResize(reader.Count()));
    reader.ResolveUsers(store, indices.View());
    CHECK(indices[0] == -1 && indices[1] == -1);
    Array<PlumeRendererParameterValue> values(plume_hand_test::TestAllocator());
    REQUIRE(values.TryResize(reader.Count()));
    reader.Read(nullptr, -1, nullptr, &store, indices.View(), values.View());
    CHECK(values[0].state == PlumeRendererParameterState::Zero);
    CHECK(values[1].state == PlumeRendererParameterState::Zero);

    const uint32 version = store.LayoutVersion();
    REQUIRE(store.AddParameter("User.Spin", PlumeTypes::Float));
    REQUIRE(store.SetFloat("User.Spin", UserSpin));
    CHECK(store.LayoutVersion() != version);
    reader.ResolveUsers(store, indices.View());
    CHECK(indices[0] == 1);
    reader.Read(nullptr, -1, nullptr, &store, indices.View(), values.View());
    CHECK(values[0].state == PlumeRendererParameterState::Value);
    CHECK(values[0].floats[0] == UserSpin);
}

// enabled 정책: 이름이 같은 bool 근원(인스턴스 속성·User·엔진 값)만 값이고, bool이 아니거나 이름이
// 없으면 Zero다. 엔진 값은 시스템 문맥(이미터 −1)으로 읽고 frame이 없으면 Zero다.
TEST(Plume_RendererParameterReaderEnabled) {
    ParticleRows rows;
    MakeInstances(rows);
    REQUIRE(rows.ready);

    Array<PlumeRendererParameterBinding> bindings(plume_hand_test::TestAllocator());
    Bind(bindings, 0, "System.On", PlumeTypes::Bool);
    Bind(bindings, 0, "System.Count", PlumeTypes::Bool);
    Bind(bindings, 0, "User.Show", PlumeTypes::Bool);
    Bind(bindings, 0, "User.Level", PlumeTypes::Bool);
    Bind(bindings, 0, "Engine.System.ExecutionState", PlumeTypes::Bool);
    Bind(bindings, 0, "Emitter.LocalSpace", PlumeTypes::Bool);
    Bind(bindings, 0, "System.Missing", PlumeTypes::Bool);
    Bind(bindings, 0, "Engine.Owner.Position", PlumeTypes::Bool);
    const PlumeSimUserParameter users[] = {User("User.Show", PlumeTypes::Bool),
                                           User("User.Level", PlumeTypes::Int)};

    PlumeRendererParameterReader reader(plume_hand_test::TestAllocator());
    REQUIRE(
        reader.Build(bindings.View(), PlumeRendererParameterPolicy::Enabled, rows.layout, users));
    using Kind = PlumeRendererParameterSourceKind;
    const Kind expected[] = {Kind::InstanceAttribute,
                             Kind::Zero,
                             Kind::User,
                             Kind::Zero,
                             Kind::Zero,
                             Kind::Engine,
                             Kind::Zero,
                             Kind::Zero};
    REQUIRE(reader.Count() == sizeof(expected) / sizeof(expected[0]));
    for (usize index = 0; index < reader.Count(); ++index) {
        CHECK(reader.Reads()[index].kind == expected[index]);
    }

    PlumeParameterStore store;
    REQUIRE(store.AddParameter("User.Show", PlumeTypes::Bool));
    REQUIRE(store.SetBool("User.Show", true));
    Array<int32> indices(plume_hand_test::TestAllocator());
    REQUIRE(indices.TryResize(reader.Count()));
    reader.ResolveUsers(store, indices.View());
    Array<PlumeRendererParameterValue> values(plume_hand_test::TestAllocator());
    REQUIRE(values.TryResize(reader.Count()));
    PlumeEngineFrame frame;
    reader.Read(rows.Buffer(), 0, &frame, &store, indices.View(), values.View());
    CHECK(values[0].state == PlumeRendererParameterState::Value && values[0].integer != 0);
    CHECK(values[1].state == PlumeRendererParameterState::Zero);
    CHECK(values[2].state == PlumeRendererParameterState::Value && values[2].integer != 0);
    CHECK(values[3].state == PlumeRendererParameterState::Zero);
    CHECK(values[4].state == PlumeRendererParameterState::Zero);
    // 이미터 값은 시스템 문맥(이미터 −1)에서 0이다.
    CHECK(values[5].state == PlumeRendererParameterState::Value && values[5].integer == 0);
    CHECK(values[6].state == PlumeRendererParameterState::Zero);
    reader.Read(rows.Buffer(), 1, nullptr, &store, indices.View(), values.View());
    CHECK(values[0].state == PlumeRendererParameterState::Value && values[0].integer == 0);
    CHECK(values[5].state == PlumeRendererParameterState::Zero);
}

// 할당 실패면 OutOfMemory이고 원소가 0개다. 다시 Build하면 앞 결과를 지운다.
TEST(Plume_RendererParameterReaderOutOfMemory) {
    PlumeDataSetLayout instances;
    Array<PlumeRendererParameterBinding> bindings(plume_hand_test::TestAllocator());
    Bind(bindings, 0, "User.Spin", PlumeTypes::Float);
    Bind(bindings, 1, "User.Tint", PlumeTypes::Color);
    const PlumeSimUserParameter users[] = {User("User.Spin", PlumeTypes::Float),
                                           User("User.Tint", PlumeTypes::Color)};
    for (int32 attempt = 1; attempt <= 3; ++attempt) {
        test::NFailAllocator failing(plume_hand_test::TestAllocator());
        PlumeRendererParameterReader reader(failing);
        failing.FailOnAttempt(static_cast<uint64>(attempt));
        auto built = reader.Build(bindings.View(), PlumeRendererParameterPolicy::Attribute,
                                  instances, users);
        failing.DisableFailure();
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::OutOfMemory);
        CHECK(reader.Count() == 0);
        REQUIRE(reader.Build(bindings.View(), PlumeRendererParameterPolicy::Attribute, instances,
                             users));
        CHECK(reader.Count() == 2);
        REQUIRE(reader.Build(Span<const PlumeRendererParameterBinding>(),
                             PlumeRendererParameterPolicy::Attribute, instances, users));
        CHECK(reader.Count() == 0);
    }
}

// 인스턴스 행: PendingSpawn은 없음, Running은 InstanceData 현재 버퍼와 행, Paused는 PausedData
// 현재 버퍼와 그 행이다.
TEST(Plume_InstanceDataRow) {
    using namespace plume_hand_test;
    PlumeCompiledSystemData data;
    MakeSystem(data);
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* first = Add(*batch, stream, 0);
    PlumeSystemInstance* second = Add(*batch, stream, OffsetStep);
    CHECK(first->InstanceDataRow().buffer == nullptr && first->InstanceDataRow().row == -1);

    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    PlumeInstanceDataRow at = second->InstanceDataRow();
    CHECK(at.buffer == batch->InstanceData().CurrentData() && at.row == 1);

    REQUIRE(static_cast<bool>(first->SetPaused(true)));
    at = first->InstanceDataRow();
    CHECK(at.buffer == batch->PausedData().CurrentData() && at.row == 0);
    at = second->InstanceDataRow();
    CHECK(at.buffer == batch->InstanceData().CurrentData() && at.row == 0);

    // PendingSpawnPaused도 없음이다.
    PlumeSystemInstance* waiting = Add(*batch, stream, PendingOffset);
    REQUIRE(static_cast<bool>(waiting->SetPaused(true)));
    CHECK(waiting->InstanceDataRow().buffer == nullptr && waiting->InstanceDataRow().row == -1);
}

} // namespace plume_renderer_parameter_reader_tests_file
