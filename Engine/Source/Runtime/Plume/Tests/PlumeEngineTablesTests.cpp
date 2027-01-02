#include <Base/InitializerList.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeAttributeDefaults.h>
#include <Plume/PlumeCommonAttributes.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeExecutionStateManagement.h>
#include <Plume/PlumeExecutionStateSource.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

// 엔진 상수 표·속성 기본값 표·흔한 입자 속성 표·엔진 타입 시험이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile.ko.md 6.12.4절·06.12.11절 PUD103, UE FNiagaraConstants::Init
// SystemParameters·AttrDefaultsValueMap·Attributes).
namespace plume_engine_tables_tests_file {

using namespace rocks;

namespace {

constexpr int32 TablesIndexNone = -1;
constexpr int32 TablesBoolTrue = -1;
constexpr usize TablesExecutionStateCount = 5;

} // namespace

TEST(Plume_EngineConstantTable) {
    const Span<const PlumeEngineConstant> constants = PlumeEngineConstants();
    REQUIRE(constants.Size() == PlumeEngineConstantCount);
    CHECK(PlumeEngineConstantCount == 57);
    // UE FNiagaraConstants::Init SystemParameters 순서 전부와 끝의 Rocks 단계 반복 정보 넷(PUD513).
    const StringView expected[] = {"Engine.WorldDeltaTime",
                                   "Engine.DeltaTime",
                                   "Engine.InverseDeltaTime",
                                   "Engine.Time",
                                   "Engine.RealTime",
                                   "Engine.QualityLevel",
                                   "Engine.Owner.Position",
                                   "Engine.Owner.Scale",
                                   "Engine.Owner.Velocity",
                                   "Engine.Owner.SystemXAxis",
                                   "Engine.Owner.SystemYAxis",
                                   "Engine.Owner.SystemZAxis",
                                   "Engine.Owner.LWCTile",
                                   "Engine.ExecIndex",
                                   "Engine.Emitter.ID",
                                   "Engine.Owner.Rotation",
                                   "Engine.Owner.SystemLocalToWorld",
                                   "Engine.Owner.SystemWorldToLocal",
                                   "Engine.Owner.SystemLocalToWorldTransposed",
                                   "Engine.Owner.SystemWorldToLocalTransposed",
                                   "Engine.Owner.SystemLocalToWorldNoScale",
                                   "Engine.Owner.SystemWorldToLocalNoScale",
                                   "Engine.Owner.LODDistance",
                                   "Engine.Owner.LODDistanceFraction",
                                   "Engine.Owner.TimeSinceRendered",
                                   "Engine.Owner.ExecutionState",
                                   "Engine.ExecutionCount",
                                   "Engine.Emitter.NumParticles",
                                   "Engine.Emitter.SimulationPosition",
                                   "Engine.Emitter.TotalSpawnedParticles",
                                   "Engine.Emitter.SpawnCountScale",
                                   "Engine.System.NumEmittersAlive",
                                   "Engine.System.SignificanceIndex",
                                   "Engine.System.RandomSeed",
                                   "Engine.System.CurrentTimeStep",
                                   "Engine.System.NumTimeSteps",
                                   "Engine.System.TimeStepFraction",
                                   "Engine.System.NumParticles",
                                   "Engine.System.NumEmitters",
                                   "Engine.NumSystemInstances",
                                   "Engine.GlobalSpawnCountScale",
                                   "Engine.GlobalSystemCountScale",
                                   "Engine.System.Age",
                                   "Engine.System.TickCount",
                                   "Emitter.Age",
                                   "Emitter.LocalSpace",
                                   "Emitter.Determinism",
                                   "Emitter.OverrideGlobalSpawnCountScale",
                                   "Emitter.RandomSeed",
                                   "Engine.Emitter.InstanceSeed",
                                   "Emitter.SpawnGroup",
                                   "Emitter.SpawnInterval",
                                   "Emitter.InterpSpawnStartDt",
                                   "Engine.SimulationStage.IterationIndex",
                                   "Engine.SimulationStage.NumIterations",
                                   "Engine.SimulationStage.LoopIndex",
                                   "Engine.SimulationStage.NumLoops"};
    REQUIRE(sizeof(expected) / sizeof(expected[0]) == constants.Size());
    for (usize entry = 0; entry < constants.Size(); ++entry) {
        CHECK(constants[entry].name == expected[entry]);
    }

    // 이름은 겹치지 않고, 모든 타입 이름은 등록표가 안다.
    REQUIRE(RegisterPlumeEngineTypes());
    for (usize index = 0; index < constants.Size(); ++index) {
        for (usize other = index + 1; other < constants.Size(); ++other) {
            CHECK(!(constants[index].name == constants[other].name));
        }

        auto type = PlumeEngineConstantType(constants[index]);
        CHECK(static_cast<bool>(type));
    }

    const PlumeEngineConstant* deltaTime = FindPlumeEngineConstant("Engine.DeltaTime");
    REQUIRE(deltaTime != nullptr);
    CHECK(PlumeEngineConstantType(*deltaTime).Value() == PlumeTypes::Float);
    const PlumeEngineConstant* index = FindPlumeEngineConstant("Engine.ExecIndex");
    REQUIRE(index != nullptr);
    CHECK(PlumeEngineConstantType(*index).Value() == PlumeTypes::Int);
    const PlumeEngineConstant* owner = FindPlumeEngineConstant("Engine.Owner.Position");
    REQUIRE(owner != nullptr);
    CHECK(PlumeEngineConstantType(*owner).Value() == PlumeTypes::Position);
    // 이름은 대소문자를 구별한다.
    CHECK(FindPlumeEngineConstant("engine.deltatime") == nullptr);
    CHECK(FindPlumeEngineConstant("Engine.Missing") == nullptr);
}

TEST(Plume_EngineTypes) {
    // 실행 상태 enum(UE ENiagaraExecutionState)과 emitter id struct(UE FNiagaraEmitterID).
    REQUIRE(RegisterPlumeEngineTypes());
    // 두 번 등록해도 된다(같은 정의).
    REQUIRE(RegisterPlumeEngineTypes());
    auto state = PlumeTypeRegistry::Find(PlumeExecutionStateTypeName);
    REQUIRE(state);
    const Span<const PlumeEnumValue> values = PlumeTypeRegistry::EnumValues(state.Value());
    REQUIRE(values.Size() == TablesExecutionStateCount);
    CHECK(values[0].name == "Active");
    CHECK(values[0].value == static_cast<int32>(PlumeExecutionState::Active));
    CHECK(values[3].name == "Complete");
    CHECK(values[3].value == static_cast<int32>(PlumeExecutionState::Complete));
    CHECK(values[4].value == static_cast<int32>(PlumeExecutionState::Disabled));
    // UE Disabled는 UMETA(Hidden)이다(편집기 목록·분기 경우에서 빠진다).
    for (usize entry = 0; entry + 1 < values.Size(); ++entry) {
        CHECK(!values[entry].hidden);
    }

    CHECK(values[4].hidden);
    const PlumeEngineConstant* execution = FindPlumeEngineConstant("Engine.Owner.ExecutionState");
    REQUIRE(execution != nullptr);
    CHECK(PlumeEngineConstantType(*execution).Value() == state.Value());

    auto emitterId = PlumeTypeRegistry::Find(PlumeEmitterIdTypeName);
    REQUIRE(emitterId);
    const Span<const PlumeStructMember> members =
        PlumeTypeRegistry::StructMembers(emitterId.Value());
    REQUIRE(members.Size() == 1);
    CHECK(members[0].name == "ID");
    CHECK(members[0].type == PlumeTypes::Int);
    CHECK(!PlumeTypeRegistry::ClearsEachFrame(emitterId.Value()));
}

// 실행 상태 출처·관리 enum이다(06.12.24절 PUD126 — UE ENiagaraExecutionStateSource·
// ENiagaraExecutionStateManagement 이름·값 그대로, Management의 숨긴 Num은 없다). 관리 앞의 넷은
// 실행 상태와 값이 같다(UE static_assert).
TEST(Plume_EngineExecutionStateEnums) {
    REQUIRE(RegisterPlumeEngineTypes());
    const StringView sources[] = {"Scalability", "Internal", "Owner", "InternalCompletion"};
    const StringView managements[] = {"Awaken", "SleepAndLetParticlesFinish",
                                      "SleepAndClearParticles", "KillImmediately",
                                      "KillAfterParticlesFinish"};
    const struct {
        StringView typeName;
        Span<const StringView> names;
    } tables[] = {{PlumeExecutionStateSourceTypeName, Span<const StringView>(sources)},
                  {PlumeExecutionStateManagementTypeName, Span<const StringView>(managements)}};
    for (const auto& table : tables) {
        auto type = PlumeTypeRegistry::Find(table.typeName);
        REQUIRE(type);
        const Span<const PlumeEnumValue> values = PlumeTypeRegistry::EnumValues(type.Value());
        REQUIRE(values.Size() == table.names.Size());
        for (usize entry = 0; entry < values.Size(); ++entry) {
            CHECK(values[entry].name == table.names[entry]);
            CHECK(values[entry].value == static_cast<int32>(entry));
            CHECK(!values[entry].hidden);
        }
    }

    CHECK(static_cast<int32>(PlumeExecutionStateSource::InternalCompletion) == 3);
    CHECK(static_cast<int32>(PlumeExecutionStateManagement::KillImmediately) ==
          static_cast<int32>(PlumeExecutionState::Complete));
    CHECK(static_cast<int32>(PlumeExecutionStateManagement::SleepAndClearParticles) ==
          static_cast<int32>(PlumeExecutionState::InactiveClear));
}

TEST(Plume_EngineSpawnTypes) {
    // 생성 정보(UE FNiagaraSpawnInfo — clearEachFrame)와 난수 정보(UE FNiagaraRandInfo — 마커
    // 없음) struct의 성분 차례·offset·크기다(06.12.23절 PU4f5a).
    REQUIRE(RegisterPlumeEngineTypes());
    auto spawnInfo = PlumeTypeRegistry::Find(PlumeSpawnInfoTypeName);
    REQUIRE(spawnInfo);
    const Span<const PlumeStructMember> spawn = PlumeTypeRegistry::StructMembers(spawnInfo.Value());
    REQUIRE(spawn.Size() == 4);
    CHECK(spawn[0].name == "Count" && spawn[0].type == PlumeTypes::Int);
    CHECK(spawn[1].name == "InterpStartDt" && spawn[1].type == PlumeTypes::Float);
    CHECK(spawn[2].name == "IntervalDt" && spawn[2].type == PlumeTypes::Float);
    CHECK(spawn[3].name == "SpawnGroup" && spawn[3].type == PlumeTypes::Int);
    const PlumeTypeLayout* spawnLayout = PlumeTypeRegistry::Layout(spawnInfo.Value());
    REQUIRE(spawnLayout != nullptr);
    CHECK(spawnLayout->valueBytes == 16);
    REQUIRE(spawnLayout->int32Offsets.Size() == 2 && spawnLayout->floatOffsets.Size() == 2);
    CHECK(spawnLayout->int32Offsets[0] == 0 && spawnLayout->int32Offsets[1] == 12);
    CHECK(spawnLayout->floatOffsets[0] == 4 && spawnLayout->floatOffsets[1] == 8);
    CHECK(PlumeTypeRegistry::ClearsEachFrame(spawnInfo.Value()));

    auto randInfo = PlumeTypeRegistry::Find(PlumeRandInfoTypeName);
    REQUIRE(randInfo);
    const Span<const PlumeStructMember> rand = PlumeTypeRegistry::StructMembers(randInfo.Value());
    REQUIRE(rand.Size() == 3);
    CHECK(rand[0].name == "Seed1" && rand[1].name == "Seed2" && rand[2].name == "Seed3");
    for (const PlumeStructMember& member : rand) {
        CHECK(member.type == PlumeTypes::Int);
    }

    const PlumeTypeLayout* randLayout = PlumeTypeRegistry::Layout(randInfo.Value());
    REQUIRE(randLayout != nullptr);
    CHECK(randLayout->valueBytes == 12);
    CHECK(!PlumeTypeRegistry::ClearsEachFrame(randInfo.Value()));
}

TEST(Plume_AttributeDefaultTable) {
    const Span<const PlumeAttributeDefault> defaults = PlumeAttributeDefaults();
    REQUIRE(defaults.Size() == PlumeAttributeDefaultCount);
    CHECK(PlumeAttributeDefaultCount == 38);
    for (usize index = 0; index < defaults.Size(); ++index) {
        CHECK(defaults[index].name.StartsWith("Particles.", StringComparison::CaseSensitive));
        for (usize other = index + 1; other < defaults.Size(); ++other) {
            CHECK(!(defaults[index].name == defaults[other].name));
        }
    }

    // 위치는 상수가 아니라 엔진 상수에서 읽는다.
    const PlumeAttributeDefault* position = FindPlumeAttributeDefault("Particles.Position");
    REQUIRE(position != nullptr);
    CHECK(position->type == PlumeTypes::Position);
    CHECK(position->source == "Engine.Emitter.SimulationPosition");
    CHECK(FindPlumeEngineConstant(position->source) != nullptr);

    const PlumeAttributeDefault* color = FindPlumeAttributeDefault("Particles.Color");
    REQUIRE(color != nullptr);
    CHECK(color->type == PlumeTypes::Color);
    CHECK(color->source.IsEmpty());
    for (usize component = 0; component < 4; ++component) {
        CHECK(color->floats[component] == 1.0f);
    }

    const PlumeAttributeDefault* size = FindPlumeAttributeDefault("Particles.SpriteSize");
    REQUIRE(size != nullptr);
    CHECK(size->floats[0] == 50.0f);
    CHECK(size->floats[1] == 50.0f);

    const PlumeAttributeDefault* orientation =
        FindPlumeAttributeDefault("Particles.MeshOrientation");
    REQUIRE(orientation != nullptr);
    CHECK(orientation->type == PlumeTypes::Quat);
    CHECK(orientation->floats[3] == 1.0f);

    const PlumeAttributeDefault* ribbon = FindPlumeAttributeDefault("Particles.RibbonID");
    REQUIRE(ribbon != nullptr);
    CHECK(ribbon->type == PlumeTypes::Id);
    CHECK(ribbon->ints[0] == TablesIndexNone);
    CHECK(ribbon->ints[1] == TablesIndexNone);

    const PlumeAttributeDefault* light = FindPlumeAttributeDefault("Particles.LightEnabled");
    REQUIRE(light != nullptr);
    CHECK(light->type == PlumeTypes::Bool);
    CHECK(light->ints[0] == TablesBoolTrue);

    CHECK(FindPlumeAttributeDefault("Particles.Age") == nullptr);
}

TEST(Plume_CommonParticleAttributeTable) {
    // UE Attributes 38개(순서 그대로): 기본값 표에 없는 ID·UniqueID·DataInstance.Alive가 있고,
    // 기본값만 있는 Light 셋(Exponent·VolumetricScattering·SpecularScale)은 없다.
    const Span<const StringView> names = PlumeCommonParticleAttributes();
    REQUIRE(names.Size() == PlumeCommonParticleAttributeCount);
    CHECK(PlumeCommonParticleAttributeCount == 38);
    CHECK(names[0] == "Particles.UniqueID");
    CHECK(names[names.Size() - 1] == "DataInstance.Alive");
    for (usize index = 0; index < names.Size(); ++index) {
        CHECK(IsPlumeCommonParticleAttribute(names[index]));
        for (usize other = index + 1; other < names.Size(); ++other) {
            CHECK(!(names[index] == names[other]));
        }
    }

    for (const StringView name : {StringView("Particles.ID"), StringView("Particles.UniqueID"),
                                  StringView("DataInstance.Alive")}) {
        CHECK(IsPlumeCommonParticleAttribute(name));
        CHECK(FindPlumeAttributeDefault(name) == nullptr);
    }

    CHECK(FindPlumeAttributeDefault("Particles.LightExponent") != nullptr);
    CHECK(!IsPlumeCommonParticleAttribute("Particles.LightExponent"));
    CHECK(!IsPlumeCommonParticleAttribute("Particles.Age"));
    CHECK(!IsPlumeCommonParticleAttribute("particles.position"));
}

} // namespace plume_engine_tables_tests_file
