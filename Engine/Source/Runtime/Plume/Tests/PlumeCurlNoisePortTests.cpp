#include "PlumeCurlNoiseGoldens.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Plume/CurlNoisePort.generated.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumePortTargets.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/Test.h>

// PU8f1 curl noise 포트
// 시험이다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.7절): UE CPU 판을
// float32로 옮긴 모의(Tools/PlumeUeGraphImport/port_goldens.py)와 비트 대조(Golden), offset
// 비트(Offsets), 식 확인 — 발산·격자 경계 연속(Field), 결합 거절·같음·복사·서술·이름
// 예약(Functions).
namespace plume_curl_noise_port_tests_file {

using namespace rocks;
namespace golden = rocks::plume_curl_noise_goldens;

namespace {

constexpr uint64 CurlPackageId = 0x91F1;
constexpr uint32 Axes = golden::Axes;
constexpr StringView OtherFunction = "SampleSomethingElse";
constexpr uint32 OtherFunctionVersion = 1;
constexpr uint32 OtherSeed = 3;
constexpr uint64 FieldSeed = 0xC0A7'F1E1;
constexpr uint32 FieldPoints = 24;
constexpr float FieldRange = 40.0f;
// 중심 차분 간격이다(2^-6 — 정확한 float).
constexpr float DifferenceStep = 1.0f / 64.0f;
// 발산은 편미분 크기 합의 이 비율 + 바닥 아래여야 한다(차분 절단·반올림 오차 몫).
constexpr float DivergenceRatio = 0.05f;
constexpr float DivergenceFloor = 1.0e-3f;
// 면 양쪽 두 점(간격 2^-16)의 값 차이 상한이다(연속 — 꼭짓점이 바뀌어도 값은 이어진다).
constexpr float BoundaryStep = 1.0f / 65536.0f;
constexpr float BoundaryJump = 1.0e-2f;
// 점 (t ± δ, t, t)에서 v_i + (x + y + z) / 3 = 2t + O(δ)다. 2t가 정수면 Tet(격자 셀)가 바뀐다(격자
// 면). 2t가 정수가 아니면 같은 셀 안에서 F.x ≥ F.y 비교만 뒤집힌다(사면체 면).
constexpr float LatticeFaceCoordinates[] = {0.5f, -1.5f, 2.5f};
constexpr float TetrahedronFaceCoordinates[] = {1.0f / 3.0f, -2.0f / 3.0f, 5.0f / 3.0f};
// golden::Seeds 가운데 편집기 보통 값(12345)의 차례다.
constexpr usize TypicalSeedIndex = 2;
constexpr uint32 DifferenceRows = 6;

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

float FromBits(uint32 bits) noexcept {
    return platform::BitCast<float>(bits);
}

uint32 BitsOf(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

// golden 비트와 같은가(NaN은 NaN인지만 — payload·부호는 하드웨어 몫).
bool MatchesGolden(float value, uint32 expected) noexcept {
    const float wanted = FromBits(expected);
    if (wanted != wanted) {
        return value != value;
    }

    return BitsOf(value) == expected;
}

struct CurlScene {
    CurlScene() noexcept {
        ready = env.Ready() && RegisterPlumeTypes(env.modules).IsOk() &&
                RegisterPlumeTestFixturesTypes(env.modules).IsOk() && MakePackage();
    }

    ObjectRegistry& Registry() noexcept {
        return *env.source;
    }

    bool MakePackage() noexcept {
        ObjectRegistry& registry = Registry();
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(CurlPackageId),
                               PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        return true;
    }

    CurlNoisePort* New(StringView name, ObjectHandle& handle) noexcept {
        handle = asset_test::Make<Object>(Registry(), TypeIdOf<CurlNoisePort>(), package, name);
        return asset_test::Pointer<CurlNoisePort>(Registry(), handle);
    }

    asset_test::AssetEnv env;
    ObjectHandle package;
    RootRef<Package> packageRoot;
    bool ready = false;
};

PlumePortBindInfo SampleInfo() noexcept {
    PlumePortBindInfo info;
    info.function = "SampleNoiseField";
    info.functionVersion = 0;
    info.inputCount = Axes;
    info.outputCount = Axes;
    return info;
}

// SampleNoiseField를 부르는 VM 프로그램을 돌린다. points는 성분 열(points[axis * rows + row])이고,
// constantPoint면 행마다 constant 점(리터럴 셋)을 쓴다. out도 성분 열이다.
bool RunSample(const PlumeVmBoundExternal& bound, Span<const float> points, int32 rows,
               bool constantPoint, const float (&constant)[Axes], Array<float>& out) noexcept {
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{Axes, 0, 0}, {Axes, 0, 0}});
    const uint16 external = builder.AddExternal(0, "SampleNoiseField", Axes, Axes, 0);
    const uint16 inputs = builder.AddRegisters(Axes);
    const uint16 outputs = builder.AddRegisters(Axes);
    uint16 words[2 + 2 * Axes] = {external};
    for (uint16 axis = 0; axis < Axes; ++axis) {
        if (constantPoint) {
            words[1 + axis] = builder.LiteralFloat(constant[axis]);
        } else {
            builder.Emit(PlumeVmOp::InputDataFloat,
                         {dataSet, axis, static_cast<uint16>(inputs + axis)});
            words[1 + axis] = static_cast<uint16>(inputs + axis);
        }

        words[1 + Axes + axis] = static_cast<uint16>(outputs + axis);
    }

