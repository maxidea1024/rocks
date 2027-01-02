#include "PlumeCurveTestCurves.h"
#include "PlumeCurveUeReference.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Curves/TangentCurve.h>
#include <Meta/TypeSchema.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <Platform/Memory.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <Plume/ColorCurvePort.generated.h>
#include <Plume/CurvePort.generated.h>
#include <Plume/CurvePortBase.generated.h>
#include <Plume/PlumeCollectPortIssues.h>
#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeCurveIssueKind.h>
#include <Plume/PlumeCurveLut.h>
#include <Plume/PlumeCurveLutBake.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeGpuKernelPort.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortCopyTarget.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>
#include <Plume/PlumePortIssueKindDesc.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/Vector2CurvePort.generated.h>
#include <Plume/Vector4CurvePort.generated.h>
#include <Plume/VectorCurvePort.generated.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeVm/PlumeVmExecution.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// PU8e1 커브 포트 시험이다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.12절):
// 포트 함수를 VM으로 불러 참조와 비트 대조(Functions), 같음 칸 집합과 source hash(EqualsAndHash),
// 복사본 굽기·저장 LUT 사용·할당 실패(CopyAndRuntime), 엔진 포트 등록·이름 예약·동시
// 찾기(Registration).
namespace plume_curve_port_tests_file {

using namespace rocks;
namespace ue = rocks::test::ue58plumecurve;
using plume_compiler_test::PlumeCompilerTestLogs;

namespace {

constexpr uint64 CurvePackageId = 0x91E1;
constexpr uint64 FunctionSeed = 0xC0A7'F001;
constexpr uint32 FunctionRows = 37;
constexpr float RowTimeStart = -4.0f;
constexpr float RowTimeStep = 0.25f;
constexpr float ConstantTime = 0.375f;
constexpr uint32 QuietNaNBits = 0x7FC00000u;
constexpr uint32 InfinityBits = 0x7F800000u;
const float QuietNaN = platform::BitCast<float>(QuietNaNBits);
const float Infinity = platform::BitCast<float>(InfinityBits);
// 같음 시험이 시작 값으로 두는 override 아닌 임계값이다(override를 켜면 실효 임계값이 바뀐다).
constexpr float StartThreshold = 0.25f;
constexpr float FixedDefaultValue = 2.5f;
constexpr float OtherThreshold = 0.5f;
constexpr float KeyTimeNudge = 0.125f;
constexpr float KeyValueNudge = 0.5f;
constexpr float NewKeyGap = 1.0f;
constexpr float PlantedOffset = 100.0f;
constexpr float NotIntegerSamples = 1.5f;
constexpr uint64 WrongHash = 0x5151;
constexpr StringView OtherExposedName = "Other Curve";
constexpr StringView OtherFunction = "SampleSomethingElse";
constexpr uint32 OtherFunctionVersion = 1;
constexpr uint32 ConcurrentFinders = 4;
// 변조 사본 이름이다(원본 아래, 변조 하나에 하나).
constexpr StringView MutationNames[] = {
    "Mutated00", "Mutated01", "Mutated02", "Mutated03", "Mutated04", "Mutated05", "Mutated06",
    "Mutated07", "Mutated08", "Mutated09", "Mutated10", "Mutated11", "Mutated12", "Mutated13",
    "Mutated14", "Mutated15", "Mutated16", "Mutated17", "Mutated18", "Mutated19"};

// 엔진 포트 다섯의 golden이다(UE 글자 — 9.11.2절 테이블).
struct PortGolden {
    StringView type;
    StringView function;
    StringView memberPin;
    StringView output;
    StringView exposedName;
    uint32 components;
};

constexpr PortGolden Goldens[] = {
    {"CurvePort", "SampleCurve", "Curve", "float", "Float Curve", 1},
    {"Vector2CurvePort", "SampleVector2DCurve", "Vector2DCurve", "vec2", "Vector2 Curve", 2},
    {"VectorCurvePort", "SampleVectorCurve", "VectorCurve", "vec3", "Vector3 Curve", 3},
    {"Vector4CurvePort", "SampleColorCurve", "Vector4Curve", "color", "Vector4 Curve", 4},
    {"ColorCurvePort", "SampleColorCurve", "ColorCurve", "color", "Color Curve", 4},
};
constexpr usize PortKinds = sizeof(Goldens) / sizeof(Goldens[0]);

TypeId KindType(usize kind) noexcept {
    const TypeId types[PortKinds] = {TypeIdOf<CurvePort>(), TypeIdOf<Vector2CurvePort>(),
                                     TypeIdOf<VectorCurvePort>(), TypeIdOf<Vector4CurvePort>(),
                                     TypeIdOf<ColorCurvePort>()};
    return types[kind];
}

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

bool SameBits(float left, float right) noexcept {
    return platform::BitCast<uint32>(left) == platform::BitCast<uint32>(right);
}

bool IsNaN(float value) noexcept {
    return value != value;
}

// 패키지 하나에 포트 객체를 만드는 장면이다.
struct CurveScene {
    CurveScene() noexcept {
        ready = env.Ready() && RegisterPlumeTypes(env.modules).IsOk() &&
                RegisterPlumeTestFixturesTypes(env.modules).IsOk() && MakePackage();
    }

    ObjectRegistry& Registry() noexcept {
        return *env.source;
    }

    bool MakePackage() noexcept {
        ObjectRegistry& registry = Registry();
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(CurvePackageId), PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        return true;
    }

    ObjectHandle New(usize kind, StringView name) noexcept {
        return asset_test::Make<Object>(Registry(), KindType(kind), package, name);
    }

    // outer 아래 객체다(종류마다 같은 이름을 다시 쓸 수 있게 한다).
    ObjectHandle NewIn(usize kind, ObjectHandle outer, StringView name) noexcept {
        return asset_test::Make<Object>(Registry(), KindType(kind), outer, name);
    }

