#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <EnginePlume/StaticMeshPort.generated.h>
#include <EnginePlume/StaticMeshPort.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumePortArgumentDefault.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortCallUpgrade.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRoles.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/Test.h>

#include "../Private/StaticMeshPortInstanceData.h"
#include "../Private/StaticMeshPortNames.h"
#include "../Private/StaticMeshPortRuntime.h"
#include "EnginePlumeEffectFixture.h"

#include <string.h>

// PU8g3b StaticMeshPort 등록·판 올리기·결합·포트 객체 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md "등록·결합·판"): 서술 함수 79개의 UE 차례·판·flag·성분
// 수(UE 서명에서 옮긴 표 — 결합 테이블과 따로 적어 서로 대조한다), BaryCoord 기본값, 판 0 이름 표
// 열다섯과 GetMeshLocalToWorldInverseTransposed, 결합 어긋남, Equals·복사의 모든 칸, 로드 의존.
// 메시 함수 값은 EnginePlumeStaticMeshFunctionTests.cpp, 찾기·tick은
// EnginePlumeStaticMeshFindTests.cpp가 본다.
namespace engine_plume_static_mesh_port_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;
namespace names = rocks::static_mesh_port;

constexpr usize FunctionCount = 79;
constexpr uint32 OldVersion = 3;
constexpr uint32 NextVersion = 5;
constexpr StringView UnknownFunction = "GetInstanceIndex";
constexpr StringView VertexColorFilter = "RandomTriCoordUsingVertexColorFilter";
constexpr StringView DeprecatedVertexColorFilter = "DeprecatedRandomTriCoordUsingVertexColorFilter";
constexpr StringView FunctionKeyPrefix = "Plume.StaticMeshPort.";

// 서술 함수 하나의 기대 모양이다: UE 서명 성분 수(입력·출력)와 flag 종류.
enum class Kind : uint8 {
    Plain,
    Random,
    Deprecated,
    Serial,
};

struct ExpectedFunction {
    StringView name;
    uint32 inputs = 0;
    uint32 outputs = 0;
    Kind kind = Kind::Plain;
};