    builder.Emit(PlumeVmOp::ExternalFuncCall, Span<const uint16>(words, 1 + 2 * Axes));
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    for (uint16 axis = 0; axis < Axes; ++axis) {
        builder.Emit(PlumeVmOp::OutputDataFloat,
                     {dataSet, axis, static_cast<uint16>(outputs + axis)});
    }

    builder.Emit(PlumeVmOp::Done, {});
    Array<uint8> bytes(TestAllocator());
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return false;
    }

    out.Clear();
    if (!out.TryResize(static_cast<usize>(rows) * Axes)) {
        return false;
    }

    const float* inputColumns[Axes] = {};
    float* outputColumns[Axes] = {};
    for (uint32 axis = 0; axis < Axes; ++axis) {
        inputColumns[axis] = points.Data() + static_cast<usize>(axis) * rows;
        outputColumns[axis] = out.Data() + static_cast<usize>(axis) * rows;
    }

    PlumeVmDataSetBinding binding;
    binding.inputFloat = inputColumns;
    binding.inputRowCount = rows;
    binding.outputFloat = Span<float* const>(outputColumns, Axes);
    binding.outputCapacity = rows;
    PlumeVmExecuteArgs args;
    args.rowCount = rows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = Span<const PlumeVmBoundExternal>(&bound, 1);
    auto ran = ExecutePlumeVm(program, args);
    return ran && ran.Value().outputCount[0] == rows;
}

// port의 실행 객체를 만들어 결합하고 points를 표본한다(runtime은 bound가 쓰는 동안 살아 있다).
bool SamplePort(const CurlNoisePort& port, Span<const float> points, int32 rows,
                Array<float>& out) noexcept {
    auto runtime = port.MakeRuntime(PlumePortRuntimeSource{});
    if (!runtime) {
        return false;
    }

    auto bound = runtime.Value()->Bind(SampleInfo(), nullptr);
    const float unused[Axes] = {};
    return bound && RunSample(bound.Value(), points, rows, false, unused, out);
}

// golden 점들을 성분 열로 편다.
Array<float> GoldenColumns() noexcept {
    Array<float> columns(TestAllocator());
    if (!columns.TryResize(static_cast<usize>(golden::PointCount) * Axes)) {
        return columns;
    }

    for (uint32 point = 0; point < golden::PointCount; ++point) {
        for (uint32 axis = 0; axis < Axes; ++axis) {
            columns[axis * golden::PointCount + point] = FromBits(golden::Points[point][axis]);
        }
    }

    return columns;
}

} // namespace