    CurvePortBase* At(ObjectHandle handle) noexcept {
        return asset_test::Pointer<CurvePortBase>(Registry(), handle);
    }

    Result<void> Copy(ObjectHandle source, ObjectHandle destination) noexcept {
        ObjectRegistry& registry = Registry();
        return PlumeCopyPort(registry, registry.OwnerAccess(), source, destination);
    }

    asset_test::AssetEnv env;
    ObjectHandle package;
    RootRef<Package> packageRoot;
    bool ready = false;
};

uint32 CurvesOf(const CurvePortBase& port,
                const TangentCurve* (&out)[PlumeCurveMaxComponents]) noexcept {
    return port.Curves(out);
}

bool FillRandom(RandomStream& random, CurvePortBase& port) noexcept {
    TangentCurve* curves[PlumeCurveMaxComponents] = {};
    const uint32 count = port.MutableCurves(curves);
    for (uint32 component = 0; component < count; ++component) {
        if (!plume_curve_test::FillRandomCurve(random, *curves[component])) {
            return false;
        }
    }

    return true;
}

uint64 HashOf(const CurvePortBase& port) noexcept {
    const TangentCurve* curves[PlumeCurveMaxComponents] = {};
    const uint32 count = CurvesOf(port, curves);
    auto hash =
        PlumeCurveLutSourceHash(Span<const TangentCurve* const>(curves, count), port.LutSettings());
    return hash ? hash.Value() : 0;
}

// 포트 함수 하나를 부르는 VM 프로그램을 돌린다: 입력 X(행마다 xs, constantX면 상수 constant) →
// 함수 → 출력 성분 열. out[component * rows + row]에 담는다.
bool RunFunction(const PlumeVmBoundExternal& bound, StringView function, uint32 components,
                 Span<const float> xs, bool constantX, float constant, Array<float>& out) noexcept {
    PlumeVmProgramBuilder builder;
    const uint16 componentWords = static_cast<uint16>(components);
    const uint16 dataSet = builder.AddDataSet({{1, 0, 0}, {componentWords, 0, 0}});
    const uint16 external = builder.AddExternal(0, function, 1, static_cast<uint8>(components), 0);
    const uint16 x = builder.AddRegister();
    const uint16 first = builder.AddRegisters(componentWords);
    uint16 operand = x;
    if (constantX) {
        operand = builder.LiteralFloat(constant);
    } else {
        builder.Emit(PlumeVmOp::InputDataFloat, {dataSet, 0, x});
    }

    uint16 words[2 + PlumeCurveMaxComponents] = {external, operand};
    for (uint16 component = 0; component < componentWords; ++component) {
        words[2 + component] = static_cast<uint16>(first + component);
    }

    builder.Emit(PlumeVmOp::ExternalFuncCall, Span<const uint16>(words, 2 + components));
    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    for (uint16 component = 0; component < componentWords; ++component) {
        builder.Emit(PlumeVmOp::OutputDataFloat,
                     {dataSet, component, static_cast<uint16>(first + component)});
    }

    builder.Emit(PlumeVmOp::Done, {});
    Array<uint8> bytes(TestAllocator());
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    if (!builder.Finish(bytes) || !PlumeVmProgram::Load(bytes.View(), program, rejection)) {
        return false;
    }

    const int32 rows = static_cast<int32>(xs.Size());
    out.Clear();
    if (!out.TryResize(static_cast<usize>(rows) * components)) {
        return false;
    }

    float* columns[PlumeCurveMaxComponents] = {};
    for (uint32 component = 0; component < components; ++component) {
        columns[component] = out.Data() + static_cast<usize>(component) * rows;
    }

    const float* inputs[] = {xs.Data()};
    PlumeVmDataSetBinding binding;
    binding.inputFloat = inputs;
    binding.inputRowCount = rows;
    binding.outputFloat = Span<float* const>(columns, components);
    binding.outputCapacity = rows;
    PlumeVmExecuteArgs args;
    args.rowCount = rows;
    args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
    args.externals = Span<const PlumeVmBoundExternal>(&bound, 1);
    auto ran = ExecutePlumeVm(program, args);
    return ran && ran.Value().outputCount[0] == rows;
}

PlumePortBindInfo BindInfo(const PortGolden& golden) noexcept {
    PlumePortBindInfo info;
    info.function = golden.function;
    info.functionVersion = 0;
    info.inputCount = 1;
    info.outputCount = golden.components;
    return info;
}

// 포트의 실행 객체를 만들어 결합하고 xs(또는 상수)로 부른다.
bool RunPort(const CurvePortBase& port, const PortGolden& golden, Span<const float> xs,
             bool constantX, Array<float>& out) noexcept {
    auto runtime = port.MakeRuntime(PlumePortRuntimeSource{});
    if (!runtime) {
        return false;
    }

    auto bound = runtime.Value()->Bind(BindInfo(golden), nullptr);
    return bound && RunFunction(bound.Value(), golden.function, golden.components, xs, constantX,
                                ConstantTime, out);
}

// 출력이 LUT 길 참조(UE UpdateLUT·SampleCurveInternal<true>)와 비트가 같은가.
bool MatchesLutReference(const CurvePortBase& port, Span<const float> xs, bool constantX,
                         const Array<float>& out) noexcept {
    const TangentCurve* curves[PlumeCurveMaxComponents] = {};
    const uint32 count = CurvesOf(port, curves);
    const PlumeCurveLutSettings settings = port.LutSettings();
    ue::CurveDi di;
    di.curves = Span<const TangentCurve* const>(curves, count);
    di.floatCurve = count == 1;
    di.bUseLUT = true;
    di.bOptimizeLUT = settings.optimize;
    di.bOverrideOptimizeThreshold = true;
    di.OptimizeThreshold = settings.threshold;
    const Array<float> reference = ue::UpdateLUT(TestAllocator(), di);
    const usize rows = xs.Size();
    for (usize row = 0; row < rows; ++row) {
        const float x = constantX ? ConstantTime : xs[row];
        for (uint32 component = 0; component < count; ++component) {
            const float expected =
                ue::SampleCurveLut(reference, di, static_cast<int32>(component), x);
            if (!SameBits(out[component * rows + row], expected)) {
                return false;
            }
        }
    }

    return true;
}

// 출력이 키 길(성분 커브 Evaluate)과 비트가 같은가. NaN 시간은 Rocks 규칙(키가 있으면 NaN, 키가
// 없으면 defaultValue 또는 0 — 9.11.4절)이고 NaN 결과는 비트 대신 NaN 여부로 본다.
bool MatchesKeyPath(const CurvePortBase& port, Span<const float> xs, bool constantX,
                    const Array<float>& out) noexcept {
    const TangentCurve* curves[PlumeCurveMaxComponents] = {};
    const uint32 count = CurvesOf(port, curves);
    const usize rows = xs.Size();
    for (usize row = 0; row < rows; ++row) {
        const float x = constantX ? ConstantTime : xs[row];
        for (uint32 component = 0; component < count; ++component) {
            const float actual = out[component * rows + row];
            const float expected = curves[component]->Evaluate(x);
            if (IsNaN(expected) ? !IsNaN(actual) : !SameBits(actual, expected)) {
                return false;
            }
        }
    }

    return true;
}

// 행마다 다른 X다(범위 밖·끝·NaN·±Inf 포함).
Array<float> RowTimes() noexcept {
    Array<float> xs(TestAllocator());
    for (uint32 row = 0; row + 3 < FunctionRows; ++row) {
        (void)xs.TryPushBack(RowTimeStart + static_cast<float>(row) * RowTimeStep);
    }

    (void)xs.TryPushBack(QuietNaN);
    (void)xs.TryPushBack(Infinity);
    (void)xs.TryPushBack(-Infinity);
    return xs;
}

using Mutation = void (*)(CurvePortBase& port);

// 마지막 성분 커브의 키 0을 바꾼다.
template <class Edit>
void EditFirstKey(CurvePortBase& port, Edit edit) noexcept {
    TangentCurve* curves[PlumeCurveMaxComponents] = {};
    const uint32 count = port.MutableCurves(curves);
    TangentCurve& curve = *curves[count - 1];
    TangentCurveKey keys[plume_curve_test::MaxKeysPerCurve + 1];
    const Span<const TangentCurveKey> current = curve.Keys();
    for (usize index = 0; index < current.Size(); ++index) {
        keys[index] = current[index];
    }

    edit(keys[0]);
    (void)curve.TrySetKeys(Span<const TangentCurveKey>(keys, current.Size()));
}

TangentCurve& LastCurve(CurvePortBase& port) noexcept {
    TangentCurve* curves[PlumeCurveMaxComponents] = {};
    const uint32 count = port.MutableCurves(curves);
    return *curves[count - 1];
}

struct MutationCase {
    Mutation apply;
    // 굽기 입력(성분 커브·실효 설정)을 바꾸면 source hash도 바뀐다.
    bool changesHash;
};

const MutationCase Mutations[] = {
    {[](CurvePortBase& port) noexcept { port.useLut = !port.useLut; }, true},
    {[](CurvePortBase& port) noexcept { port.optimizeLut = !port.optimizeLut; }, true},
    {[](CurvePortBase& port) noexcept {
         port.overrideOptimizeThreshold = !port.overrideOptimizeThreshold;
     },
     true},
    {[](CurvePortBase& port) noexcept { port.optimizeThreshold = OtherThreshold; }, false},
    {[](CurvePortBase& port) noexcept { port.exposeCurve = !port.exposeCurve; }, false},
    {[](CurvePortBase& port) noexcept { (void)port.exposedName.TryAssign(OtherExposedName); },
     false},
    {[](CurvePortBase& port) noexcept {
         TangentCurve& curve = LastCurve(port);
         if (curve.defaultValue.HasValue()) {
             curve.defaultValue.Reset();
         } else {
             curve.defaultValue = KeyValueNudge;
         }
     },
     true},
    {[](CurvePortBase& port) noexcept {
         TangentCurve& curve = LastCurve(port);
         curve.defaultValue =
             curve.defaultValue.HasValue() ? *curve.defaultValue + KeyValueNudge : KeyValueNudge;
     },
     true},
    {[](CurvePortBase& port) noexcept {
         TangentCurve& curve = LastCurve(port);
         curve.preExtrapolation = curve.preExtrapolation == CurveExtrapolation::Constant
                                      ? CurveExtrapolation::Linear
                                      : CurveExtrapolation::Constant;
     },
     true},
    {[](CurvePortBase& port) noexcept {
         TangentCurve& curve = LastCurve(port);
         curve.postExtrapolation = curve.postExtrapolation == CurveExtrapolation::Constant
                                       ? CurveExtrapolation::Linear
                                       : CurveExtrapolation::Constant;
     },
     true},
    {[](CurvePortBase& port) noexcept {
         TangentCurve& curve = LastCurve(port);
         const usize count = curve.KeyCount();
         const float time = count == 0 ? 0.0f : curve.Keys()[count - 1].time + NewKeyGap;
         (void)curve.TryAddKey(time, KeyValueNudge);
     },
     true},
    {[](CurvePortBase& port) noexcept {
         EditFirstKey(port, [](TangentCurveKey& key) noexcept { key.time -= KeyTimeNudge; });
     },
     true},
    {[](CurvePortBase& port) noexcept {
         EditFirstKey(port, [](TangentCurveKey& key) noexcept { key.value += KeyValueNudge; });
     },
     true},
    {[](CurvePortBase& port) noexcept {
         EditFirstKey(port, [](TangentCurveKey& key) noexcept {
             key.interp =
                 key.interp == CurveInterp::Cubic ? CurveInterp::Linear : CurveInterp::Cubic;
         });
     },
     true},
    {[](CurvePortBase& port) noexcept {
         EditFirstKey(port, [](TangentCurveKey& key) noexcept {
             key.tangentMode = key.tangentMode == CurveTangentMode::Break ? CurveTangentMode::User
                                                                          : CurveTangentMode::Break;
         });
     },
     true},
    {[](CurvePortBase& port) noexcept {
         EditFirstKey(port, [](TangentCurveKey& key) noexcept {
             key.tangentWeight = key.tangentWeight == CurveTangentWeight::Both
                                     ? CurveTangentWeight::None
                                     : CurveTangentWeight::Both;
         });
     },
     true},
    {[](CurvePortBase& port) noexcept {
         EditFirstKey(port,
                      [](TangentCurveKey& key) noexcept { key.arriveTangent += KeyValueNudge; });
     },
     true},
    {[](CurvePortBase& port) noexcept {
         EditFirstKey(
             port, [](TangentCurveKey& key) noexcept { key.arriveTangentWeight += KeyValueNudge; });
     },
     true},
    {[](CurvePortBase& port) noexcept {
         EditFirstKey(port,
                      [](TangentCurveKey& key) noexcept { key.leaveTangent += KeyValueNudge; });
     },
     true},
    {[](CurvePortBase& port) noexcept {
         EditFirstKey(
             port, [](TangentCurveKey& key) noexcept { key.leaveTangentWeight += KeyValueNudge; });
     },
     true},
};

// 키가 둘 이상인 고정 커브로 채운다(키 칸 변조가 늘 키 0을 가진다).
bool FillFixed(CurvePortBase& port) noexcept {
    TangentCurve* curves[PlumeCurveMaxComponents] = {};
    const uint32 count = port.MutableCurves(curves);
    for (uint32 component = 0; component < count; ++component) {
        TangentCurve& curve = *curves[component];
        const float base = static_cast<float>(component);
        if (!curve.TryAddKey(0.0f, base).IsOk() || !curve.TryAddKey(1.0f, base + 1.0f).IsOk() ||
            !curve.TrySetKeyInterp(0, CurveInterp::Cubic).IsOk()) {
            return false;
        }
    }

    // 마지막 성분에 기본값을 둔다(기본값 "값" 변조가 유무 변조와 다른 경우가 되게).
    curves[count - 1]->defaultValue = FixedDefaultValue;
    port.optimizeThreshold = StartThreshold;
    return true;
}

// 서술의 짧은 이름(namespace 뺌)이다.
StringView ShortName(StringView name) noexcept {
    const char* text = name.Data();
    usize start = 0;
    for (usize index = 0; index + 1 < name.ByteCount(); ++index) {
        if (text[index] == ':' && text[index + 1] == ':') {
            start = index + 2;
        }
    }

    return name.SliceBytes(start, name.ByteCount() - start);
}

// 동시 찾기 worker다(모두 start gate를 기다린 뒤 다섯 이름을 찾는다).
struct FindShared {
    platform::ManualResetEvent start;
    PlumeTypeId found[ConcurrentFinders][PortKinds] = {};
};

struct FindWorker {
    FindShared* shared = nullptr;
    uint32 index = 0;
};

void FindEnginePorts(void* context) noexcept {
    auto& worker = *static_cast<FindWorker*>(context);
    (void)worker.shared->start.Wait();
    for (usize kind = 0; kind < PortKinds; ++kind) {
        auto type = PlumeTypeRegistry::Find(Goldens[kind].type);
        worker.shared->found[worker.index][kind] = type ? type.Value() : PlumeTypeId{};
    }
}

} // namespace

TEST(PlumeCurvePort_Functions) {
    CurveScene scene;
    REQUIRE(scene.ready);
    RandomStream random(FunctionSeed);
    const Array<float> xs = RowTimes();
    Array<float> out(TestAllocator());
    for (usize kind = 0; kind < PortKinds; ++kind) {
        const PortGolden& golden = Goldens[kind];
        const ObjectHandle handle = scene.New(kind, golden.type);
        CurvePortBase* port = scene.At(handle);
        REQUIRE(port != nullptr);
        REQUIRE(FillRandom(random, *port));

        // LUT 길(기본): 행마다 다른 X·상수 X.
        for (const bool constantX : {false, true}) {
            REQUIRE(RunPort(*port, golden, xs.View(), constantX, out));
            CHECK(MatchesLutReference(*port, xs.View(), constantX, out));
        }

        // 키 길(useLut 거짓).
        port->useLut = false;
        for (const bool constantX : {false, true}) {
            REQUIRE(RunPort(*port, golden, xs.View(), constantX, out));
            CHECK(MatchesKeyPath(*port, xs.View(), constantX, out));
        }

        port->useLut = true;

        // 결합 거절: 이름·판·specifier·입력 수·출력 수가 서술과 다르면 NotFound.
        auto runtime = port->MakeRuntime(PlumePortRuntimeSource{});
        REQUIRE(runtime.IsOk());
        PlumePortBindInfo wrongName = BindInfo(golden);
        wrongName.function = OtherFunction;
        PlumePortBindInfo wrongVersion = BindInfo(golden);
        wrongVersion.functionVersion = OtherFunctionVersion;
        PlumeCompiledSpecifierData specifier(TestAllocator());
        PlumePortBindInfo withSpecifier = BindInfo(golden);
        withSpecifier.specifiers = Span<const PlumeCompiledSpecifierData>(&specifier, 1);
        PlumePortBindInfo extraInput = BindInfo(golden);
        extraInput.inputCount = 2;
        PlumePortBindInfo extraOutput = BindInfo(golden);
        extraOutput.outputCount = golden.components + 1;
        for (const PlumePortBindInfo* info :
             {&wrongName, &wrongVersion, &withSpecifier, &extraInput, &extraOutput}) {
            auto bound = runtime.Value()->Bind(*info, nullptr);
            CHECK((!bound && bound.Error() == ErrorCode::NotFound));
        }
    }
}

TEST(PlumeCurvePort_GpuWords) {
    // GPU 값(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.5절): word 0–2는 구운 LUT의 minTime·
    // invTimeRange·samplesMinusOne bit, word 3은 data에 더한 LUT 첫 값 번호(앞 값은 다른 포트 것),
    // data 끝은 LUT 값 bit. word 수가 다르면·useLut 거짓이면 InvalidArgument와 Error, data는
    // 그대로.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CurveScene scene;
    REQUIRE(scene.ready);
    RandomStream random(FunctionSeed);
    constexpr uint32 Earlier[] = {0x11u, 0x22u};
    for (usize kind = 0; kind < PortKinds; ++kind) {
        const PortGolden& golden = Goldens[kind];
        CurvePortBase* port = scene.At(scene.New(kind, golden.type));
        REQUIRE(port != nullptr);
        REQUIRE(FillRandom(random, *port));
        const TangentCurve* curves[PlumeCurveMaxComponents] = {};
        const uint32 count = CurvesOf(*port, curves);
        auto expected =
            PlumeBakeCurveLut(Span<const TangentCurve* const>(curves, count), port->LutSettings());
        REQUIRE(expected.IsOk());
        const PlumeCurveLut& lut = expected.Value();
        auto runtime = port->MakeRuntime(PlumePortRuntimeSource{});
        REQUIRE(runtime.IsOk());

        Array<uint32> data(TestAllocator());
        REQUIRE(static_cast<bool>(data.TryAppend(Span<const uint32>(Earlier, 2))));
        uint32 words[4] = {};
        REQUIRE(runtime.Value()->WriteGpuWords(nullptr, Span<uint32>(words, 4), data).IsOk());
        CHECK(words[0] == platform::BitCast<uint32>(lut.minTime));
        CHECK(words[1] == platform::BitCast<uint32>(lut.invTimeRange));
        CHECK(words[2] == platform::BitCast<uint32>(lut.samplesMinusOne));
        CHECK(words[3] == 2);
        REQUIRE(data.Size() == 2 + lut.values.Size());
        CHECK((data[0] == Earlier[0] && data[1] == Earlier[1]));
        bool same = true;
        for (usize index = 0; index < lut.values.Size(); ++index) {
            same = same && data[2 + index] == platform::BitCast<uint32>(lut.values[index]);
        }

        CHECK(same);

        // word 수가 서술(4)과 다름.
        const usize before = data.Size();
        auto shortWords = runtime.Value()->WriteGpuWords(nullptr, Span<uint32>(words, 3), data);
        CHECK((!shortWords && shortWords.Error() == ErrorCode::InvalidArgument));
        CHECK(data.Size() == before);

        // useLut 거짓: GPU는 LUT로만 표본한다(PUD488).
        port->useLut = false;
        auto keyRuntime = port->MakeRuntime(PlumePortRuntimeSource{});
        REQUIRE(keyRuntime.IsOk());
        auto refused = keyRuntime.Value()->WriteGpuWords(nullptr, Span<uint32>(words, 4), data);
        CHECK((!refused && refused.Error() == ErrorCode::InvalidArgument));
        CHECK(data.Size() == before);
    }

    CHECK(logs.Count(LogLevel::Error,
                     "Plume curve port {Function} got {Count} GPU words instead of {Words}") ==
          PortKinds);
    CHECK(logs.CountWith(LogLevel::Error,
                         "Plume curve port {Function} needs useLut for GPU simulation (GPU curves "
                         "always sample the LUT)",
                         "Function=SampleColorCurve;") == 2);
}

#if ROCKS_WITH_EDITOR_DATA
TEST(PlumeCurvePort_LutRequiredForGpuIssue) {
    // 포트 문제 LutRequiredForGpu(08.28.4절): useLut 거짓이고 근원이 GPU kernel 포트 칸(그 쪽
    // 스크립트 ports[slot].source)에 쓰일 때만 Error 하나, 고침은 useLut 켜기다. 근원 없음·다른
    // 근원·GPU kernel 없음·useLut 참은 문제 없음, 근원 번호 범위 밖은 InvalidArgument.
    CurveScene scene;
    REQUIRE(scene.ready);
    constexpr usize ColorKind = 4;
    const ObjectHandle handle = scene.New(ColorKind, "GpuLut");
    CurvePortBase* port = scene.At(handle);
    REQUIRE(port != nullptr);
    auto type = PlumeTypeRegistry::Find(Goldens[ColorKind].type);
    REQUIRE(type.IsOk());

    // 근원 0은 갱신 쪽 slot 0(GPU 칸), 근원 1은 생성 쪽 slot 0(GPU 칸 없음).
    PlumeCompiledSystemData compiled;
    for (usize index = 0; index < 2; ++index) {
        REQUIRE(static_cast<bool>(compiled.portSources.TryEmplaceBack(TestAllocator())));
        compiled.portSources.Last().type = type.Value();
    }

    REQUIRE(static_cast<bool>(compiled.emitters.TryEmplaceBack()));
    PlumeCompiledEmitterData& emitter = compiled.emitters[0];
    REQUIRE(static_cast<bool>(emitter.particleUpdate.ports.TryEmplaceBack(TestAllocator())));
    emitter.particleUpdate.ports[0].type = type.Value();
    emitter.particleUpdate.ports[0].source = 0;
    REQUIRE(static_cast<bool>(emitter.particleSpawn.ports.TryEmplaceBack(TestAllocator())));
    emitter.particleSpawn.ports[0].type = type.Value();
    emitter.particleSpawn.ports[0].source = 1;
    emitter.hasGpuKernel = true;
    REQUIRE(static_cast<bool>(emitter.gpuKernel.ports.TryPushBack(PlumeGpuKernelPort{1, 0, 0, 4})));
    emitter.gpuKernel.portWords = 4;

    ObjectRegistry& registry = scene.Registry();
    const ObjectAccessContext& access = registry.OwnerAccess();
    const auto collect = [&](uint32 source, Array<PlumePortIssue>& out) noexcept {
        const PlumePortIssueContext context{.registry = registry,
                                            .access = access,
                                            .port = handle,
                                            .system = ObjectHandle(),
                                            .compiled = &compiled,
                                            .source = source};
        return PlumeCollectPortIssues(context, out);
    };

    port->useLut = false;
    Array<PlumePortIssue> issues(TestAllocator());
    REQUIRE(collect(0, issues).IsOk());
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].kind == static_cast<uint32>(PlumeCurveIssueKind::LutRequiredForGpu));
    CHECK(issues[0].detail.IsEmpty());
    const PlumePortIssueKindDesc* kind =
        PlumePortRegistry::FindIssueKind(issues[0].portType, issues[0].kind);
    REQUIRE(kind != nullptr);
    CHECK(kind->severity == PlumePortIssueSeverity::Error);
    CHECK(kind->summary.source == "useLut Required");
    REQUIRE(kind->fix != nullptr);

    for (const uint32 source : {uint32(1), PlumePortIssueNoSource}) {
        Array<PlumePortIssue> none(TestAllocator());
        REQUIRE(collect(source, none).IsOk());
        CHECK(none.IsEmpty());
    }

    {
        Array<PlumePortIssue> none(TestAllocator());
        auto outside = collect(2, none);
        CHECK((!outside && outside.Error() == ErrorCode::InvalidArgument));
    }

    emitter.hasGpuKernel = false;
    {
        Array<PlumePortIssue> none(TestAllocator());
        REQUIRE(collect(0, none).IsOk());
        CHECK(none.IsEmpty());
    }

    emitter.hasGpuKernel = true;
    const PlumePortIssueContext fixContext{.registry = registry,
                                           .access = access,
                                           .port = handle,
                                           .system = ObjectHandle(),
                                           .compiled = &compiled,
                                           .source = 0};
    REQUIRE(kind->fix(fixContext, issues[0]).IsOk());
    CHECK(port->useLut);
    Array<PlumePortIssue> fixed(TestAllocator());
    REQUIRE(collect(0, fixed).IsOk());
    CHECK(fixed.IsEmpty());
}
#endif