// UE GetFunctionsInternal 차례다(NiagaraDataInterfaceStaticMesh.cpp 1940–2503 — UV 찾기 셋은
// SetInstanceIndex 뒤, UE GetUVMappingFunctions).
// 성분: int·bool 1, RandInfo 3, BaryCoord·vec3·position 3, color·quat 4, matrix 16, 표면 15(위치·
// 속도·법선·bitangent·tangent), 소켓 13(위치·회전·크기·속도), bounds 15·18.
constexpr ExpectedFunction ExpectedFunctions[FunctionCount] = {
    {names::IsValidVertex, 1, 1, Kind::Plain},
    {names::RandomVertex, 3, 1, Kind::Random},
    {names::GetVertexCount, 0, 1, Kind::Plain},
    {names::GetVertex, 1, 15, Kind::Plain},
    {names::GetVertexWS, 1, 15, Kind::Plain},
    {names::GetVertexWSInterpolated, 2, 15, Kind::Plain},
    {names::GetVertexColor, 1, 4, Kind::Plain},
    {names::GetVertexUV, 2, 2, Kind::Plain},
    {names::IsValidTriangle, 1, 1, Kind::Plain},
    {names::RandomTriangle, 3, 4, Kind::Random},
    {names::GetTriangleCount, 0, 1, Kind::Plain},
    {names::IsValidFilteredTriangle, 1, 1, Kind::Plain},
    {names::RandomFilteredTriangle, 3, 4, Kind::Random},
    {names::GetFilteredTriangleCount, 0, 1, Kind::Plain},
    {names::GetFilteredTriangleAt, 1, 1, Kind::Plain},
    {names::IsValidUnfilteredTriangle, 1, 1, Kind::Plain},
    {names::RandomUnfilteredTriangle, 3, 4, Kind::Random},
    {names::GetUnfilteredTriangleCount, 0, 1, Kind::Plain},
    {names::GetUnfilteredTriangleAt, 1, 1, Kind::Plain},
    {names::GetTriangle, 4, 15, Kind::Plain},
    {names::GetTriangleWS, 4, 15, Kind::Plain},
    {names::GetTriangleWSInterpolated, 5, 15, Kind::Plain},
    {names::GetTriangleColor, 4, 4, Kind::Plain},
    {names::GetTriangleUV, 5, 2, Kind::Plain},
    {names::GetTriangleIndices, 1, 3, Kind::Plain},
    {names::GetSocketCount, 0, 1, Kind::Plain},
    {names::GetFilteredSocketCount, 0, 1, Kind::Plain},
    {names::GetUnfilteredSocketCount, 0, 1, Kind::Plain},
    {names::RandomSocket, 3, 1, Kind::Random},
    {names::RandomFilteredSocket, 3, 1, Kind::Random},
    {names::RandomUnfilteredSocket, 3, 1, Kind::Random},
    {names::GetSocketTransform, 1, 13, Kind::Plain},
    {names::GetSocketTransformWS, 1, 13, Kind::Plain},
    {names::GetSocketTransformWSInterpolated, 2, 13, Kind::Plain},
    {names::GetFilteredSocketTransform, 1, 13, Kind::Plain},
    {names::GetFilteredSocketTransformWS, 1, 13, Kind::Plain},
    {names::GetFilteredSocketTransformWSInterpolated, 2, 13, Kind::Plain},
    {names::GetUnfilteredSocketTransform, 1, 13, Kind::Plain},
    {names::GetUnfilteredSocketTransformWS, 1, 13, Kind::Plain},
    {names::GetUnfilteredSocketTransformWSInterpolated, 2, 13, Kind::Plain},
    {names::GetFilteredSocket, 1, 1, Kind::Plain},
    {names::GetUnfilteredSocket, 1, 1, Kind::Plain},
    {names::IsValidSection, 1, 1, Kind::Plain},
    {names::GetSectionTriangleCount, 1, 1, Kind::Plain},
    {names::RandomSectionTriangle, 4, 4, Kind::Random},
    {names::GetSectionTriangleAt, 2, 1, Kind::Plain},
    {names::GetFilteredSectionAt, 1, 1, Kind::Plain},
    {names::GetUnfilteredSectionAt, 1, 1, Kind::Plain},
    {names::GetSectionCount, 0, 1, Kind::Plain},
    {names::GetFilteredSectionCount, 0, 1, Kind::Plain},
    {names::GetUnfilteredSectionCount, 0, 1, Kind::Plain},
    {names::RandomSection, 3, 1, Kind::Random},
    {names::RandomFilteredSection, 3, 1, Kind::Random},
    {names::RandomUnfilteredSection, 3, 1, Kind::Random},
    {names::IsValid, 0, 1, Kind::Plain},
    {names::GetPreSkinnedLocalBounds, 0, 15, Kind::Plain},
    {names::GetMeshBounds, 0, 18, Kind::Plain},
    {names::GetMeshBoundsWS, 0, 18, Kind::Plain},
    {names::GetLocalToWorld, 0, 16, Kind::Plain},
    {names::GetLocalToWorldInverseTransposed, 0, 16, Kind::Plain},
    {names::GetWorldVelocity, 0, 3, Kind::Plain},
    {names::SetInstanceIndex, 1, 0, Kind::Serial},
    {names::GetTriangleCoordAtUV, 4, 5, Kind::Plain},
    {names::GetTriangleCoordInAabb, 5, 5, Kind::Plain},
    {names::BuildUvMapping, 1, 0, Kind::Serial},
    {names::DeprecatedGetTriColor, 4, 4, Kind::Deprecated},
    {names::DeprecatedGetTriUV, 5, 2, Kind::Deprecated},
    {names::DeprecatedRandomSection, 0, 1, Kind::Deprecated},
    {names::DeprecatedRandomTriCoord, 0, 4, Kind::Deprecated},
    {names::DeprecatedRandomTriCoordOnSection, 1, 4, Kind::Deprecated},
    {names::DeprecatedGetVertexPosition, 1, 3, Kind::Deprecated},
    {names::DeprecatedGetVertexPositionWS, 1, 3, Kind::Deprecated},
    {names::DeprecatedGetTriPosition, 4, 3, Kind::Deprecated},
    {names::DeprecatedGetTriPositionWS, 4, 3, Kind::Deprecated},
    {names::DeprecatedGetTriPositionAndVelocityWS, 4, 6, Kind::Deprecated},
    {names::DeprecatedGetTriTangents, 4, 9, Kind::Deprecated},
    {names::DeprecatedGetTriTangentsWS, 4, 9, Kind::Deprecated},
    {names::DeprecatedGetTriNormal, 4, 3, Kind::Deprecated},
    {names::DeprecatedGetTriNormalWS, 4, 3, Kind::Deprecated},
};