TEST(PlumeCurlNoisePort_Golden) {
    CurlScene scene;
    REQUIRE(scene.ready);
    const Array<float> points = GoldenColumns();
    REQUIRE(points.Size() == static_cast<usize>(golden::PointCount) * Axes);
    const int32 rows = static_cast<int32>(golden::PointCount);
    Array<float> out(TestAllocator());
    ObjectHandle handle;
    CurlNoisePort* port = scene.New("Curl", handle);
    REQUIRE(port != nullptr);
    for (uint32 seedIndex = 0; seedIndex < golden::SeedCount; ++seedIndex) {
        port->seed = golden::Seeds[seedIndex];

        // 행마다 다른 점: 모의와 비트가 같다.
        REQUIRE(SamplePort(*port, points.View(), rows, out));
        for (uint32 point = 0; point < golden::PointCount; ++point) {
            for (uint32 axis = 0; axis < Axes; ++axis) {
                CHECK(MatchesGolden(out[axis * golden::PointCount + point],
                                    golden::Values[seedIndex][point][axis]));
            }
        }

        // 상수 점(리터럴 셋): 모든 행이 그 점의 golden이다.
        auto runtime = port->MakeRuntime(PlumePortRuntimeSource{});
        REQUIRE(runtime.IsOk());
        auto bound = runtime.Value()->Bind(SampleInfo(), nullptr);
        REQUIRE(bound.IsOk());
        constexpr uint32 ConstantPoint = 3;
        const float constant[Axes] = {FromBits(golden::Points[ConstantPoint][0]),
                                      FromBits(golden::Points[ConstantPoint][1]),
                                      FromBits(golden::Points[ConstantPoint][2])};
        REQUIRE(RunSample(bound.Value(), points.View(), rows, true, constant, out));
        for (int32 row = 0; row < rows; ++row) {
            for (uint32 axis = 0; axis < Axes; ++axis) {
                CHECK(MatchesGolden(out[axis * golden::PointCount + row],
                                    golden::Values[seedIndex][ConstantPoint][axis]));
            }
        }
    }
}

TEST(PlumeCurlNoisePort_Offsets) {
    // 점 = −offset이면 표본 점은 정확히 0이다(x + (−x) = +0). offset 비트가 모의와 같으면 seed와
    // 무관하게 값이 같고, 한 비트라도 다르면 0이 아닌 점을 표본한다.
    CurlScene scene;
    REQUIRE(scene.ready);
    constexpr int32 OneRow = 1;
    Array<float> first(TestAllocator());
    Array<float> out(TestAllocator());
    ObjectHandle handle;
    CurlNoisePort* port = scene.New("Curl", handle);
    REQUIRE(port != nullptr);
    for (uint32 seedIndex = 0; seedIndex < golden::SeedCount; ++seedIndex) {
        port->seed = golden::Seeds[seedIndex];
        float negated[Axes] = {};
        for (uint32 axis = 0; axis < Axes; ++axis) {
            negated[axis] = -FromBits(golden::Offsets[seedIndex][axis]);
        }

        REQUIRE(SamplePort(*port, Span<const float>(negated, Axes), OneRow, out));
        if (seedIndex == 0) {
            REQUIRE(first.TryAppend(out.View()).IsOk());
        } else {
            for (uint32 axis = 0; axis < Axes; ++axis) {
                CHECK(BitsOf(out[axis]) == BitsOf(first[axis]));
            }
        }

        // 바로 옆 점(offset + 1 ulp를 빼는 점)은 다른 값이다 — 위 단언이 비어 있지 않음.
        float nudged[Axes] = {negated[0], negated[1], negated[2]};
        nudged[0] = FromBits(BitsOf(nudged[0]) + 1u);
        Array<float> near(TestAllocator());
        REQUIRE(SamplePort(*port, Span<const float>(nudged, Axes), OneRow, near));
        CHECK((BitsOf(near[0]) != BitsOf(out[0]) || BitsOf(near[1]) != BitsOf(out[1]) ||
               BitsOf(near[2]) != BitsOf(out[2])));
    }
}

