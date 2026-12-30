#include <Base/InitializerList.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Plume/ParticleAllocation.h>
#include <Plume/ParticleAllocationEstimate.h>
#include <Plume/ParticleBindingInput.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeDataSetLayout.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/Test.h>

// PU2 입자 데이터셋 시험이다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.6·5.8.3·5.8.4절):
// layout 열 배치, stride, 크기 정책, 버퍼 순환, 영속 ID 성장 순서, PlumeVm 프로그램을 셋 바인딩으로
// 여러 프레임 돌린 생성·죽음·ID 재사용, 할당 모드 표와 추정.
namespace particle_set_tests_file {

using namespace rocks;

namespace {

constexpr int32 SpawnPerFrame = 2;
constexpr float Lifetime = 3.0f;
// CarryIds 시험: 처음 만드는 입자 수, 처리하지 않는 앞 행 수, Particles.ID 열(int32 성분 0)이다.
constexpr int32 CarrySpawn = 4;
constexpr int32 CarryUntouched = 2;
constexpr uint32 CarryIdColumn = 0;
constexpr int32 CarryBrokenId = -1;
// 생성 수 시험(09.16.3절): 주 패스 행·생성 행, 처리기 패스가 남기는 행이다.
constexpr int32 SpawnedRows = 3;
constexpr int32 SpawnedNew = 2;
constexpr int32 SpawnedKept = 1;
// ID 보존 시험: 첫 프레임에 만드는 입자 수다.
constexpr int32 KeepIdSpawn = 3;

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

void Need(bool condition, const char* message) noexcept {
    if (!condition) {
        platform::Fatal(message);
    }
}

PlumeVmProgram Load(const PlumeVmProgramBuilder& builder) noexcept {
    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(builder.Finish(bytes)), "Plume test program was not assembled");
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    Need(static_cast<bool>(PlumeVmProgram::Load(bytes.View(), program, rejection)),
         "Plume test program was rejected");
    return program;
}

// 갱신: 나이 + 1, 나이 < Lifetime인 행만 남기고 ID를 갱신한다.
PlumeVmProgram BuildUpdateProgram() noexcept {
    PlumeVmProgramBuilder builder;
    const uint16 particles = builder.AddDataSet({{1, 2, 0}, {1, 2, 0}});
    const uint16 age = builder.AddRegister();
    const uint16 index = builder.AddRegister();
    const uint16 tag = builder.AddRegister();
    const uint16 keep = builder.AddRegister();
    builder.Emit(PlumeVmOp::InputDataFloat, {particles, 0, age});
    builder.Emit(PlumeVmOp::InputDataInt32, {particles, 0, index});
    builder.Emit(PlumeVmOp::InputDataInt32, {particles, 1, tag});
    builder.Emit(PlumeVmOp::Add, {age, builder.LiteralFloat(1.0f), age});
    builder.Emit(PlumeVmOp::CmpLt, {age, builder.LiteralFloat(Lifetime), keep});
    builder.Emit(PlumeVmOp::AcquireIndex, {particles, keep});
    builder.Emit(PlumeVmOp::OutputDataFloat, {particles, 0, age});
    builder.Emit(PlumeVmOp::OutputDataInt32, {particles, 0, index});
    builder.Emit(PlumeVmOp::OutputDataInt32, {particles, 1, tag});
    builder.Emit(PlumeVmOp::UpdateId, {particles, index});
    builder.Emit(PlumeVmOp::Done, {});
    return Load(builder);
}

// 생성: ID를 얻고 나이 0으로 모든 행을 남긴다.
PlumeVmProgram BuildSpawnProgram() noexcept {
    PlumeVmProgramBuilder builder;
    const uint16 particles = builder.AddDataSet({{0, 0, 0}, {1, 2, 0}});
    const uint16 index = builder.AddRegister();
    const uint16 tag = builder.AddRegister();
    const uint16 zero = builder.AddRegister();
    builder.Emit(PlumeVmOp::AcquireId, {particles, index, tag});
    builder.Emit(PlumeVmOp::AcquireIndex, {particles, builder.LiteralInt(-1)});
    builder.Emit(PlumeVmOp::Add, {builder.LiteralFloat(0.0f), builder.LiteralFloat(0.0f), zero});
    builder.Emit(PlumeVmOp::OutputDataFloat, {particles, 0, zero});
    builder.Emit(PlumeVmOp::OutputDataInt32, {particles, 0, index});
    builder.Emit(PlumeVmOp::OutputDataInt32, {particles, 1, tag});
    builder.Emit(PlumeVmOp::UpdateId, {particles, index});
    builder.Emit(PlumeVmOp::Done, {});
    return Load(builder);
}

Result<PlumeVmExecutionReport> Run(const PlumeVmProgram& program, PlumeVmDataSetBinding binding,
                                   int32 rows) noexcept {
    PlumeVmExecuteArgs args;
    args.rowCount = rows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.options.chunkRows = 8;
    return ExecutePlumeVm(program, args);
}

void BuildAgeIdLayout(PlumeDataSetLayout& layout) noexcept {
    Need(static_cast<bool>(layout.AddVariable("Particles.Age", PlumeTypes::Float)), "age variable");
    Need(static_cast<bool>(layout.AddVariable("Particles.ID", PlumeTypes::Id)), "id variable");
    layout.SetRequiresPersistentIds(true);
}

bool Aligned(const void* pointer) noexcept {
    return reinterpret_cast<uptr>(pointer) % 32 == 0;
}

} // namespace