struct Rename {
    StringView from;
    StringView to;
};

// UE 판 0 이름 표(NiagaraDataInterfaceStaticMesh.cpp 2560–2580)다. VC 필터 이름은 뺐다(9.20.3절).
constexpr Rename VersionZeroRenames[] = {
    {"RandomSection", names::DeprecatedRandomSection},
    {"RandomTriCoord", names::DeprecatedRandomTriCoord},
    {"RandomTriCoordOnSection", names::DeprecatedRandomTriCoordOnSection},
    {"GetVertexPosition", names::DeprecatedGetVertexPosition},
    {"GetVertexPositionWS", names::DeprecatedGetVertexPositionWS},
    {"GetTriPosition", names::DeprecatedGetTriPosition},
    {"GetTriPositionWS", names::DeprecatedGetTriPositionWS},
    {"GetTriNormal", names::DeprecatedGetTriNormal},
    {"GetTriNormalWS", names::DeprecatedGetTriNormalWS},
    {"GetTriTangents", names::DeprecatedGetTriTangents},
    {"GetTriTangentsWS", names::DeprecatedGetTriTangentsWS},
    {"GetTriColor", names::DeprecatedGetTriColor},
    {"GetTriUV", names::DeprecatedGetTriUV},
    {"GetTriPositionAndVelocityWS", names::DeprecatedGetTriPositionAndVelocityWS},
    {"GetMeshLocalToWorldInverseTransposed", names::GetLocalToWorldInverseTransposed},
};

Allocator& TestPortAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

const PlumePortClassDesc* StaticMeshDesc(PlumeTypeId& type) noexcept {
    plume_hand_test::Need(RegisterEnginePlumePorts().IsOk(),
                          "Plume engine ports were not registered");
    auto found = PlumeTypeRegistry::Find(names::Type);
    plume_hand_test::Need(static_cast<bool>(found), "StaticMeshPort type is missing");
    type = found.Value();
    return PlumePortRegistry::Find(type);
}

// 인자 목록의 VM 성분 수다(타입 layout의 float·int 칸 수 합). 모르는 타입이면 Fatal 대신 큰 값.
uint32 Components(Span<const PlumePortArgument> arguments) noexcept {
    uint32 total = 0;
    for (const PlumePortArgument& argument : arguments) {
        auto type = PlumeTypeRegistry::Find(argument.type);
        const PlumeTypeLayout* layout = type ? PlumeTypeRegistry::Layout(type.Value()) : nullptr;
        if (layout == nullptr) {
            return 1000;
        }

        total += static_cast<uint32>(layout->floatOffsets.Size() + layout->int32Offsets.Size());
    }

    return total;
}

PlumePortFunctionFlags FlagsOf(Kind kind) noexcept {
    switch (kind) {
    case Kind::Random:
        return PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter;
    case Kind::Deprecated:
        return PlumePortFunctionFlags::Member | PlumePortFunctionFlags::SoftDeprecated;
    case Kind::Serial:
        return PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresExecPin |
               PlumePortFunctionFlags::RequiresSerial;
    case Kind::Plain:
        break;
    }

    return PlumePortFunctionFlags::Member;
}