TEST(PlumeCurvePort_EqualsAndHash) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CurveScene scene;
    REQUIRE(scene.ready);
    for (usize kind = 0; kind < PortKinds; ++kind) {
        const ObjectHandle originalHandle = scene.New(kind, Goldens[kind].type);
        CurvePortBase* original = scene.At(originalHandle);
        REQUIRE(original != nullptr);
        REQUIRE(FillFixed(*original));
        const uint64 originalHash = HashOf(*original);
        CHECK(originalHash != 0);

        // 실효 임계값: override가 꺼져 있으면 필드 값과 무관하게 0.01(PUD274), 켜면 필드 값이다.
        CHECK(original->LutSettings().threshold == PlumeCurveLutDefaultOptimizeThreshold);
        original->overrideOptimizeThreshold = true;
        CHECK(original->LutSettings().threshold == StartThreshold);
        original->overrideOptimizeThreshold = false;

        // 같음 칸마다 하나씩 바꾼다: Equals 거짓, 굽기 입력이면 hash도 다르다.
        static_assert(sizeof(Mutations) / sizeof(Mutations[0]) ==
                          sizeof(MutationNames) / sizeof(MutationNames[0]),
                      "one copy name per mutation");
        uint32 index = 0;
        for (const MutationCase& mutation : Mutations) {
            const ObjectHandle copyHandle = scene.NewIn(kind, originalHandle, MutationNames[index]);
            REQUIRE(scene.Copy(originalHandle, copyHandle).IsOk());
            CurvePortBase* copy = scene.At(copyHandle);
            REQUIRE(copy != nullptr);
            CHECK(copy->Equals(*original));
            mutation.apply(*copy);
            CHECK(!copy->Equals(*original));
            CHECK(!original->Equals(*copy));
            CHECK((HashOf(*copy) != originalHash) == mutation.changesHash);
            ++index;
        }

        // lut만 바꾸면 같다(유도 데이터). exposedName을 class 기본 이름으로 적어도 같다(실효 이름).
        const ObjectHandle lutHandle = scene.NewIn(kind, originalHandle, "LutOnly");
        REQUIRE(scene.Copy(originalHandle, lutHandle).IsOk());
        CurvePortBase* lutOnly = scene.At(lutHandle);
        REQUIRE(lutOnly != nullptr);
        REQUIRE(!lutOnly->lut.values.IsEmpty());
        lutOnly->lut.values[0] += PlantedOffset;
        lutOnly->lut.sourceHash = WrongHash;
        CHECK(lutOnly->Equals(*original));
        REQUIRE(lutOnly->exposedName.TryAssign(Goldens[kind].exposedName).IsOk());
        CHECK(lutOnly->Equals(*original));
        CHECK(original->Equals(*lutOnly));

        // NaN 키: 자기·사본과 같고 복사가 성공한다(비트 비교).
        TangentCurve* curves[PlumeCurveMaxComponents] = {};
        (void)original->MutableCurves(curves);
        REQUIRE(curves[0]->TrySetKeyValue(0, QuietNaN).IsOk());
        CHECK(original->Equals(*original));
        const ObjectHandle nanHandle = scene.NewIn(kind, originalHandle, "NanCopy");
        REQUIRE(scene.Copy(originalHandle, nanHandle).IsOk());
        const CurvePortBase* nanCopy = scene.At(nanHandle);
        REQUIRE(nanCopy != nullptr);
        CHECK(nanCopy->Equals(*original));
        CHECK(HashOf(*nanCopy) == HashOf(*original));
        CHECK(HashOf(*original) != 0);
    }

    CHECK(logs.Count(LogLevel::Error, "Plume port copy failed: {Cause} ({Error})") == 0);
}

