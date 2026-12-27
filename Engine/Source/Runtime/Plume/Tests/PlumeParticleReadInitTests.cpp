#include "../Private/PlumeParticleReadColumnKind.h"
#include "../Private/PlumeParticleReadInstance.h"
#include "../Private/PlumeParticleReadPortNames.h"
#include "../Private/PlumeParticleReadPortRuntime.h"

#include <PlumeTestFixtures/PlumeHandSystem.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompiledExternalData.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitterBindingMode.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// PU8f5 ParticleRead 실행 객체 초기화 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.16-Pu8f5ParticleRead.ko.md 9.16.4·9.16.11절): 손 조립 시스템의 인스턴스로 InitInstance를
// 직접 부른다. 같은 (함수, 속성 값)은 스크립트가 달라도 항목 하나, 대소문자만 다른 속성 값은 항목
// 둘이 같은 열, 다른 근원의 선언은 세지 않음, 항목 0개면 잡지 않음, 할당 실패(항목 배열·속성 값
// 사본·찾을 이름)마다 OutOfMemory로 끝나고 잡은 것을 모두 놓는다.
namespace plume_particle_read_init_tests_file {

using namespace rocks;
using namespace rocks::plume_hand_test;

namespace {

namespace names = plume_particle_read_port;

constexpr uint32 ReadSource = 0;
constexpr uint32 OtherSource = 1;
constexpr uint32 EmptySource = 2;
constexpr StringView AgeAttribute = "Age";
constexpr StringView AgeOtherCase = "age";
constexpr StringView TagAttribute = "Tag";
// 근원 0의 서로 다른 (함수, 속성 값) 수다(Float By Index Age·Num Particles·Float By Index age·
// Int By ID Tag).
constexpr usize DistinctEntries = 4;

// 살아 있는 할당 수를 세는 allocator다(실패 allocator 위 — 놓지 않은 것이 남지 않는지 본다).
class LiveCountAllocator final : public Allocator {
public:
    explicit LiveCountAllocator(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        Result<void*> allocated = allocator_.Allocate(bytes, alignment, tag);
        live_ += allocated ? 1 : 0;
        return allocated;
    }

    Result<void> Deallocate(void* address) noexcept override {
        live_ -= address != nullptr ? 1 : 0;
        return allocator_.Deallocate(address);
    }