TEST(Plume_DataSetLayoutColumns) {
    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Position", PlumeTypes::Position)));
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.ID", PlumeTypes::Id)));
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Size", PlumeTypes::HalfVec2)));
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Color", PlumeTypes::Color)));
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Alive", PlumeTypes::Bool)));
    CHECK(layout.AddVariable("particles.color", PlumeTypes::Vec4).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(layout.AddVariable("Particles.Scale", PlumeTypes::Double).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(layout.AddVariable("Particles.Mesh", PlumeTypes::StaticMesh).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(layout.AddVariable("", PlumeTypes::Float).Error() == ErrorCode::InvalidArgument);
    CHECK(layout.VariableCount() == 5);
    CHECK(layout.FloatComponentCount() == 7);
    CHECK(layout.Int32ComponentCount() == 3);
    CHECK(layout.HalfComponentCount() == 2);
    const PlumeDataSetVariable color = layout.Variable(3);
    CHECK(color.name == StringView("Particles.Color"));
    CHECK(color.floatStart == 3);
    CHECK(color.floatCount == 4);
    CHECK(color.int32Start == 2);
    CHECK(color.halfStart == 2);
    const PlumeDataSetVariable alive = layout.Variable(4);
    CHECK(alive.int32Start == 2);
    CHECK(alive.int32Count == 1);
    CHECK(layout.Variable(2).halfStart == 0);
    CHECK(layout.FindVariable("PARTICLES.ID").Value() == 1);
    CHECK(layout.FindVariable("Particles.Velocity").Error() == ErrorCode::NotFound);
    CHECK(!layout.RequiresPersistentIds());
    CHECK(layout.SimTarget() == PlumeSimTarget::Cpu);
}

TEST(Plume_ParticleBufferStrides) {
    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Velocity", PlumeTypes::Vec3)));
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Seed", PlumeTypes::Int)));
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Size", PlumeTypes::HalfVec2)));
    const struct {
        int32 rows;
        uint32 wordStride;
        uint32 halfStride;
    } table[] = {{0, 0, 0},   {1, 32, 32},  {7, 32, 32},  {8, 32, 32},
                 {9, 64, 32}, {16, 64, 32}, {17, 96, 64}, {1000, 4000, 2016}};
    for (const auto& row : table) {
        ParticleSet set;
        REQUIRE(static_cast<bool>(set.Init(layout)));
        auto destination = set.BeginSimulate();
        REQUIRE(static_cast<bool>(destination));
        REQUIRE(static_cast<bool>(set.Allocate(row.rows)));
        ParticleBuffer& buffer = *destination.Value();
        CHECK(buffer.AllocatedCount() == row.rows);
        CHECK(buffer.FloatStride() == row.wordStride);
        CHECK(buffer.Int32Stride() == row.wordStride);
        CHECK(buffer.HalfStride() == row.halfStride);
        CHECK(buffer.AllocatedBytes() == 3 * row.wordStride + row.wordStride + 2 * row.halfStride);
        REQUIRE(buffer.FloatColumns().Size() == 3);
        REQUIRE(buffer.HalfColumns().Size() == 2);
        if (row.rows > 0) {
            CHECK(Aligned(buffer.FloatComponent(0)));
            CHECK(Aligned(buffer.Int32Component(0)));
            CHECK(Aligned(buffer.HalfComponent(1)));
            CHECK(buffer.FloatColumns()[2] == buffer.FloatComponent(2));
            CHECK(reinterpret_cast<uptr>(buffer.FloatComponent(1)) -
                      reinterpret_cast<uptr>(buffer.FloatComponent(0)) ==
                  row.wordStride);
        }

        set.EndSimulate();
    }
}

TEST(Plume_ParticleBufferGrowAndShrinkPolicy) {
    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Age", PlumeTypes::Float)));
    ParticleSet set;
    REQUIRE(static_cast<bool>(set.Init(layout)));
    // 현재로 바꾸지 않으면 다음 BeginSimulate가 같은 버퍼를 잡는다.
    const auto allocate = [&](int32 count) noexcept -> ParticleBuffer* {
        auto destination = set.BeginSimulate();
        if (!destination || !set.Allocate(count)) {
            return nullptr;
        }

        set.EndSimulate(false);
        return destination.Value();
    };

    ParticleBuffer* buffer = allocate(1000);
    REQUIRE(buffer != nullptr);
    CHECK(buffer->AllocatedBytes() == 4000);
    // 줄어든 요청: 3배 규칙에 걸리지 않으면 다시 잡지 않고 큰 stride를 그대로 둔다.
    CHECK(allocate(900) == buffer);
    CHECK(buffer->AllocatedCount() == 1000);
    CHECK(buffer->FloatStride() == 4000);
    CHECK(buffer->AllocatedBytes() == 4000);
    CHECK(allocate(1100) == buffer);
    CHECK(buffer->AllocatedCount() == 1100);
    CHECK(buffer->AllocatedBytes() == 4416);
    // 잡은 크기가 요청(최소 512 byte)의 3배를 넘으면 줄인다.
    CHECK(allocate(400) == buffer);
    CHECK(buffer->AllocatedCount() == 1100);
    CHECK(allocate(100) == buffer);
    CHECK(buffer->AllocatedCount() == 100);
    CHECK(buffer->AllocatedBytes() == 416);
    CHECK(allocate(0) == buffer);
    CHECK(buffer->AllocatedBytes() == 0);
    CHECK(buffer->AllocatedCount() == 0);
}

TEST(Plume_ParticleSetMaintainExisting) {
    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Age", PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Seed", PlumeTypes::Int)));
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Size", PlumeTypes::Half)));
    ParticleSet set;
    REQUIRE(static_cast<bool>(set.Init(layout)));
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    REQUIRE(static_cast<bool>(set.Allocate(4)));
    ParticleBuffer* first = set.DestinationData();
    for (int32 row = 0; row < 4; ++row) {
        first->FloatComponent(0)[row] = static_cast<float>(row) + 0.5f;
        first->Int32Component(0)[row] = row * 10;
        first->HalfComponent(0)[row] = static_cast<uint16>(row + 100);
    }

    set.SetDestinationCount(4);
    set.EndSimulate();
    CHECK(set.CurrentData() == first);
    REQUIRE(static_cast<bool>(set.BeginSimulate(false)));
    REQUIRE(static_cast<bool>(set.Allocate(40, true)));
    ParticleBuffer* second = set.DestinationData();
    CHECK(second != first);
    CHECK(second->InstanceCount() == 4);
    for (int32 row = 0; row < 4; ++row) {
        CHECK(second->FloatComponent(0)[row] == static_cast<float>(row) + 0.5f);
        CHECK(second->Int32Component(0)[row] == row * 10);
        CHECK(second->HalfComponent(0)[row] == static_cast<uint16>(row + 100));
    }

    set.EndSimulate();
    // 줄이면서 보존하면 앞 행만 남는다.
    REQUIRE(static_cast<bool>(set.BeginSimulate(false)));
    REQUIRE(static_cast<bool>(set.Allocate(2, true)));
    CHECK(set.DestinationData()->InstanceCount() == 2);
    CHECK(set.DestinationData()->Int32Component(0)[1] == 10);
    set.EndSimulate();
}

// 현재 버퍼를 쓸 수 있게 하기: 읽기 참조가 없으면 같은 버퍼, 있으면 행을 모두 복사한 새 버퍼가
// 현재가 되고 읽는 쪽 버퍼는 그대로다(Init 뒤 빈 현재 버퍼도 같은 규칙). Init 전·쓰는 중은
// WrongContext다.
TEST(Plume_ParticleSetMakeCurrentWritable) {
    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Age", PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Seed", PlumeTypes::Int)));
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Size", PlumeTypes::Half)));
    ParticleSet set;
    CHECK(set.MakeCurrentWritable().Error() == ErrorCode::WrongContext);
    REQUIRE(static_cast<bool>(set.Init(layout)));
    ParticleBuffer* empty = set.CurrentData(); // Init이 빈 현재 버퍼를 둔다
    REQUIRE(empty != nullptr);
    CHECK(empty->InstanceCount() == 0);
    REQUIRE(static_cast<bool>(set.MakeCurrentWritable())); // 읽는 쪽 없음 — 그대로
    CHECK(set.CurrentData() == empty);
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    CHECK(set.MakeCurrentWritable().Error() == ErrorCode::WrongContext);
    REQUIRE(static_cast<bool>(set.Allocate(3)));
    ParticleBuffer* first = set.DestinationData();
    for (int32 row = 0; row < 3; ++row) {
        first->FloatComponent(0)[row] = static_cast<float>(row) + 0.25f;
        first->Int32Component(0)[row] = row * 7;
        first->HalfComponent(0)[row] = static_cast<uint16>(row + 200);
    }

    set.SetDestinationCount(3);
    set.EndSimulate();
    REQUIRE(static_cast<bool>(set.MakeCurrentWritable()));
    CHECK(set.CurrentData() == first);
    first->AddReadRef();
    REQUIRE(static_cast<bool>(set.MakeCurrentWritable()));
    ParticleBuffer* second = set.CurrentData();
    CHECK(second != first);
    CHECK(second->InstanceCount() == 3);
    for (int32 row = 0; row < 3; ++row) {
        CHECK(second->FloatComponent(0)[row] == static_cast<float>(row) + 0.25f);
        CHECK(second->Int32Component(0)[row] == row * 7);
        CHECK(second->HalfComponent(0)[row] == static_cast<uint16>(row + 200));
    }

    second->FloatComponent(0)[0] = 9.0f;
    CHECK(first->FloatComponent(0)[0] == 0.25f);
    first->ReleaseReadRef();
}