TEST(PlumeCurvePort_CopyAndRuntime) {
    CurveScene scene;
    REQUIRE(scene.ready);
    const Array<float> xs = RowTimes();
    Array<float> out(TestAllocator());
    for (usize kind = 0; kind < PortKinds; ++kind) {
        const PortGolden& golden = Goldens[kind];
        const ObjectHandle sourceHandle = scene.New(kind, golden.type);
        CurvePortBase* source = scene.At(sourceHandle);
        REQUIRE(source != nullptr);
        REQUIRE(FillFixed(*source));

        // 복사본만 굽는다(원본은 비어 있다).
        const ObjectHandle copyHandle = scene.NewIn(kind, sourceHandle, "Copy");
        REQUIRE(scene.Copy(sourceHandle, copyHandle).IsOk());
        CurvePortBase* copy = scene.At(copyHandle);
        REQUIRE(copy != nullptr);
        CHECK(source->lut.values.IsEmpty());
        CHECK(source->lut.sourceHash == 0);
        CHECK(!copy->lut.values.IsEmpty());
        CHECK(copy->lut.sourceHash == HashOf(*copy));
        CHECK(copy->Equals(*source));
        CHECK(PlumeCurveLutUsable(copy->lut, golden.components, HashOf(*copy)));

        // hash가 맞으면 저장 LUT를 쓴다: 값만 바꾼 LUT를 심으면 출력이 그 값을 따른다.
        for (float& value : copy->lut.values) {
            value += PlantedOffset;
        }

        REQUIRE(RunPort(*copy, golden, xs.View(), false, out));
        bool followsPlanted = true;
        for (usize row = 0; row < xs.Size(); ++row) {
            for (uint32 component = 0; component < golden.components; ++component) {
                const float expected =
                    PlumeSampleCurveLut(copy->lut, golden.components, component, xs[row]);
                followsPlanted =
                    followsPlanted && SameBits(out[component * xs.Size() + row], expected);
            }
        }

        CHECK(followsPlanted);

        // hash가 다르거나 모양이 틀리면 새로 굽는다(출력이 참조 굽기와 같다).
        const float badSamples[] = {QuietNaN, -1.0f, static_cast<float>(PlumeCurveLutDefaultWidth),
                                    NotIntegerSamples};
        const float plantedSamples = copy->lut.samplesMinusOne;
        for (const float samples : badSamples) {
            copy->lut.samplesMinusOne = samples;
            REQUIRE(RunPort(*copy, golden, xs.View(), false, out));
            CHECK(MatchesLutReference(*copy, xs.View(), false, out));
        }

        copy->lut.samplesMinusOne = plantedSamples;
        copy->lut.sourceHash = WrongHash;
        REQUIRE(RunPort(*copy, golden, xs.View(), false, out));
        CHECK(MatchesLutReference(*copy, xs.View(), false, out));
        copy->lut.sourceHash = HashOf(*copy);
        REQUIRE(copy->lut.values.TryPopBack().IsOk());
        REQUIRE(RunPort(*copy, golden, xs.View(), false, out));
        CHECK(MatchesLutReference(*copy, xs.View(), false, out));
    }

    // 할당 실패: RebuildLut는 오류를 돌려주고 lut는 그대로다. CopyToInternal은 오류를 돌려준다
    // (대상은 PlumeCopyPort를 부른 쪽이 버린다 — 9.9.5절).
    test::NFailAllocator failing(TestAllocator());
    CurvePort port(failing);
    REQUIRE(port.curve.TryAddKey(0.0f, 1.0f).IsOk());
    REQUIRE(port.curve.TryAddKey(1.0f, 2.0f).IsOk());
    REQUIRE(port.RebuildLut().IsOk());
    const uint64 bakedHash = port.lut.sourceHash;
    const usize bakedSize = port.lut.values.Size();
    REQUIRE(port.curve.TrySetKeyValue(1, 3.0f).IsOk());
    failing.FailFromAttempt(1);
    CHECK(port.RebuildLut().Error() == ErrorCode::OutOfMemory);
    CHECK(port.lut.sourceHash == bakedHash);
    CHECK(port.lut.values.Size() == bakedSize);
    failing.DisableFailure();

    REQUIRE(port.exposedName.TryAssign(OtherExposedName).IsOk());
    ObjectRegistry& registry = scene.Registry();
    const PlumePortCopyTarget target{registry, registry.OwnerAccess(), ObjectHandle{}, nullptr};
    for (uint64 attempt = 1;; ++attempt) {
        CurvePort destination(failing);
        failing.FailOnAttempt(attempt);
        auto copied = port.CopyToInternal(target, destination);
        failing.DisableFailure();
        if (copied) {
            CHECK(destination.Equals(port));
            CHECK(attempt > 1);
            break;
        }

        CHECK(copied.Error() == ErrorCode::OutOfMemory);
    }
}