    int64 Live() const noexcept {
        return live_;
    }

private:
    Allocator& allocator_;
    int64 live_ = 0;
};

// script에 근원 source 원소 하나를 둔다(번호다).
uint16 AddPort(PlumeCompiledScriptData& script, uint32 source) noexcept {
    PlumeCompiledPortData port(TestAllocator());
    Need(static_cast<bool>(port.name.TryAssign("Read")), "port name failed");
    port.source = source;
    Need(static_cast<bool>(script.ports.TryPushBack(Move(port))), "port failed");
    return static_cast<uint16>(script.ports.Size() - 1);
}

// script의 원소 port에 function 선언을 더한다(attribute가 있으면 specifier Attribute).
void AddRead(PlumeCompiledScriptData& script, uint16 port, StringView function,
             StringView attribute = StringView()) noexcept {
    PlumeCompiledExternalData external(TestAllocator());
    external.port = port;
    external.functionVersion = names::FunctionVersion;
    Need(static_cast<bool>(external.function.TryAssign(function)), "function name failed");
    if (!attribute.IsEmpty()) {
        PlumeCompiledSpecifierData specifier(TestAllocator());
        Need(static_cast<bool>(specifier.key.TryAssign(names::AttributeSpecifier)) &&
                 static_cast<bool>(specifier.value.TryAssign(attribute)),
             "specifier failed");
        Need(static_cast<bool>(external.specifiers.TryPushBack(Move(specifier))),
             "specifier push failed");
    }

    Need(static_cast<bool>(script.externals.TryPushBack(Move(external))), "external failed");
}

// 선언만 담은 compiled 사본이다(이미터 A는 묶음 data와 같은 layout — 묶음은 사본을 보지 않는다).
void AddDeclarations(PlumeCompiledSystemData& reads) noexcept {
    const uint16 spawnPort = AddPort(reads.systemSpawn, ReadSource);
    AddRead(reads.systemSpawn, spawnPort, names::GetFloatByIndex, AgeAttribute);
    AddRead(reads.systemSpawn, spawnPort, names::GetNumParticles);
    const uint16 updatePort = AddPort(reads.systemUpdate, ReadSource);
    const uint16 otherPort = AddPort(reads.systemUpdate, OtherSource);
    AddRead(reads.systemUpdate, updatePort, names::GetFloatByIndex, AgeAttribute);
    AddRead(reads.systemUpdate, updatePort, names::GetFloatByIndex, AgeOtherCase);
    AddRead(reads.systemUpdate, updatePort, names::GetIntById, TagAttribute);
    AddRead(reads.systemUpdate, updatePort, names::GetNumParticles);
    AddRead(reads.systemUpdate, otherPort, names::GetIntByIndex, TagAttribute);
}

// 항목 function 번호의 이름이다(9.16.2절 차례 — 실행 객체 함수 표와 같다).
constexpr StringView FunctionOrder[] = {
    names::GetLocalSpace,        names::GetNumSpawnedParticles,
    names::GetIdAtSpawnIndex,    names::GetNumParticles,
    names::GetParticleIndex,     names::GetParticleIndexFromIdTable,
    names::GetIntById,           names::GetBoolById,
    names::GetFloatById,         names::GetVector2DById,
    names::GetVectorById,        names::GetPositionById,
    names::GetVector4ById,       names::GetColorById,
    names::GetQuaternionById,    names::GetIdById,
    names::GetIntByIndex,        names::GetBoolByIndex,
    names::GetFloatByIndex,      names::GetVector2DByIndex,
    names::GetVectorByIndex,     names::GetVector4ByIndex,
    names::GetPositionByIndex,   names::GetColorByIndex,
    names::GetQuaternionByIndex, names::GetIdByIndex};

static_assert(sizeof(FunctionOrder) / sizeof(FunctionOrder[0]) == names::FunctionCount,
              "the order lists every function");

const PlumeParticleReadEntry* Find(const PlumeParticleReadInstance& state, StringView function,
                                   StringView attribute) noexcept {
    for (const PlumeParticleReadEntry& entry : state.entries) {
        if (entry.function < names::FunctionCount && FunctionOrder[entry.function] == function &&
            entry.attribute.View() == attribute) {
            return &entry;
        }
    }

    return nullptr;
}

// 손 조립 시스템(영속 ID 이미터 A)과 인스턴스 하나, 선언 사본이다.
struct InitScene {
    InitScene() noexcept : hand(Prepared(data)) {
        MakeSystem(reads, Options());
        AddDeclarations(reads);
        batch = MakeBatch(hand.settings);
        instance = Add(*batch, stream, 0);
    }

    static HandOptions Options() noexcept {
        HandOptions options;
        options.persistentIds = true;
        return options;
    }

    static const PlumeCompiledSystemData& Prepared(PlumeCompiledSystemData& data) noexcept {
        MakeSystem(data, Options());
        return data;
    }

    PlumePortInstanceContext Context(uint32 source) const noexcept {
        PlumePortInstanceContext context;
        context.instance = instance;
        context.compiled = &reads;
        context.source = source;
        return context;
    }