TEST(Plume_ParticleSetBufferRotationAndContextErrors) {
    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Age", PlumeTypes::Float)));
    ParticleSet set;
    CHECK(set.BeginSimulate().Error() == ErrorCode::WrongContext);
    REQUIRE(static_cast<bool>(set.Init(layout)));
    CHECK(set.BufferCount() == 2);
    REQUIRE(set.CurrentData() != nullptr);
    CHECK(set.CurrentData()->InstanceCount() == 0);
    CHECK(set.Allocate(1).Error() == ErrorCode::WrongContext);
    CHECK(set.DestinationData() == nullptr);

    auto first = set.BeginSimulate();
    REQUIRE(static_cast<bool>(first));
    CHECK(first.Value() != set.CurrentData());
    CHECK(set.BeginSimulate().Error() == ErrorCode::WrongContext);
    CHECK(set.Allocate(-1).Error() == ErrorCode::InvalidArgument);
    CHECK(set.Allocate(PlumeMaxCpuParticlesPerEmitter + 1).Error() == ErrorCode::CapacityExceeded);
    REQUIRE(static_cast<bool>(set.Allocate(PlumeMaxCpuParticlesPerEmitter)));
    REQUIRE(static_cast<bool>(set.Allocate(1)));
    CHECK(set.BeginIdUpdate(1).Error() == ErrorCode::WrongContext); // 영속 ID를 안 쓴다
    set.EndSimulate();
    CHECK(set.CurrentData() == first.Value());

    // 렌더러가 읽는 버퍼는 건너뛰고, 모두 읽히면 새로 만든다.
    ParticleBuffer* held[ParticleSet::MaxBuffers] = {};
    int32 heldCount = 0;
    set.CurrentData()->AddReadRef();
    held[heldCount++] = set.CurrentData();
    while (set.BufferCount() < ParticleSet::MaxBuffers || heldCount < ParticleSet::MaxBuffers) {
        auto next = set.BeginSimulate();
        REQUIRE(static_cast<bool>(next));
        for (int32 index = 0; index < heldCount; ++index) {
            CHECK(next.Value() != held[index]);
        }

        // 표지 값을 써 두어 셋을 다시 만든 뒤에도 읽히는 버퍼가 살아 있는지 본다.
        REQUIRE(static_cast<bool>(set.Allocate(1)));
        next.Value()->FloatComponent(0)[0] = static_cast<float>(heldCount);
        set.SetDestinationCount(1);
        set.EndSimulate();
        next.Value()->AddReadRef();
        held[heldCount++] = next.Value();
    }

    CHECK(set.BufferCount() == ParticleSet::MaxBuffers);
    CHECK(set.BeginSimulate().Error() == ErrorCode::CapacityExceeded);
    held[0]->ReleaseReadRef();
    CHECK(!held[0]->IsBeingRead());
    auto reused = set.BeginSimulate();
    REQUIRE(static_cast<bool>(reused));
    CHECK(reused.Value() == held[0]);
    set.EndSimulate();

    // 셋을 다시 만들어도 읽히는 버퍼는 읽는 쪽이 놓을 때까지 산다.
    REQUIRE(static_cast<bool>(set.Init(layout)));
    CHECK(set.BufferCount() == 2);
    for (int32 index = 1; index < heldCount; ++index) {
        CHECK(held[index]->IsBeingRead());
        CHECK(held[index]->InstanceCount() == 1);
        CHECK(held[index]->FloatComponent(0)[0] == static_cast<float>(index));
        held[index]->ReleaseReadRef();
    }
}

// 행 바꿔 지우기(8.16.6절 — UE RemoveAtSwap): 제자리면 마지막 행이 지운 자리로 오고, 읽기 참조가
// 있는 버퍼는 그대로 두고 새 버퍼에 남은 행을 둔다. 쓰는 중·초기화 전 WrongContext, 범위 밖
// InvalidArgument, 영속 ID layout Unsupported.
TEST(Plume_ParticleSetRemoveRowSwap) {
    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("System.Age", PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(layout.AddVariable("System.Tag", PlumeTypes::Int)));
    REQUIRE(static_cast<bool>(layout.AddVariable("System.Size", PlumeTypes::Half)));
    ParticleSet set;
    CHECK(set.RemoveRowSwap(0).Error() == ErrorCode::WrongContext);
    REQUIRE(static_cast<bool>(set.Init(layout)));
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    REQUIRE(static_cast<bool>(set.Allocate(5)));
    ParticleBuffer* buffer = set.DestinationData();
    for (int32 row = 0; row < 5; ++row) {
        buffer->FloatComponent(0)[row] = static_cast<float>(row) + 0.25f;
        buffer->Int32Component(0)[row] = row * 10;
        buffer->HalfComponent(0)[row] = static_cast<uint16>(row + 200);
    }

    set.SetDestinationCount(5);
    CHECK(set.RemoveRowSwap(0).Error() == ErrorCode::WrongContext);
    set.EndSimulate();
    CHECK(set.RemoveRowSwap(5).Error() == ErrorCode::InvalidArgument);
    CHECK(set.RemoveRowSwap(-1).Error() == ErrorCode::InvalidArgument);

    REQUIRE(static_cast<bool>(set.RemoveRowSwap(1)));
    CHECK(set.CurrentData() == buffer);
    CHECK(buffer->InstanceCount() == 4);
    CHECK(buffer->FloatComponent(0)[1] == 4.25f);
    CHECK(buffer->Int32Component(0)[1] == 40);
    CHECK(buffer->HalfComponent(0)[1] == 204);
    REQUIRE(static_cast<bool>(set.RemoveRowSwap(3)));
    CHECK(buffer->InstanceCount() == 3);
    CHECK(buffer->Int32Component(0)[2] == 20);

    // 읽는 쪽이 있는 버퍼: 행 0을 지우면 새 버퍼에 [행 2, 행 1]이 남는다.
    buffer->AddReadRef();
    REQUIRE(static_cast<bool>(set.RemoveRowSwap(0)));
    const ParticleBuffer* next = set.CurrentData();
    CHECK(next != buffer);
    CHECK(buffer->InstanceCount() == 3);
    CHECK(buffer->Int32Component(0)[0] == 0);
    CHECK(next->InstanceCount() == 2);
    CHECK(next->Int32Component(0)[0] == 20);
    CHECK(next->Int32Component(0)[1] == 40);
    CHECK(next->FloatComponent(0)[0] == 2.25f);
    CHECK(next->HalfComponent(0)[1] == 204);
    buffer->ReleaseReadRef();
    // 읽는 쪽이 있는 버퍼의 마지막 행 지우기도 새 쓰기 버퍼에 남은 행을 복사해 현재로 바꾼다.
    set.CurrentData()->AddReadRef();
    ParticleBuffer* held = set.CurrentData();
    REQUIRE(static_cast<bool>(set.RemoveRowSwap(1)));
    CHECK(set.CurrentData() != held);
    CHECK(set.CurrentData()->InstanceCount() == 1);
    CHECK(set.CurrentData()->Int32Component(0)[0] == 20);
    held->ReleaseReadRef();

    PlumeDataSetLayout idLayout;
    BuildAgeIdLayout(idLayout);
    ParticleSet ids;
    REQUIRE(static_cast<bool>(ids.Init(idLayout)));
    CHECK(ids.RemoveRowSwap(0).Error() == ErrorCode::Unsupported);
}