TEST(PlumeCurlNoisePort_Field) {
    CurlScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    CurlNoisePort* port = scene.New("Curl", handle);
    REQUIRE(port != nullptr);
    port->seed = golden::Seeds[TypicalSeedIndex];
    RandomStream random(FieldSeed);

    // 발산: 점마다 축 셋 ± 간격(여섯 행)을 한 번에 표본해 중심 차분으로 ∂vx/∂x + ∂vy/∂y + ∂vz/∂z.
    Array<float> out(TestAllocator());
    for (uint32 index = 0; index < FieldPoints; ++index) {
        const float center[Axes] = {random.NextFloatInRange(-FieldRange, FieldRange),
                                    random.NextFloatInRange(-FieldRange, FieldRange),
                                    random.NextFloatInRange(-FieldRange, FieldRange)};
        float columns[Axes * DifferenceRows] = {};
        for (uint32 row = 0; row < DifferenceRows; ++row) {
            const uint32 axis = row / 2;
            const float sign = row % 2 == 0 ? 1.0f : -1.0f;
            for (uint32 component = 0; component < Axes; ++component) {
                columns[component * DifferenceRows + row] =
                    center[component] + (component == axis ? sign * DifferenceStep : 0.0f);
            }
        }

        REQUIRE(SamplePort(*port, Span<const float>(columns, Axes * DifferenceRows),
                           static_cast<int32>(DifferenceRows), out));
        float divergence = 0.0f;
        float magnitude = 0.0f;
        for (uint32 axis = 0; axis < Axes; ++axis) {
            const float plus = out[axis * DifferenceRows + axis * 2];
            const float minus = out[axis * DifferenceRows + axis * 2 + 1];
            const float partial = (plus - minus) / (2.0f * DifferenceStep);
            divergence += partial;
            magnitude += math::Abs(partial);
        }

        CHECK(math::Abs(divergence) <= DivergenceRatio * magnitude + DivergenceFloor);
    }

    // 격자 면(Tet가 바뀌는 곳)과 사면체 면(같은 셀 안 꼭짓점 차례가 바뀌는 곳) 양쪽 두 점의 값이
    // 이어진다.
    for (const Span<const float> coordinates : {Span<const float>(LatticeFaceCoordinates),
                                                Span<const float>(TetrahedronFaceCoordinates)}) {
        for (const float t : coordinates) {
            const float below[Axes] = {t - BoundaryStep, t, t};
            const float above[Axes] = {t + BoundaryStep, t, t};
            float columns[Axes * 2] = {below[0], above[0], below[1], above[1], below[2], above[2]};
            constexpr int32 TwoRows = 2;
            REQUIRE(SamplePort(*port, Span<const float>(columns, Axes * 2), TwoRows, out));
            for (uint32 axis = 0; axis < Axes; ++axis) {
                CHECK(math::Abs(out[axis * 2] - out[axis * 2 + 1]) <= BoundaryJump);
            }
        }
    }
}

TEST(PlumeCurlNoisePort_GpuWords) {
    // GPU 값(08.28.5절): word 0–2는 seed offset bit이고 data는 더하지 않는다. word 수가 셋이
    // 아니면 InvalidArgument.
    CurlScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    CurlNoisePort* port = scene.New("GpuWords", handle);
    REQUIRE(port != nullptr);
    Array<uint32> data(TestAllocator());
    uint32 words[4] = {};
    for (uint32 seedIndex = 0; seedIndex < golden::SeedCount; ++seedIndex) {
        port->seed = golden::Seeds[seedIndex];
        auto seeded = port->MakeRuntime(PlumePortRuntimeSource{});
        REQUIRE(seeded.IsOk());
        REQUIRE(seeded.Value()->WriteGpuWords(nullptr, Span<uint32>(words, Axes), data).IsOk());
        for (uint32 axis = 0; axis < Axes; ++axis) {
            CHECK(words[axis] == golden::Offsets[seedIndex][axis]);
        }
    }

    CHECK(data.IsEmpty());
    auto runtime = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(runtime.IsOk());
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto refused = runtime.Value()->WriteGpuWords(nullptr, Span<uint32>(words, 4), data);
    CHECK((!refused && refused.Error() == ErrorCode::InvalidArgument));
    CHECK(logs.Count(LogLevel::Error,
                     "Plume curl noise port got {Count} GPU words instead of {Words}") == 1);
}