uint32 FloatBits(float value) noexcept {
    uint32 bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

// 등록: 타입·객체 class 대응, 서술 칸, 함수 79개의 차례·판·대상·flag·설명 key·성분 수(UE 서명),
// 단계(BuildUvMapping만 시스템 단계), BaryCoord 기본값 1/3, UV 찾기 Enabled 참·Tolerance 1e−4,
// Filtered·Unfiltered 유효 함수 입력 이름 Index.
TEST(EnginePlumeStaticMeshPort_Registration) {
    PlumeTypeId type;
    const PlumePortClassDesc* desc = StaticMeshDesc(type);
    REQUIRE(desc != nullptr);
    auto byObject = PlumePortRegistry::FindByObjectType(TypeIdOf<StaticMeshPort>());
    REQUIRE(byObject);
    CHECK(byObject.Value() == type);
    CHECK(desc->memberPinName == names::MemberPin);
    CHECK(desc->instanceDataSize == sizeof(StaticMeshPortInstanceData));
    CHECK(desc->targets == PlumePortTargets::Cpu);
    CHECK(desc->runtime ==
          (PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::RefreshInPlace));
    CHECK(desc->classFlags == PlumePortClassFlags::None);
    REQUIRE(desc->upgrade != nullptr);
    REQUIRE(desc->functions.Size() == FunctionCount);

    for (usize index = 0; index < FunctionCount; ++index) {
        const PlumePortFunction& function = desc->functions[index];
        const ExpectedFunction& expected = ExpectedFunctions[index];
        CHECK(function.name == expected.name);
        CHECK(function.version == names::FunctionVersion);
        CHECK(function.targets == PlumePortTargets::Cpu);
        CHECK(function.specifiers.IsEmpty());
        CHECK(function.flags == FlagsOf(expected.kind));
        CHECK(function.description.key.StartsWith(FunctionKeyPrefix));
        CHECK(function.description.key.EndsWith(function.name));
        CHECK(!function.description.source.IsEmpty());
        CHECK(Components(function.inputs) == expected.inputs);
        CHECK(Components(function.outputs) == expected.outputs);
        const uint32 systemRoles = PlumePortRoleBit(PlumeScriptRole::SystemSpawn) |
                                   PlumePortRoleBit(PlumeScriptRole::SystemUpdate);
        CHECK(function.roles == (function.name == names::BuildUvMapping ? systemRoles : 0u));
    }

    // UV 찾기 기본값: Enabled 참(저장 값 1), Tolerance 1e−4(UE KINDA_SMALL_NUMBER).
    uint32 uvDefaults = 0;
    for (const PlumePortFunction& function : desc->functions) {
        for (const PlumePortArgument& input : function.inputs) {
            if (input.name == "Enabled") {
                REQUIRE(input.defaultInts.Size() == 1);
                CHECK(input.defaultInts[0] == 1);
                ++uvDefaults;
            } else if (input.name == "Tolerance") {
                REQUIRE(input.defaultFloats.Size() == 1);
                CHECK(FloatBits(input.defaultFloats[0]) == FloatBits(1.0e-4f));
                ++uvDefaults;
            }
        }
    }

    CHECK(uvDefaults == 3);

    // BaryCoord 입력 기본값은 UE 서명의 FVector3f(1/3)이다(float bit 그대로).
    const uint32 third = FloatBits(1.0f / 3.0f);
    uint32 baryInputs = 0;
    for (const PlumePortFunction& function : desc->functions) {
        for (const PlumePortArgument& input : function.inputs) {
            if (input.name != "BaryCoord") {
                continue;
            }

            auto inputType = PlumeTypeRegistry::Find(input.type);
            REQUIRE(inputType);
            Array<uint8> bytes(TestPortAllocator());
            REQUIRE(PlumePortArgumentDefaultBytes(input, inputType.Value(), bytes));
            REQUIRE(bytes.Size() == 3 * sizeof(uint32));
            for (usize component = 0; component < 3; ++component) {
                uint32 bits = 0;
                memcpy(&bits, bytes.Data() + component * sizeof(uint32), sizeof(bits));
                CHECK(bits == third);
            }

            ++baryInputs;
        }
    }

    // GetTriangle·WS·WSInterpolated·Color·UV 다섯이다(옛 함수는 Coord 하나).
    CHECK(baryInputs == 5);

    for (const PlumePortFunction& function : desc->functions) {
        if (function.name == names::IsValidFilteredTriangle ||
            function.name == names::IsValidUnfilteredTriangle) {
            REQUIRE(function.inputs.Size() == 1);
            CHECK(function.inputs[0].name == "Index");
        }
    }
}

// 판 올리기: 판 0 이름 표 열다섯은 renamedTo, VC 필터 이름은 바꾸지 않음(판만 올림), 판 1–3과
// 모르는 이름은 참(이름 그대로), 판 4·5는 거짓. 핀 rename·specifier는 쓰지 않는다. 지금 이름
// 가운데 RandomSection만 판 0 표에도 있어 판 0이면 DeprecatedRandomSection이 된다(UE
// UpgradeFunctionCall 2561과 같다 — 판 0 그래프의 RandomSection은 옛 함수다).
TEST(EnginePlumeStaticMeshPort_Upgrade) {
    PlumeTypeId type;
    const PlumePortClassDesc* desc = StaticMeshDesc(type);
    REQUIRE(desc != nullptr);
    Array<PlumePortSpecifierValue> specifiers(TestPortAllocator());
    NamePool pool(TestPortAllocator());
    REQUIRE(pool.Initialize());

    for (const Rename& rename : VersionZeroRenames) {
        PlumePortCallUpgrade edit(TestPortAllocator(), specifiers, pool);
        auto upgraded = desc->upgrade(rename.from, 0, edit);
        REQUIRE(upgraded);
        CHECK(upgraded.Value());
        CHECK(edit.renamedTo == rename.to);
        CHECK(edit.renames.IsEmpty());

        // 판 1부터는 표를 쓰지 않는다.
        PlumePortCallUpgrade later(TestPortAllocator(), specifiers, pool);
        auto refactored = desc->upgrade(rename.from, names::RefactoredVersion, later);
        REQUIRE(refactored);
        CHECK(refactored.Value());
        CHECK(later.renamedTo.IsEmpty());
    }

    for (const StringView name : {VertexColorFilter, UnknownFunction}) {
        PlumePortCallUpgrade edit(TestPortAllocator(), specifiers, pool);
        auto upgraded = desc->upgrade(name, 0, edit);
        REQUIRE(upgraded);
        CHECK(upgraded.Value());
        CHECK(edit.renamedTo.IsEmpty());
    }

    for (const PlumePortFunction& function : desc->functions) {
        for (uint32 version = 0; version <= NextVersion; ++version) {
            PlumePortCallUpgrade edit(TestPortAllocator(), specifiers, pool);
            auto upgraded = desc->upgrade(function.name, version, edit);
            REQUIRE(upgraded);
            CHECK(upgraded.Value() == (version < names::FunctionVersion));
            StringView expected;
            if (version < names::RefactoredVersion) {
                for (const Rename& rename : VersionZeroRenames) {
                    if (rename.from == function.name) {
                        expected = rename.to;
                    }
                }
            }

            CHECK(edit.renamedTo == expected);
            CHECK(edit.renames.IsEmpty());
        }
    }

    CHECK(specifiers.IsEmpty());
}

// 결합: 서술 함수마다 서술 성분 수로 되고, 성분·판·specifier가 어긋나면 NotFound다. 모르는
// 이름과 서술에 없는 VC 필터 이름도 NotFound다.
TEST(EnginePlumeStaticMeshPort_Bind) {
    PlumeTypeId type;
    const PlumePortClassDesc* desc = StaticMeshDesc(type);
    REQUIRE(desc != nullptr);
    StaticMeshPortSettings settings(TestPortAllocator());
    const StaticMeshPortRuntime runtime(TestPortAllocator(), Move(settings));
    alignas(16) uint8 storage[sizeof(StaticMeshPortInstanceData)] = {};
    const auto bind = [&](StringView function, uint32 inputs, uint32 outputs,
                          uint32 version = names::FunctionVersion,
                          Span<const PlumeCompiledSpecifierData> specifiers = {}) noexcept {
        PlumePortBindInfo info;
        info.function = function;
        info.functionVersion = version;
        info.specifiers = specifiers;
        info.inputCount = inputs;
        info.outputCount = outputs;
        return runtime.Bind(info, storage);
    };
    const auto notFound = [](const Result<PlumeVmBoundExternal>& bound) noexcept {
        return !bound && bound.Error() == ErrorCode::NotFound;
    };

    PlumeCompiledSpecifierData specifier(TestPortAllocator());
    REQUIRE((specifier.key.TryAppend("Other") && specifier.value.TryAppend("Value")));
    for (const PlumePortFunction& function : desc->functions) {
        const uint32 inputs = Components(function.inputs);
        const uint32 outputs = Components(function.outputs);
        auto bound = bind(function.name, inputs, outputs);
        REQUIRE(bound);
        CHECK(bound.Value().function != nullptr);
        CHECK(bound.Value().userData == storage);
        CHECK(notFound(bind(function.name, inputs + 1, outputs)));
        CHECK(notFound(bind(function.name, inputs, outputs + 1)));
        CHECK(notFound(bind(function.name, inputs, outputs, OldVersion)));
        CHECK(notFound(bind(function.name, inputs, outputs, NextVersion)));
        CHECK(notFound(bind(function.name, inputs, outputs, names::FunctionVersion,
                            Span<const PlumeCompiledSpecifierData>(&specifier, 1))));
    }

    CHECK(notFound(bind(UnknownFunction, 0, 1)));
    CHECK(notFound(bind(DeprecatedVertexColorFilter, 4, 4)));
    CHECK(notFound(bind(VertexColorFilter, 0, 4)));
}

// 포트 객체: 기본값(UE 기본값), 칸 하나씩 바꾸면 같지 않음, 복사(같은 Registry·원천 컴포넌트
// 포함) 뒤 같음, 실행 객체 만들기.
TEST(EnginePlumeStaticMeshPort_Object) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    ObjectRegistry& registry = fixture.world->Objects();
    auto first =
        registry.NewObject<StaticMeshPort>(fixture.world->Access(), TypeIdOf<StaticMeshPort>());
    auto second =
        registry.NewObject<StaticMeshPort>(fixture.world->Access(), TypeIdOf<StaticMeshPort>());
    REQUIRE((first && second));
    RootRef<StaticMeshPort> firstRoot = Move(first.Value());
    RootRef<StaticMeshPort> secondRoot = Move(second.Value());
    const auto portOf = [&](ObjectHandle handle) noexcept -> StaticMeshPort* {
        auto writable = registry.ResolveForWrite<StaticMeshPort>(fixture.world->Access(), handle);
        if (!writable) {
            return nullptr;
        }

        auto pointer = writable.Value().Get();
        return pointer ? pointer.Value() : nullptr;
    };

    StaticMeshPort* port = portOf(firstRoot.Handle());
    StaticMeshPort* other = portOf(secondRoot.Handle());
    REQUIRE((port != nullptr && other != nullptr));
    CHECK(port->sourceMode == PlumeStaticMeshSourceMode::Default);
    CHECK(port->defaultMesh.IsNull());
    CHECK(port->sourceActor.IsNull());
    CHECK(port->sectionFilter.allowedMaterialSlots.IsEmpty());
    CHECK(port->captureTransformsPerFrame);
    CHECK(!port->usePhysicsBodyVelocity);
    CHECK(!port->allowSamplingFromStreamingLods);
    CHECK(port->lodIndex == 0);
    CHECK(port->lodIndexUserParameter.name.IsNone());
    CHECK(port->meshParameterBinding.name.IsNone());
    CHECK(port->instanceIndex == -1);
    CHECK(port->filteredSockets.IsEmpty());
    CHECK(port->SourceComponent().IsNull());
    CHECK(port->Equals(*other));

    auto socketName = registry.Names()->TryIntern("Muzzle");
    auto parameterName = registry.Names()->TryIntern("User.Lod");
    REQUIRE((socketName && parameterName));
    const ObjectHandle component = secondRoot.Handle();
    const AssetId meshAsset{Guid{0x5354415449434d45ull, 7}};

    // 칸 하나를 바꾸면 같지 않다. 바꾼 칸은 다음 칸 검사 전에 복사로 맞춘다.
    using Change = void (*)(StaticMeshPort&, Name, Name, ObjectHandle, AssetId);
    const Change changes[] = {
        [](StaticMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.sourceMode = PlumeStaticMeshSourceMode::AttachParent;
        },
        [](StaticMeshPort& value, Name, Name, ObjectHandle, AssetId asset) noexcept {
            plume_hand_test::Need(value.defaultMesh.TryAssign(asset, StringView()).IsOk(),
                                  "default mesh was not set");
        },
#if ROCKS_WITH_EDITOR_DATA
        [](StaticMeshPort& value, Name, Name, ObjectHandle, AssetId asset) noexcept {
            plume_hand_test::Need(value.previewMesh.TryAssign(asset, "Lod").IsOk(),
                                  "preview mesh was not set");
        },
#endif
        [](StaticMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.sourceActor.entity = Guid{0x41435430ull, 1};
        },
        [](StaticMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            plume_hand_test::Need(value.sectionFilter.allowedMaterialSlots.TryPushBack(2).IsOk(),
                                  "material slot was not added");
        },
        [](StaticMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.captureTransformsPerFrame = false;
        },
        [](StaticMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.usePhysicsBodyVelocity = true;
        },
        [](StaticMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.allowSamplingFromStreamingLods = true;
        },
        [](StaticMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.lodIndex = -1;
        },
        [](StaticMeshPort& value, Name, Name parameter, ObjectHandle, AssetId) noexcept {
            value.lodIndexUserParameter.name = parameter;
        },
        [](StaticMeshPort& value, Name, Name parameter, ObjectHandle, AssetId) noexcept {
            value.meshParameterBinding.name = parameter;
        },
        [](StaticMeshPort& value, Name, Name, ObjectHandle, AssetId) noexcept {
            value.instanceIndex = 4;
        },
        [](StaticMeshPort& value, Name socket, Name, ObjectHandle, AssetId) noexcept {
            plume_hand_test::Need(value.filteredSockets.TryPushBack(socket).IsOk(),
                                  "socket was not added");
        },
        [](StaticMeshPort& value, Name, Name, ObjectHandle source, AssetId) noexcept {
            value.SetSourceComponent(source);
        },
    };

    for (const Change change : changes) {
        port = portOf(firstRoot.Handle());
        REQUIRE(port != nullptr);
        change(*port, socketName.Value(), parameterName.Value(), component, meshAsset);
        other = portOf(secondRoot.Handle());
        REQUIRE(other != nullptr);
        CHECK(!port->Equals(*other));
        CHECK(!other->Equals(*port));
        REQUIRE(PlumeCopyPort(registry, fixture.world->Access(), firstRoot.Handle(),
                              secondRoot.Handle()));
        port = portOf(firstRoot.Handle());
        other = portOf(secondRoot.Handle());
        REQUIRE((port != nullptr && other != nullptr));
        CHECK(port->Equals(*other));
    }

    // 복사한 값이 모두 남았다.
    other = portOf(secondRoot.Handle());
    REQUIRE(other != nullptr);
    CHECK(other->sourceMode == PlumeStaticMeshSourceMode::AttachParent);
    CHECK(other->defaultMesh.asset == meshAsset);
    CHECK(other->sectionFilter.allowedMaterialSlots.Size() == 1);
    CHECK(other->filteredSockets.Size() == 1);
    CHECK(other->instanceIndex == 4);
    CHECK(other->SourceComponent() == component);

    PlumePortRuntimeSource source;
    source.registry = &registry;
    auto made = other->MakeRuntime(source);
    REQUIRE(made);
    CHECK(made.Value() != nullptr);
    // 이름 칸을 읽을 Registry가 없으면 InvalidArgument다.
    auto withoutNames = other->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(!withoutNames);
    CHECK(withoutNames.Error() == ErrorCode::InvalidArgument);
}