// 행 붙이기(8.17.7절 — UE TransferInstance): 다른 셋 행을 현재 버퍼 끝에 붙이고 행 번호를 돌려준다.
// 늘 새 쓰기 버퍼에 복사하므로 읽는 쪽 버퍼는 그대로다. 자기 현재 버퍼의 행도 붙는다. 쓰는 중·
// 초기화 전 WrongContext, 다른 layout·범위 밖·자기 현재 아닌 버퍼 InvalidArgument, 영속 ID layout
// Unsupported, 버퍼를 다 쥠 CapacityExceeded(현재 버퍼는 그대로다).
TEST(Plume_ParticleSetAppendRow) {
    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("System.Age", PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(layout.AddVariable("System.Tag", PlumeTypes::Int)));
    REQUIRE(static_cast<bool>(layout.AddVariable("System.Size", PlumeTypes::Half)));
    ParticleSet source;
    REQUIRE(static_cast<bool>(source.Init(layout)));
    REQUIRE(static_cast<bool>(source.BeginSimulate()));
    REQUIRE(static_cast<bool>(source.Allocate(3)));
    ParticleBuffer* rows = source.DestinationData();
    for (int32 row = 0; row < 3; ++row) {
        rows->FloatComponent(0)[row] = static_cast<float>(row) + 0.5f;
        rows->Int32Component(0)[row] = row * 7;
        rows->HalfComponent(0)[row] = static_cast<uint16>(row + 300);
    }

    source.SetDestinationCount(3);
    source.EndSimulate();

    ParticleSet target;
    CHECK(target.AppendRow(*rows, 0).Error() == ErrorCode::WrongContext);
    REQUIRE(static_cast<bool>(target.Init(layout)));
    CHECK(target.AppendRow(*rows, 3).Error() == ErrorCode::InvalidArgument);
    CHECK(target.AppendRow(*rows, -1).Error() == ErrorCode::InvalidArgument);
    auto first = target.AppendRow(*rows, 2);
    REQUIRE(static_cast<bool>(first));
    CHECK(first.Value() == 0);
    auto second = target.AppendRow(*rows, 0);
    REQUIRE(static_cast<bool>(second));
    CHECK(second.Value() == 1);
    const ParticleBuffer* appended = target.CurrentData();
    REQUIRE(appended->InstanceCount() == 2);
    CHECK(appended->FloatComponent(0)[0] == 2.5f);
    CHECK(appended->Int32Component(0)[0] == 14);
    CHECK(appended->HalfComponent(0)[0] == 302);
    CHECK(appended->Int32Component(0)[1] == 0);
    CHECK(rows->InstanceCount() == 3);

    // 읽는 쪽이 있는 버퍼는 그대로 두고 새 버퍼에 [기존 행, 붙인 행]을 둔다.
    ParticleBuffer* held = target.CurrentData();
    held->AddReadRef();
    auto third = target.AppendRow(*held, 0);
    REQUIRE(static_cast<bool>(third));
    CHECK(third.Value() == 2);
    CHECK(target.CurrentData() != held);
    CHECK(held->InstanceCount() == 2);
    CHECK(target.CurrentData()->InstanceCount() == 3);
    CHECK(target.CurrentData()->Int32Component(0)[2] == 14);
    CHECK(target.CurrentData()->Int32Component(0)[1] == 0);
    held->ReleaseReadRef();

    REQUIRE(static_cast<bool>(target.BeginSimulate()));
    CHECK(target.AppendRow(*rows, 0).Error() == ErrorCode::WrongContext);
    target.EndSimulate(false);
    // 이 셋의 현재 아닌 버퍼는 쓰기 버퍼로 다시 쓰일 수 있어 받지 않는다.
    CHECK(target.AppendRow(*held, 0).Error() == ErrorCode::InvalidArgument);

    // 읽는 쪽이 버퍼를 모두 쥐면 CapacityExceeded이고 현재 버퍼·행 수는 그대로다.
    ParticleBuffer* readers[ParticleSet::MaxBuffers] = {};
    int32 readerCount = 0;
    while (readerCount < ParticleSet::MaxBuffers) {
        ParticleBuffer* current = target.CurrentData();
        current->AddReadRef();
        readers[readerCount++] = current;
        if (readerCount < ParticleSet::MaxBuffers) {
            REQUIRE(static_cast<bool>(target.BeginSimulate(false)));
            target.EndSimulate();
        }
    }

    const ParticleBuffer* before = target.CurrentData();
    const int32 beforeRows = before->InstanceCount();
    CHECK(target.AppendRow(*rows, 0).Error() == ErrorCode::CapacityExceeded);
    CHECK(target.CurrentData() == before);
    CHECK(target.CurrentData()->InstanceCount() == beforeRows);
    for (ParticleBuffer* reader : readers) {
        reader->ReleaseReadRef();
    }

    PlumeDataSetLayout other;
    REQUIRE(static_cast<bool>(other.AddVariable("System.Age", PlumeTypes::Float)));
    ParticleSet otherSet;
    REQUIRE(static_cast<bool>(otherSet.Init(other)));
    CHECK(otherSet.AppendRow(*rows, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(otherSet.CurrentData()->InstanceCount() == 0);

    PlumeDataSetLayout idLayout;
    BuildAgeIdLayout(idLayout);
    ParticleSet ids;
    REQUIRE(static_cast<bool>(ids.Init(idLayout)));
    CHECK(ids.AppendRow(*rows, 0).Error() == ErrorCode::Unsupported);
}

// 바인딩 입력(8.16.6절): Current는 현재 버퍼(행 수 = 입자 수), Destination은 쓰기 버퍼(행 수 =
// 할당 수 — 생성 실행이 기존 행 뒤를 읽는다), None은 입력 없음. 두 인자 꼴은 inputOffset 0이다.
TEST(Plume_ParticleSetBindingInputs) {
    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("System.Age", PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(layout.AddVariable("System.Tag", PlumeTypes::Int)));
    ParticleSet set;
    REQUIRE(static_cast<bool>(set.Init(layout)));
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    REQUIRE(static_cast<bool>(set.Allocate(4)));
    set.SetDestinationCount(4);
    set.EndSimulate();
    ParticleBuffer* current = set.CurrentData();
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    REQUIRE(static_cast<bool>(set.Allocate(6, true)));
    ParticleBuffer* destination = set.DestinationData();

    const PlumeVmDataSetBinding spawn = set.MakeVmBinding(4, 4, ParticleBindingInput::Destination);
    CHECK(spawn.inputFloat[0] == destination->FloatComponent(0));
    CHECK(spawn.inputInt32[0] == destination->Int32Component(0));
    CHECK(spawn.inputOffset == 4);
    CHECK(spawn.inputRowCount == destination->AllocatedCount());
    CHECK(spawn.inputRowCount >= 6);
    CHECK(spawn.outputOffset == 4);
    CHECK(spawn.outputFloat[0] == destination->FloatComponent(0));

    const PlumeVmDataSetBinding update = set.MakeVmBinding(2, 1, ParticleBindingInput::Current);
    CHECK(update.inputFloat[0] == current->FloatComponent(0));
    CHECK(update.inputOffset == 2);
    CHECK(update.inputRowCount == 4);
    CHECK(update.outputOffset == 1);

    const PlumeVmDataSetBinding none = set.MakeVmBinding(0, 0, ParticleBindingInput::None);
    CHECK(none.inputFloat.IsEmpty());
    CHECK(none.inputRowCount == 0);

    const PlumeVmDataSetBinding legacy = set.MakeVmBinding(3, true);
    CHECK(legacy.inputFloat[0] == current->FloatComponent(0));
    CHECK(legacy.inputOffset == 0);
    CHECK(legacy.outputOffset == 3);
    CHECK(set.MakeVmBinding(0, false).inputInt32.IsEmpty());
    set.EndSimulate(false);
}

TEST(Plume_ParticleSetBufferOutlivesDestroyedSet) {
    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Age", PlumeTypes::Float)));
    ParticleBuffer* held = nullptr;
    {
        ParticleSet set;
        REQUIRE(static_cast<bool>(set.Init(layout)));
        REQUIRE(static_cast<bool>(set.BeginSimulate()));
        REQUIRE(static_cast<bool>(set.Allocate(3)));
        for (int32 row = 0; row < 3; ++row) {
            set.DestinationData()->FloatComponent(0)[row] = static_cast<float>(row) * 2.0f;
        }

        set.SetDestinationCount(3);
        set.EndSimulate();
        held = set.CurrentData();
        held->AddReadRef();
    }

    REQUIRE(held != nullptr);
    CHECK(held->IsBeingRead());
    CHECK(held->InstanceCount() == 3);
    for (int32 row = 0; row < 3; ++row) {
        CHECK(held->FloatComponent(0)[row] == static_cast<float>(row) * 2.0f);
    }

    held->ReleaseReadRef();
}

TEST(Plume_ParticleSetIdUpdateOrderContract) {
    PlumeDataSetLayout layout;
    BuildAgeIdLayout(layout);
    ParticleSet set;
    REQUIRE(static_cast<bool>(set.Init(layout)));
    const PlumeVmProgram spawn = BuildSpawnProgram();

    // 열린 ID 갱신 중 Allocate·BeginIdUpdate는 표를 옮기거나 버리므로 거부한다.
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    REQUIRE(static_cast<bool>(set.Allocate(SpawnPerFrame)));
    REQUIRE(static_cast<bool>(set.BeginIdUpdate(SpawnPerFrame)));
    CHECK(set.Allocate(64).Error() == ErrorCode::WrongContext);
    CHECK(set.BeginIdUpdate(SpawnPerFrame).Error() == ErrorCode::WrongContext);
    auto spawned = Run(spawn, set.MakeVmBinding(0, false), SpawnPerFrame);
    REQUIRE(static_cast<bool>(spawned));
    set.SetDestinationCount(SpawnPerFrame);
    // EndIdUpdate를 빠뜨려도 EndSimulate가 오류 로그를 남기고 닫으므로 ID가 중복되지 않는다.
    set.EndSimulate();
    CHECK(set.FreeIdCount() == 0);
    CHECK(set.MaxUsedId() == 1);
    REQUIRE(set.SpawnedIds().Size() == static_cast<usize>(SpawnPerFrame));

    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    REQUIRE(static_cast<bool>(set.Allocate(SpawnPerFrame * 2, true)));
    REQUIRE(static_cast<bool>(set.BeginIdUpdate(SpawnPerFrame)));
    auto more = Run(spawn, set.MakeVmBinding(SpawnPerFrame, false), SpawnPerFrame);
    REQUIRE(static_cast<bool>(more));
    set.EndIdUpdate();
    set.SetDestinationCount(SpawnPerFrame * 2);
    set.EndSimulate();
    REQUIRE(set.SpawnedIds().Size() == static_cast<usize>(SpawnPerFrame));
    CHECK(set.SpawnedIds()[0] != 0 && set.SpawnedIds()[0] != 1);
    CHECK(set.SpawnedIds()[1] != 0 && set.SpawnedIds()[1] != 1);
    CHECK(set.MaxUsedId() == 3);
}

TEST(Plume_ParticleSetPersistentIdGrowthOrder) {
    PlumeDataSetLayout layout;
    BuildAgeIdLayout(layout);
    ParticleSet set;
    REQUIRE(static_cast<bool>(set.Init(layout)));
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    REQUIRE(static_cast<bool>(set.Allocate(5)));
    CHECK(set.IdTableSize() == 5);
    CHECK(set.FreeIdCount() == 5);
    const int32 expected[] = {4, 3, 2, 1, 0};
    for (int32 index = 0; index < 5; ++index) {
        CHECK(set.FreeIds()[static_cast<usize>(index)] == expected[index]);
    }

    REQUIRE(set.DestinationData()->IdToIndex().Size() == 5);
    for (const int32 entry : set.DestinationData()->IdToIndex()) {
        CHECK(entry == -1);
    }

    // 작은 요청은 표를 줄이지 않는다.
    REQUIRE(static_cast<bool>(set.Allocate(2)));
    CHECK(set.IdTableSize() == 5);
    CHECK(set.FreeIdCount() == 5);
    CHECK(set.DestinationData()->IdToIndex().Size() == 5);
    CHECK(set.BeginIdUpdate(-1).Error() == ErrorCode::WrongContext);
    set.EndSimulate();
    CHECK(set.BeginIdUpdate(1).Error() == ErrorCode::WrongContext);
    REQUIRE(static_cast<bool>(set.ResetBuffers()));
    CHECK(set.IdTableSize() == 0);
    CHECK(set.FreeIdCount() == 0);
    CHECK(set.MaxUsedId() == -1);
}

TEST(Plume_ParticleSetRunsVmFramesWithIdReuse) {
    PlumeDataSetLayout layout;
    BuildAgeIdLayout(layout);
    ParticleSet set;
    REQUIRE(static_cast<bool>(set.Init(layout)));
    const PlumeVmProgram update = BuildUpdateProgram();
    const PlumeVmProgram spawn = BuildSpawnProgram();
    const int32 expectedAlive[] = {2, 4, 6, 6, 6, 6, 6, 6, 6, 6};
    for (int32 frame = 0; frame < 10; ++frame) {
        set.SetAcquireTag(frame + 1);
        REQUIRE(static_cast<bool>(set.BeginSimulate()));
        const int32 live = set.CurrentData()->InstanceCount();
        REQUIRE(static_cast<bool>(set.Allocate(live + SpawnPerFrame)));
        REQUIRE(static_cast<bool>(set.BeginIdUpdate(SpawnPerFrame)));
        int32 kept = 0;
        if (live > 0) {
            auto updated = Run(update, set.MakeVmBinding(0, true), live);
            REQUIRE(static_cast<bool>(updated));
            kept = updated.Value().outputCount[0];
        }

        auto spawned = Run(spawn, set.MakeVmBinding(kept, false), SpawnPerFrame);
        REQUIRE(static_cast<bool>(spawned));
        CHECK(spawned.Value().outputCount[0] == SpawnPerFrame);
        set.EndIdUpdate();
        set.SetDestinationCount(kept + SpawnPerFrame);
        set.EndSimulate();

        const ParticleBuffer& data = *set.CurrentData();
        const int32 alive = data.InstanceCount();
        CHECK(alive == expectedAlive[frame]);
        CHECK(set.FreeIdCount() + alive == set.IdTableSize());
        CHECK(set.IdTableSize() <= 8);
        REQUIRE(set.SpawnedIds().Size() == static_cast<usize>(SpawnPerFrame));
        const Span<const int32> idToIndex = data.IdToIndex();
        REQUIRE(idToIndex.Size() == static_cast<usize>(set.IdTableSize()));
        int32 maxId = -1;
        for (int32 row = 0; row < alive; ++row) {
            const int32 id = data.Int32Component(0)[row];
            REQUIRE(id >= 0);
            REQUIRE(id < set.IdTableSize());
            CHECK(idToIndex[static_cast<usize>(id)] == row);
            maxId = id > maxId ? id : maxId;
            const bool newborn = row >= kept;
            const float age = data.FloatComponent(0)[row];
            CHECK(newborn ? age == 0.0f : (age == 1.0f || age == 2.0f));
            if (newborn) {
                CHECK(data.Int32Component(1)[row] == frame + 1);
                CHECK(set.SpawnedIds()[static_cast<usize>(row - kept)] == id);
            }
        }

        int32 mapped = 0;
        for (const int32 entry : idToIndex) {
            mapped += entry >= 0 ? 1 : 0;
        }

        CHECK(mapped == alive);
        CHECK(set.MaxUsedId() == maxId);
        // 첫 두 프레임은 작은 ID부터 나가고, 넷째 프레임은 막 죽은 0·1을 곧바로 다시 쓴다(갱신이
        // 돌려준 ID가 free 목록 끝에 붙고 생성이 끝에서 가져간다).
        if (frame == 0) {
            CHECK(set.SpawnedIds()[0] == 0 && set.SpawnedIds()[1] == 1);
        }

        if (frame == 1) {
            CHECK(set.SpawnedIds()[0] == 2 && set.SpawnedIds()[1] == 3);
        }

        if (frame == 3) {
            CHECK(set.SpawnedIds()[0] == 1 && set.SpawnedIds()[1] == 0);
        }
    }

    CHECK(set.IdTableSize() == 8);
}

TEST(Plume_ParticleSetCarryIds) {
    // 이벤트 처리기 버퍼(08.21.5절 영속 ID): SpawnedIds를 지우지 않고 열고(BeginSimulate(true,
    // false)), 기존 행을 옮긴 뒤 처리하지 않는 앞 행의 ID를 새 표에 옮기고 maxUsedId를 다시 센다.
    // 나머지 행은 갱신 실행이 update_id로 채운다.
    PlumeDataSetLayout layout;
    BuildAgeIdLayout(layout);
    ParticleSet set;
    REQUIRE(static_cast<bool>(set.Init(layout)));
    const PlumeVmProgram spawn = BuildSpawnProgram();
    const PlumeVmProgram update = BuildUpdateProgram();
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    REQUIRE(static_cast<bool>(set.Allocate(CarrySpawn)));
    REQUIRE(static_cast<bool>(set.BeginIdUpdate(CarrySpawn)));
    REQUIRE(static_cast<bool>(Run(spawn, set.MakeVmBinding(0, false), CarrySpawn)));
    set.EndIdUpdate();
    set.SetDestinationCount(CarrySpawn);
    set.EndSimulate();
    REQUIRE(set.SpawnedIds().Size() == static_cast<usize>(CarrySpawn));

    REQUIRE(static_cast<bool>(set.BeginSimulate(true, false)));
    REQUIRE(static_cast<bool>(set.Allocate(CarrySpawn, true)));
    CHECK(set.MaxUsedId() == -1);
    // 앞 행 수가 쓰기 버퍼 행보다 많으면 거부한다.
    CHECK(set.CarryIds(CarryIdColumn, CarrySpawn + 1).Error() == ErrorCode::WrongContext);
    REQUIRE(static_cast<bool>(set.CarryIds(CarryIdColumn, CarryUntouched)));
    const ParticleBuffer& destination = *set.DestinationData();
    int32 carriedMax = -1;
    for (int32 row = 0; row < CarryUntouched; ++row) {
        const int32 id = destination.Int32Component(CarryIdColumn)[row];
        CHECK(destination.IdToIndex()[static_cast<usize>(id)] == row);
        carriedMax = id > carriedMax ? id : carriedMax;
    }

    CHECK(set.MaxUsedId() == carriedMax);
    REQUIRE(static_cast<bool>(set.BeginIdUpdate(0)));
    // ID 갱신이 열린 동안은 거부한다.
    CHECK(set.CarryIds(CarryIdColumn, CarryUntouched).Error() == ErrorCode::WrongContext);
    const int32 rest = CarrySpawn - CarryUntouched;
    auto updated =
        Run(update,
            set.MakeVmBinding(CarryUntouched, CarryUntouched, ParticleBindingInput::Current), rest);
    REQUIRE(static_cast<bool>(updated));
    REQUIRE(updated.Value().outputCount[0] == rest);
    set.EndIdUpdate();
    set.SetDestinationCount(CarrySpawn);
    set.EndSimulate();
    // SpawnedIds는 그대로이고 모든 행이 표에 있으며 maxUsedId는 모든 ID를 덮는다.
    CHECK(set.SpawnedIds().Size() == static_cast<usize>(CarrySpawn));
    const ParticleBuffer& data = *set.CurrentData();
    int32 maxId = -1;
    for (int32 row = 0; row < CarrySpawn; ++row) {
        const int32 id = data.Int32Component(CarryIdColumn)[row];
        CHECK(data.IdToIndex()[static_cast<usize>(id)] == row);
        maxId = id > maxId ? id : maxId;
    }

    CHECK(set.MaxUsedId() == maxId);

    // 앞 행의 ID가 표 밖(손상)이면 CorruptData다. 기본 BeginSimulate는 SpawnedIds를 지운다.
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    CHECK(set.SpawnedIds().IsEmpty());
    REQUIRE(static_cast<bool>(set.Allocate(CarrySpawn, true)));
    set.DestinationData()->Int32Component(CarryIdColumn)[0] = CarryBrokenId;
    CHECK(set.CarryIds(CarryIdColumn, CarryUntouched).Error() == ErrorCode::CorruptData);
    set.EndSimulate(false);
}

TEST(Plume_ParticleAllocationModes) {
    const struct {
        ParticleAllocationMode mode;
        int32 preAllocation;
        int32 estimate;
        int32 required;
        int32 allocation;
        int32 dropped;
        bool overLimit;
    } table[] = {
        {ParticleAllocationMode::AutomaticEstimate, 0, 500, 100, 500, 0, false},
        {ParticleAllocationMode::AutomaticEstimate, 0, 50, 100, 100, 0, false},
        {ParticleAllocationMode::AutomaticEstimate, 0, -5, -3, 0, 0, false},
        {ParticleAllocationMode::ManualEstimate, 300, 900, 100, 300, 0, false},
        {ParticleAllocationMode::ManualEstimate, 300, 0, 400, 400, 0, false},
        // FixedCount는 UE와 같이 늘 preAllocationCount를 잡는다.
        {ParticleAllocationMode::FixedCount, 100, 900, 130, 100, 30, false},
        {ParticleAllocationMode::FixedCount, 100, 0, 60, 100, 0, false},
        {ParticleAllocationMode::FixedCount, -1, 0, 60, 0, 60, false},
        // 상한 판정은 자르기 전 할당(UE AllocationSize)으로 한다: 추정·preAllocation이 넘으면
        // 필요 수가 작아도 overLimit이고, FixedCount는 preAllocation 기준이라 burst로는 걸리지
        // 않는다.
        {ParticleAllocationMode::AutomaticEstimate, 0, 2000000, 10, PlumeMaxCpuParticlesPerEmitter,
         0, true},
        {ParticleAllocationMode::ManualEstimate, 2000000, 0, 10, PlumeMaxCpuParticlesPerEmitter, 0,
         true},
        {ParticleAllocationMode::FixedCount, 100, 0, 1200000, 100, 1199900, false},
        {ParticleAllocationMode::ManualEstimate, 0, 0, 1200000, PlumeMaxCpuParticlesPerEmitter,
         200000, true},
        {ParticleAllocationMode::FixedCount, 1500000, 0, 1200000, PlumeMaxCpuParticlesPerEmitter,
         200000, true},
    };
    for (const auto& row : table) {
        const ParticleAllocation plan =
            ComputeParticleAllocation(row.mode, row.preAllocation, row.estimate, row.required);
        CHECK(plan.allocation == row.allocation);
        CHECK(plan.dropped == row.dropped);
        CHECK(plan.overLimit == row.overLimit);
    }
}

TEST(Plume_ParticleAllocationEstimateMedianAndEviction) {
    ParticleAllocationEstimate estimate;
    CHECK(estimate.Estimate() == 0);
    CHECK(estimate.Report(1, 100) == 1);
    CHECK(estimate.Report(2, 300) == 2);
    CHECK(estimate.Report(3, 200) == 3);
    // 내림차순 300·200·100의 (3 − 1) / 2 = 1번째.
    CHECK(estimate.Estimate() == 200);
    CHECK(estimate.Report(4, 1000) == 4);
    // 300·200·... 1000·300·200·100의 (4 − 1) / 2 = 1번째.
    CHECK(estimate.Estimate() == 300);
    // 작은 보고는 무시한다.
    CHECK(estimate.Report(4, 10) == 4);
    CHECK(estimate.Estimate() == 300);
    for (uint64 reporter = 5; reporter <= 10; ++reporter) {
        estimate.Report(reporter, 50);
    }

    CHECK(estimate.ReportCount() == ParticleAllocationEstimate::MaxReports);
    // 열한째 기록은 가장 오래 갱신되지 않은 기록(1)을 밀어낸다.
    estimate.Report(2, 301);
    CHECK(estimate.Report(11, 5000) == ParticleAllocationEstimate::MaxReports);
    estimate.Forget(3);
    CHECK(estimate.ReportCount() == 9);
    // 남은 기록: 301·1000·50 × 6·5000 → 내림차순 5000·1000·301·50…의 (9 − 1) / 2 = 4번째 = 50.
    CHECK(estimate.Estimate() == 50);
    estimate.Forget(5);
    estimate.Forget(6);
    estimate.Forget(7);
    estimate.Forget(8);
    // 5000·1000·301·50·50의 2번째.
    CHECK(estimate.Estimate() == 301);
    // 1이 밀려났으므로 다시 보고하면 새 기록이다.
    CHECK(estimate.Report(1, 7) == 6);
    estimate.Clear();
    CHECK(estimate.ReportCount() == 0);
    CHECK(estimate.Estimate() == 0);
}

TEST(Plume_ParticleSetSpawnedCount) {
    // 버퍼 생성 수(09.16.3절 — UE NumSpawnedInstances): 프레임 처음 0, 처리기 패스는 이어받고
    // 인스턴스 수보다 크면 줄이며, 복사해 바꾸는 길은 옮긴다.
    PlumeDataSetLayout layout;
    REQUIRE(static_cast<bool>(layout.AddVariable("Particles.Age", PlumeTypes::Float)));
    ParticleSet set;
    REQUIRE(static_cast<bool>(set.Init(layout)));
    CHECK(set.CurrentData()->SpawnedCount() == 0);

    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    CHECK(set.DestinationData()->SpawnedCount() == 0);
    REQUIRE(static_cast<bool>(set.Allocate(SpawnedRows)));
    set.SetDestinationCount(SpawnedRows);
    set.SetDestinationSpawnedCount(SpawnedNew);
    set.EndSimulate();
    CHECK(set.CurrentData()->SpawnedCount() == SpawnedNew);

    // 처리기 패스(clearSpawnedIds 거짓)는 이어받는다. 행을 줄이면 생성 수도 줄어든다.
    REQUIRE(static_cast<bool>(set.BeginSimulate(true, false)));
    CHECK(set.DestinationData()->SpawnedCount() == SpawnedNew);
    REQUIRE(static_cast<bool>(set.Allocate(SpawnedRows, true)));
    set.SetDestinationCount(SpawnedRows);
    CHECK(set.DestinationData()->SpawnedCount() == SpawnedNew);
    set.SetDestinationCount(SpawnedKept);
    CHECK(set.DestinationData()->SpawnedCount() == SpawnedKept);
    set.EndSimulate();
    CHECK(set.CurrentData()->SpawnedCount() == SpawnedKept);

    // 읽기 참조가 있어 복사하는 MakeCurrentWritable은 옮긴다.
    ParticleBuffer* read = set.CurrentData();
    read->AddReadRef();
    REQUIRE(static_cast<bool>(set.MakeCurrentWritable()));
    CHECK(set.CurrentData() != read);
    CHECK(set.CurrentData()->SpawnedCount() == SpawnedKept);
    read->ReleaseReadRef();

    // 다음 프레임: 3행 중 2행 생성. AppendRow는 옮기고, RemoveRowSwap은 제자리 길과 복사하는 길
    // 모두 남은 행 수로 줄인다.
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    REQUIRE(static_cast<bool>(set.Allocate(SpawnedRows)));
    set.SetDestinationCount(SpawnedRows);
    set.SetDestinationSpawnedCount(SpawnedNew);
    set.EndSimulate();
    ParticleSet other;
    REQUIRE(static_cast<bool>(other.Init(layout)));
    REQUIRE(static_cast<bool>(other.BeginSimulate()));
    REQUIRE(static_cast<bool>(other.Allocate(1)));
    other.SetDestinationCount(1);
    other.EndSimulate();
    auto appended = set.AppendRow(*other.CurrentData(), 0);
    REQUIRE(static_cast<bool>(appended));
    CHECK(set.CurrentData()->InstanceCount() == SpawnedRows + 1);
    CHECK(set.CurrentData()->SpawnedCount() == SpawnedNew);
    REQUIRE(static_cast<bool>(set.RemoveRowSwap(0)));
    CHECK(set.CurrentData()->SpawnedCount() == SpawnedNew);
    REQUIRE(static_cast<bool>(set.RemoveRowSwap(0)));
    CHECK(set.CurrentData()->InstanceCount() == SpawnedNew);
    CHECK(set.CurrentData()->SpawnedCount() == SpawnedNew);
    // 읽기 참조가 있으면 새 버퍼에 복사하고 줄인다.
    ParticleBuffer* removedFrom = set.CurrentData();
    removedFrom->AddReadRef();
    REQUIRE(static_cast<bool>(set.RemoveRowSwap(0)));
    CHECK(set.CurrentData() != removedFrom);
    CHECK(set.CurrentData()->InstanceCount() == SpawnedKept);
    CHECK(set.CurrentData()->SpawnedCount() == SpawnedKept);
    CHECK(removedFrom->SpawnedCount() == SpawnedNew);
    removedFrom->ReleaseReadRef();
    // 읽기 참조가 없으면 제자리에서 줄인다.
    ParticleBuffer* inPlace = set.CurrentData();
    REQUIRE(static_cast<bool>(set.RemoveRowSwap(0)));
    CHECK(set.CurrentData() == inPlace);
    CHECK(set.CurrentData()->InstanceCount() == 0);
    CHECK(set.CurrentData()->SpawnedCount() == 0);

    // 프레임 처음 쓰기 버퍼는 0이다. 쓰기 결과를 버리면(EndSimulate(false)) 현재 버퍼의 생성 수가
    // 그대로 남고, ResetBuffers의 빈 현재 버퍼는 0이다.
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    REQUIRE(static_cast<bool>(set.Allocate(SpawnedRows)));
    set.SetDestinationCount(SpawnedRows);
    set.SetDestinationSpawnedCount(SpawnedKept);
    set.EndSimulate();
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    CHECK(set.DestinationData()->SpawnedCount() == 0);
    set.EndSimulate(false);
    CHECK(set.CurrentData()->SpawnedCount() == SpawnedKept);
    REQUIRE(static_cast<bool>(set.ResetBuffers()));
    CHECK(set.CurrentData()->SpawnedCount() == 0);
}

TEST(Plume_ParticleSetMakeCurrentWritableKeepsIds) {
    // 이미 있던 결함(09.16.3절): 읽기 참조를 쥔 채 MakeCurrentWritable(LWC tile rebase)하면 ID
    // 표·MaxUsedId·이번 프레임 생성 ID가 사라졌다. 이제 그대로이고 다음 프레임이 이어 간다.
    PlumeDataSetLayout layout;
    BuildAgeIdLayout(layout);
    ParticleSet set;
    REQUIRE(static_cast<bool>(set.Init(layout)));
    const PlumeVmProgram spawn = BuildSpawnProgram();
    const PlumeVmProgram update = BuildUpdateProgram();
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    REQUIRE(static_cast<bool>(set.Allocate(KeepIdSpawn)));
    REQUIRE(static_cast<bool>(set.BeginIdUpdate(KeepIdSpawn)));
    REQUIRE(static_cast<bool>(Run(spawn, set.MakeVmBinding(0, false), KeepIdSpawn)));
    set.EndIdUpdate();
    set.SetDestinationCount(KeepIdSpawn);
    set.SetDestinationSpawnedCount(KeepIdSpawn);
    set.EndSimulate();

    ParticleBuffer* read = set.CurrentData();
    const int32 maxUsed = set.MaxUsedId();
    Array<int32> table(TestAllocator());
    REQUIRE(static_cast<bool>(table.TryAppend(read->IdToIndex())));
    Array<int32> spawned(TestAllocator());
    REQUIRE(static_cast<bool>(spawned.TryAppend(set.SpawnedIds())));
    REQUIRE(spawned.Size() == static_cast<usize>(KeepIdSpawn));

    read->AddReadRef();
    REQUIRE(static_cast<bool>(set.MakeCurrentWritable()));
    const ParticleBuffer& copied = *set.CurrentData();
    CHECK(&copied != read);
    CHECK(set.MaxUsedId() == maxUsed);
    REQUIRE(copied.IdToIndex().Size() == table.Size());
    for (usize index = 0; index < table.Size(); ++index) {
        CHECK(copied.IdToIndex()[index] == table[index]);
    }

    REQUIRE(set.SpawnedIds().Size() == spawned.Size());
    for (usize index = 0; index < spawned.Size(); ++index) {
        CHECK(set.SpawnedIds()[index] == spawned[index]);
    }

    CHECK(copied.SpawnedCount() == KeepIdSpawn);
    read->ReleaseReadRef();

    // 다음 프레임: 갱신이 모든 행을 남기고 새 입자 하나를 만든다. 새 ID는 앞 ID와 겹치지 않는다.
    REQUIRE(static_cast<bool>(set.BeginSimulate()));
    REQUIRE(static_cast<bool>(set.Allocate(KeepIdSpawn + 1)));
    REQUIRE(static_cast<bool>(set.BeginIdUpdate(1)));
    auto updated = Run(update, set.MakeVmBinding(0, true), KeepIdSpawn);
    REQUIRE(static_cast<bool>(updated));
    REQUIRE(updated.Value().outputCount[0] == KeepIdSpawn);
    REQUIRE(static_cast<bool>(Run(spawn, set.MakeVmBinding(KeepIdSpawn, false), 1)));
    set.EndIdUpdate();
    set.SetDestinationCount(KeepIdSpawn + 1);
    set.EndSimulate();
    const ParticleBuffer& next = *set.CurrentData();
    const int32 fresh = next.Int32Component(CarryIdColumn)[KeepIdSpawn];
    for (int32 row = 0; row < KeepIdSpawn; ++row) {
        CHECK(next.Int32Component(CarryIdColumn)[row] != fresh);
        CHECK(next.IdToIndex()[static_cast<usize>(next.Int32Component(CarryIdColumn)[row])] == row);
    }

    CHECK(next.IdToIndex()[static_cast<usize>(fresh)] == KeepIdSpawn);
}

} // namespace particle_set_tests_file