    PlumeCompiledSystemData data;
    PlumeCompiledSystemData reads;
    HandSettings hand;
    RandomStream stream{HostSeed, PlumeHostRandomStream};
    UniquePtr<PlumeSystemBatch> batch;
    PlumeSystemInstance* instance = nullptr;
};

// 인스턴스 데이터 자리다(포트 인스턴스 데이터 정렬 — PlumeParticleReadInstance.h 확인).
struct alignas(16) InstanceBlock {
    uint8 bytes[sizeof(PlumeParticleReadInstance)];
};

} // namespace

TEST(PlumeParticleRead_InitEntries) {
    InitScene scene;
    LiveCountAllocator counting(TestAllocator());
    // Other "a"는 대소문자를 무시해 A로 푼다.
    String name(TestAllocator());
    REQUIRE(name.TryAssign("a").IsOk());
    const PlumeParticleReadPortRuntime runtime(counting, PlumeEmitterBindingMode::Other,
                                               Move(name));
    InstanceBlock block{};
    REQUIRE(runtime.InitInstance(block.bytes, scene.Context(ReadSource)).IsOk());
    const auto& state = *reinterpret_cast<const PlumeParticleReadInstance*>(block.bytes);
    CHECK(state.entries.Size() == DistinctEntries);
    const PlumeParticleReadEntry* age = Find(state, names::GetFloatByIndex, AgeAttribute);
    const PlumeParticleReadEntry* lower = Find(state, names::GetFloatByIndex, AgeOtherCase);
    const PlumeParticleReadEntry* tag = Find(state, names::GetIntById, TagAttribute);
    const PlumeParticleReadEntry* count = Find(state, names::GetNumParticles, StringView());
    REQUIRE((age != nullptr && lower != nullptr && tag != nullptr && count != nullptr));
    CHECK(age != lower);
    // 대소문자만 다른 속성 값은 같은 열을 읽는다(layout 이름 찾기는 대소문자 무시).
    CHECK(age->column.kind == PlumeParticleReadColumnKind::Float);
    CHECK(lower->column.kind == age->column.kind);
    CHECK(lower->column.start == age->column.start);
    CHECK(tag->column.kind == PlumeParticleReadColumnKind::Int32);
    CHECK(tag->idStart >= 0);
    CHECK(count->column.kind == PlumeParticleReadColumnKind::None);
    for (const PlumeParticleReadEntry& entry : state.entries) {
        CHECK(entry.emitter == &scene.instance->Emitter(0));
    }

    // 결합은 속성 값 byte 그대로 항목을 찾는다.
    PlumeCompiledSpecifierData specifier(TestAllocator());
    REQUIRE(specifier.key.TryAssign(names::AttributeSpecifier).IsOk());
    REQUIRE(specifier.value.TryAssign(AgeOtherCase).IsOk());
    PlumePortBindInfo info;
    info.function = names::GetFloatByIndex;
    info.functionVersion = names::FunctionVersion;
    info.specifiers = Span<const PlumeCompiledSpecifierData>(&specifier, 1);
    // Get Float By Index: 입력 색인 하나, 출력 Valid·값 둘이다(9.16.2절).
    constexpr uint32 FloatByIndexInputs = 1;
    constexpr uint32 FloatByIndexOutputs = 2;
    info.inputCount = FloatByIndexInputs;
    info.outputCount = FloatByIndexOutputs;
    auto bound = runtime.Bind(info, block.bytes);
    REQUIRE(bound.IsOk());
    CHECK(bound.Value().userData == lower);
    runtime.DestroyInstance(block.bytes, scene.Context(ReadSource));
    CHECK(counting.Live() == 0);

    // 선언이 없는 근원은 아무것도 잡지 않는다.
    const int64 before = counting.Live();
    REQUIRE(runtime.InitInstance(block.bytes, scene.Context(EmptySource)).IsOk());
    CHECK(counting.Live() == before);
    CHECK(reinterpret_cast<const PlumeParticleReadInstance*>(block.bytes)->entries.IsEmpty());
    runtime.DestroyInstance(block.bytes, scene.Context(EmptySource));
}

TEST(PlumeParticleRead_InitOutOfMemory) {
    InitScene scene;
    test::NFailAllocator failing(TestAllocator());
    LiveCountAllocator counting(failing);
    // 항목 배열·속성 값 사본·찾을 이름(Particles. + 속성 값)이 모두 counting에서 온다.
    String name(TestAllocator());
    REQUIRE(name.TryAssign("A").IsOk());
    const PlumeParticleReadPortRuntime runtime(counting, PlumeEmitterBindingMode::Other,
                                               Move(name));
    InstanceBlock block{};
    const uint64 start = failing.Attempts();
    REQUIRE(runtime.InitInstance(block.bytes, scene.Context(ReadSource)).IsOk());
    const uint64 attempts = failing.Attempts() - start;
    // 항목 배열, 속성 값 사본 셋(Age·age·Tag)과 찾을 이름 셋이다(이름은 늘리며 다시 잡을 수 있다).
    constexpr uint64 MinimumAttempts = 7;
    CHECK(attempts >= MinimumAttempts);
    runtime.DestroyInstance(block.bytes, scene.Context(ReadSource));
    REQUIRE(counting.Live() == 0);
    // 할당마다 실패하게 하면 OutOfMemory로 끝나고 잡은 것이 남지 않는다(실패한 data에는
    // DestroyInstance를 부르지 않는다 — PlumePortRuntime 계약).
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        InstanceBlock failed{};
        // FailOnAttempt는 시도 수를 0부터 다시 센다(순번은 이번 InitInstance 안의 것이다).
        failing.FailOnAttempt(attempt);
        auto result = runtime.InitInstance(failed.bytes, scene.Context(ReadSource));
        failing.DisableFailure();
        CHECK((!result && result.Error() == ErrorCode::OutOfMemory));
        CHECK(counting.Live() == 0);
    }
}

} // namespace plume_particle_read_init_tests_file