// 로드 의존: Default·DefaultMeshOnly이고 기본 메시가 있을 때만 그 메시 하나(경로 그대로)다. 다른
// 세 모드·빈 기본 메시·미리보기 메시는 내지 않는다.
TEST(EnginePlumeStaticMeshPort_LoadDependencies) {
    StaticMeshPort port(TestPortAllocator());
    const AssetId meshAsset{Guid{0x5354415449434d45ull, 9}};
    Array<SoftObjectRef<Object>> out(TestPortAllocator());
    REQUIRE(port.CollectLoadDependencies(out));
    CHECK(out.IsEmpty());
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(port.previewMesh.TryAssign(meshAsset, StringView()));
    REQUIRE(port.CollectLoadDependencies(out));
    CHECK(out.IsEmpty());
#endif
    REQUIRE(port.defaultMesh.TryAssign(meshAsset, "Body"));
    const PlumeStaticMeshSourceMode modes[] = {
        PlumeStaticMeshSourceMode::Default, PlumeStaticMeshSourceMode::Source,
        PlumeStaticMeshSourceMode::AttachParent, PlumeStaticMeshSourceMode::DefaultMeshOnly,
        PlumeStaticMeshSourceMode::MeshParameterBinding};
    for (const PlumeStaticMeshSourceMode mode : modes) {
        out.Clear();
        port.sourceMode = mode;
        REQUIRE(port.CollectLoadDependencies(out));
        const bool usesDefault = mode == PlumeStaticMeshSourceMode::Default ||
                                 mode == PlumeStaticMeshSourceMode::DefaultMeshOnly;
        REQUIRE(out.Size() == (usesDefault ? 1u : 0u));
        if (usesDefault) {
            CHECK(out[0].asset == meshAsset);
            CHECK(out[0].objectPath.View() == "Body");
        }
    }
}

} // namespace engine_plume_static_mesh_port_tests_file