TEST(PlumeCurlNoisePort_Functions) {
    CurlScene scene;
    REQUIRE(scene.ready);
    ObjectHandle handle;
    CurlNoisePort* port = scene.New("Curl", handle);
    REQUIRE(port != nullptr);
    CHECK(port->seed == 0);

    // 결합 거절: 이름·판·specifier·입력 수·출력 수가 서술과 다르면 NotFound.
    auto runtime = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(runtime.IsOk());
    PlumePortBindInfo wrongName = SampleInfo();
    wrongName.function = OtherFunction;
    PlumePortBindInfo wrongVersion = SampleInfo();
    wrongVersion.functionVersion = OtherFunctionVersion;
    PlumeCompiledSpecifierData specifier(TestAllocator());
    PlumePortBindInfo withSpecifier = SampleInfo();
    withSpecifier.specifiers = Span<const PlumeCompiledSpecifierData>(&specifier, 1);
    PlumePortBindInfo fewerInputs = SampleInfo();
    fewerInputs.inputCount = Axes - 1;
    PlumePortBindInfo extraOutput = SampleInfo();
    extraOutput.outputCount = Axes + 1;
    for (const PlumePortBindInfo* info :
         {&wrongName, &wrongVersion, &withSpecifier, &fewerInputs, &extraOutput}) {
        auto bound = runtime.Value()->Bind(*info, nullptr);
        CHECK((!bound && bound.Error() == ErrorCode::NotFound));
    }

    // 같음은 seed만, 복사는 seed를 옮긴다(UE Equals·CopyToInternal).
    ObjectHandle otherHandle;
    CurlNoisePort* other = scene.New("Other", otherHandle);
    REQUIRE(other != nullptr);
    CHECK(port->Equals(*other));
    port->seed = OtherSeed;
    CHECK(!port->Equals(*other));
    ObjectRegistry& registry = scene.Registry();
    REQUIRE(PlumeCopyPort(registry, registry.OwnerAccess(), handle, otherHandle).IsOk());
    other = asset_test::Pointer<CurlNoisePort>(registry, otherHandle);
    REQUIRE(other != nullptr);
    CHECK(other->seed == OtherSeed);
    CHECK(port->Equals(*other));

    // 서술: 멤버 핀 NoiseField, 인스턴스 데이터 없음(공유 결합), 함수 하나(vec3 → vec3, 모든 역할).
    auto type = PlumeTypeRegistry::Find("CurlNoisePort");
    REQUIRE(type.IsOk());
    const PlumePortClassDesc* desc = PlumePortRegistry::Find(type.Value());
    REQUIRE(desc != nullptr);
    CHECK(desc->objectType == TypeIdOf<CurlNoisePort>());
    CHECK(desc->memberPinName == "NoiseField");
    CHECK(desc->instanceDataSize == 0);
    CHECK(desc->targets == (PlumePortTargets::Cpu | PlumePortTargets::Gpu));
    CHECK(desc->runtime == PlumePortRuntimeFlags::RefreshInPlace); // 9.13.5절
    REQUIRE(desc->functions.Size() == 1);
    const PlumePortFunction& function = desc->functions[0];
    CHECK(function.name == "SampleNoiseField");
    CHECK(function.version == 0);
    CHECK(function.targets == (PlumePortTargets::Cpu | PlumePortTargets::Gpu));
    // GPU 서술(08.28.3절): include 하나, word 셋(offset), HLSL 함수 하나.
    REQUIRE(desc->gpu != nullptr);
    CHECK(desc->gpu->include == "/Engine/Private/Plume/Ports/PlumeCurlNoisePort.rsh");
    CHECK(desc->gpu->words == 3);
    REQUIRE(desc->gpu->functions.Size() == 1);
    CHECK(desc->gpu->functions[0].name == "SampleNoiseField");
    CHECK(desc->gpu->functions[0].hlsl == "PlumeCurlNoisePort_SampleNoiseField");
    CHECK(function.roles == 0);
    CHECK(function.flags == PlumePortFunctionFlags::Member);
    REQUIRE((function.inputs.Size() == 1 && function.outputs.Size() == 1));
    CHECK(function.inputs[0].name == "XYZ");
    CHECK(function.outputs[0].name == "Value");
    for (const PlumePortArgument& argument : {function.inputs[0], function.outputs[0]}) {
        CHECK(argument.type == "vec3");
        auto argumentType = PlumeTypeRegistry::Find(argument.type);
        REQUIRE(argumentType.IsOk());
        CHECK(argumentType.Value().value <= PlumeTypes::BuiltinCount);
    }

    // 이름 예약: 대소문자를 바꾼 공개 등록은 AlreadyExists다(9.12.5절).
    CHECK(PlumeTypeRegistry::RegisterDataPort("curlnoiseport").Error() == ErrorCode::AlreadyExists);
}

} // namespace plume_curl_noise_port_tests_file