TEST(PlumeCurvePort_Registration) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    // 동시 찾기(맨 앞 — 이 시험이 먼저 찾지 않는다): gate를 연 뒤 worker 넷이 다섯 이름을 찾고 모두
    // 같은 타입을 본다. 같은 프로세스의 앞 시험이 이미 등록했으면 동시 첫 등록 길은 타지
    // 않는다(결과만 단언한다 — 9.11.12절).
    FindShared shared;
    FindWorker workers[ConcurrentFinders];
    platform::Thread threads[ConcurrentFinders];
    for (uint32 index = 0; index < ConcurrentFinders; ++index) {
        workers[index] = FindWorker{&shared, index};
        REQUIRE(threads[index].Start(&FindEnginePorts, &workers[index]) ==
                platform::ThreadStatus::Success);
    }

    shared.start.Signal();
    for (platform::Thread& thread : threads) {
        CHECK(thread.Join() == platform::ThreadStatus::Success);
    }

    for (usize kind = 0; kind < PortKinds; ++kind) {
        const PlumeTypeId expected = PlumeTypeRegistry::Find(Goldens[kind].type).Value();
        for (uint32 index = 0; index < ConcurrentFinders; ++index) {
            CHECK(shared.found[index][kind] == expected);
        }
    }

    CurveScene scene;
    REQUIRE(scene.ready);
    for (usize kind = 0; kind < PortKinds; ++kind) {
        const PortGolden& golden = Goldens[kind];
        // 이름으로 찾으면 등록 없이 나온다(먼저 찾았든 아니든 결과만 단언).
        auto byName = PlumeTypeRegistry::Find(golden.type);
        REQUIRE(byName.IsOk());
        const PlumeTypeId type = byName.Value();
        CHECK(PlumeTypeRegistry::Name(type) == golden.type);
        auto byObject = PlumePortRegistry::FindByObjectType(KindType(kind));
        REQUIRE(byObject.IsOk());
        CHECK(byObject.Value() == type);

        // 서술 golden: 멤버 핀, 함수 하나(이름·판 0·입력 X float·출력 Value 성분 타입), 대상
        // CPU·GPU(08.28.3절 — GPU 서술은 include 하나·word 넷·성분 수 HLSL 함수).
        const PlumePortClassDesc* desc = PlumePortRegistry::Find(type);
        REQUIRE(desc != nullptr);
        CHECK(desc->objectType == KindType(kind));
        CHECK(desc->memberPinName == golden.memberPin);
        CHECK(desc->targets == (PlumePortTargets::Cpu | PlumePortTargets::Gpu));
        REQUIRE(desc->gpu != nullptr);
        CHECK(desc->gpu->include == "/Engine/Private/Plume/Ports/PlumeCurvePort.rsh");
        CHECK(desc->gpu->words == 4);
        REQUIRE(desc->gpu->functions.Size() == 1);
        CHECK(desc->gpu->functions[0].name == golden.function);
        constexpr StringView CurveHlsl[] = {"PlumeCurvePort_Sample1", "PlumeCurvePort_Sample2",
                                            "PlumeCurvePort_Sample3", "PlumeCurvePort_Sample4"};
        CHECK(desc->gpu->functions[0].hlsl == CurveHlsl[golden.components - 1]);
        CHECK(desc->instanceDataSize == 0);
        CHECK(desc->runtime == PlumePortRuntimeFlags::RefreshInPlace); // 9.13.5절
        REQUIRE(desc->functions.Size() == 1);
        const PlumePortFunction& function = desc->functions[0];
        CHECK(function.name == golden.function);
        CHECK(function.version == 0);
        CHECK(function.specifiers.IsEmpty());
        CHECK(function.targets == (PlumePortTargets::Cpu | PlumePortTargets::Gpu));
        CHECK(function.flags == PlumePortFunctionFlags::Member);
        REQUIRE(function.inputs.Size() == 1);
        CHECK(function.inputs[0].name == "X");
        CHECK(function.inputs[0].type == "float");
        REQUIRE(function.outputs.Size() == 1);
        CHECK(function.outputs[0].name == "Value");
        CHECK(function.outputs[0].type == golden.output);
        CHECK(PlumePortRegistry::FindFunction(type, golden.function) == &function);

        // 인자 타입은 모두 내장이고 출력 성분 수 = Curves 성분 수다.
        for (const PlumePortArgument& argument : {function.inputs[0], function.outputs[0]}) {
            auto argumentType = PlumeTypeRegistry::Find(argument.type);
            REQUIRE(argumentType.IsOk());
            CHECK(argumentType.Value().value >= 1);
            CHECK(argumentType.Value().value <= PlumeTypes::BuiltinCount);
        }

        auto outputType = PlumeTypeRegistry::Find(function.outputs[0].type);
        REQUIRE(outputType.IsOk());
        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(outputType.Value());
        REQUIRE(layout != nullptr);
        const ObjectHandle handle = scene.New(kind, golden.type);
        const CurvePortBase* port = scene.At(handle);
        REQUIRE(port != nullptr);
        const TangentCurve* curves[PlumeCurveMaxComponents] = {};
        CHECK(CurvesOf(*port, curves) == golden.components);
        CHECK(layout->floatOffsets.Size() == golden.components);
        CHECK(port->DefaultExposedName() == golden.exposedName);

        // 진짜 TypeRegistry로 공개 Register: 같은 타입, 이름 = 리플렉션 짧은 이름, Abstract 아님.
        auto registered = PlumePortRegistry::Register(scene.env.types, *desc);
        REQUIRE(registered.IsOk());
        CHECK(registered.Value() == type);
        auto lease = scene.env.types.AcquireDerivedClass(KindType(kind), TypeIdOf<PlumeDataPort>());
        REQUIRE(lease.IsOk());
        CHECK(PlumeTypeRegistry::Name(type) == ShortName(lease.Value().Name()));
        CHECK(!HasFlag(lease.Value().Schema().flags, TypeFlags::Abstract));
    }

    // 기반 class는 포트가 아니다.
    CHECK(PlumePortRegistry::FindByObjectType(TypeIdOf<CurvePortBase>()).Error() ==
          ErrorCode::NotFound);

    // 이름 예약: 대소문자를 바꾼 enum·struct·데이터 포트 이름은 AlreadyExists다. 같은 이름의 다른
    // 포트 class는 MetaCompiler가 만들지 못하게 한다(RMC2203 — 모듈과 import 사이 이름
    // 유일, 9.11.7절).
    const PlumeEnumValue enumValues[] = {{"A", 0, false}};
    CHECK(PlumeTypeRegistry::RegisterEnum("curveport", enumValues).Error() ==
          ErrorCode::AlreadyExists);
    const PlumeStructMember members[] = {{"value", PlumeTypes::Float}};
    CHECK(PlumeTypeRegistry::RegisterStruct("VECTORCURVEPORT", members).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(PlumeTypeRegistry::RegisterDataPort("colorCurvePort").Error() ==
          ErrorCode::AlreadyExists);
}

} // namespace plume_curve_port_tests_file
