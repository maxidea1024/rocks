#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

#include <Base/NumericLimits.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumePortGpuDesc.h>
#include <PlumeCompiler/PlumeCompiledSimStageInfo.h>
#include <PlumeCompiler/PlumeHlslBackend.h>
#include <PlumeCompiler/PlumeIrSignature.h>
#include <TestSupport/RepositoryFile.h>
#include <TestSupport/Test.h>

// HLSL 백엔드 시험이다(Docs/Design/Plume/08-Simulation/08.26-Pu9aHlslBackend.ko.md 8.26.5절 모듈
// 시험). 원문만 본다: golden 원문(Tests/Golden/Hlsl), 오류, 연산 덮개(PlumeVmOps.rsh 정의와 원문
// 호출), 금지 내장 함수, 결정성. 원문을 셰이더 컴파일러로 컴파일하는 시험은 시험 runner
// (Programs/FoundationTests)에 있다 — 도구 열기 허용 위치.
namespace rocks::plume_compiler_test {

namespace {

constexpr uint64 HlslTestMaxFileBytes = 1024u * 1024u;
constexpr StringView HlslTestOpsPath = "/Engine/Shaders/Private/Plume/PlumeVmOps.rsh";
constexpr StringView HlslTestSimulationPath = "/Engine/Shaders/Private/Plume/PlumeSimulation.rsh";
constexpr StringView HlslTestGoldenFolder =
    "/Engine/Source/Developer/PlumeCompiler/Tests/Golden/Hlsl/";
constexpr StringView HlslTestExternalTemplate =
    "Plume HLSL backend has no GPU function for external function '{Name}' ({Side} IR instruction "
    "{Index})";
constexpr StringView HlslTestExternalCountTemplate =
    "Plume HLSL backend: {Side} IR has {Expected} external functions but the request lists {Count}";
constexpr StringView HlslTestPortBaseTemplate =
    "Plume HLSL backend: {Side} external function {Index} port word base {Base} is outside {Words} "
    "port words";
constexpr StringView HlslTestPortWordsTemplate =
    "Plume HLSL backend: {Words} port words exceed the limit {Limit}";
constexpr StringView HlslTestIncludeTemplate =
    "Plume HLSL backend: port include '{Include}' is empty, not absolute or out of order";
constexpr StringView HlslTestCurvePortPath =
    "/Engine/Shaders/Private/Plume/Ports/PlumeCurvePort.rsh";
constexpr StringView HlslTestCurlNoisePortPath =
    "/Engine/Shaders/Private/Plume/Ports/PlumeCurlNoisePort.rsh";
// 포트 golden의 include(byte 순)와 외부 칸이다(08.28.2절 4항).
constexpr StringView HlslTestPortIncludes[] = {"/Engine/Private/Plume/Ports/PlumeCurlNoisePort.rsh",
                                               "/Engine/Private/Plume/Ports/PlumeCurvePort.rsh"};
constexpr PlumeGpuKernelExternal HlslTestPortSpawnExternals[] = {{"PlumeCurvePort_Sample4", 0}};
constexpr PlumeGpuKernelExternal HlslTestPortUpdateExternals[] = {
    {"PlumeCurlNoisePort_SampleNoiseField", 4}};
constexpr uint32 HlslTestPortWords = 7;
constexpr StringView HlslTestRendererInfoPortPath =
    "/Engine/Shaders/Private/Plume/Ports/PlumeRendererInfoPort.rsh";
constexpr StringView HlslTestMousePortPath =
    "/Engine/Plugins/Samples/PlumeMousePositionSample/Shaders/Private/PlumeMousePositionPort.rsh";
// 정보 포트 golden(08.29.4절)의 include(byte 순)와 외부 칸이다: 생성 sprite(word 7), 갱신 mesh(word
// 5)·MousePosition(word 4).
constexpr StringView HlslTestInfoIncludes[] = {
    "/Engine/Private/Plume/Ports/PlumeRendererInfoPort.rsh",
    "/Plugin/PlumeMousePositionSample/Private/PlumeMousePositionPort.rsh"};
constexpr PlumeGpuKernelExternal HlslTestInfoSpawnExternals[] = {
    {"PlumeRendererInfoPort_GetSubUVDetails", 0}};
constexpr PlumeGpuKernelExternal HlslTestInfoUpdateExternals[] = {
    {"PlumeRendererInfoPort_GetMeshLocalBounds", 7},
    {"PlumeMousePositionPort_GetMousePosition", 12}};
constexpr uint32 HlslTestInfoWords = 16;
constexpr StringView HlslTestArrayPortPath =
    "/Engine/Shaders/Private/Plume/Ports/PlumeArrayPort.rsh";
// 배열 포트 golden(08.30.5절)의 include와 외부 칸이다: 생성 matrix(word 0)·vec2(word 2), 갱신
// float(word 4)·vec3(word 6)·color(word 8) — Get 다섯 꼴과 읽기 셋을 모두 부른다.
constexpr StringView HlslTestArrayIncludes[] = {"/Engine/Private/Plume/Ports/PlumeArrayPort.rsh"};
constexpr PlumeGpuKernelExternal HlslTestArraySpawnExternals[] = {
    {"PlumeArrayPort_LastIndex", 0}, {"PlumeArrayPort_Get16", 0}, {"PlumeArrayPort_Get2", 2}};
constexpr PlumeGpuKernelExternal HlslTestArrayUpdateExternals[] = {
    {"PlumeArrayPort_Length", 4},
    {"PlumeArrayPort_IsValidIndex", 4},
    {"PlumeArrayPort_Get1", 4},
    {"PlumeArrayPort_Get3", 6},
    {"PlumeArrayPort_Get4", 8}};
constexpr uint32 HlslTestArrayWords = 10;
constexpr uint32 HlslTestMatrixComponents = 16;
constexpr StringView HlslTestEmitterPropertiesPortPath =
    "/Engine/Shaders/Private/Plume/Ports/PlumeEmitterPropertiesPort.rsh";
// 이미터 속성 golden(08.31.7절)의 include와 외부 칸이다: 생성 쪽 칸(word 0–14), 갱신 쪽 칸(word
// 15–29).
constexpr StringView HlslTestEmitterPropertiesIncludes[] = {
    "/Engine/Private/Plume/Ports/PlumeEmitterPropertiesPort.rsh"};
constexpr PlumeGpuKernelExternal HlslTestEmitterPropertiesSpawnExternals[] = {
    {"PlumeEmitterPropertiesPort_GetLocalSpace", 0}};
constexpr PlumeGpuKernelExternal HlslTestEmitterPropertiesUpdateExternals[] = {
    {"PlumeEmitterPropertiesPort_GetBounds", 15},
    {"PlumeEmitterPropertiesPort_GetFixedBounds", 15}};
constexpr uint32 HlslTestEmitterPropertiesWords = 30;
constexpr uint32 HlslTestBoundsOutputs = 7;
constexpr StringView HlslTestEventTemplate =
    "Plume HLSL backend cannot use event data set {DataSet} ({Side} IR instruction {Index}) on the "
    "GPU";

// 저장소 파일 relative('/'로 시작)를 text에 읽는다(TestSupport — 실행 파일 위치에서 위로 찾음).
bool HlslTestReadSource(StringView relative, String& text) noexcept {
    Array<uint8> bytes(TestAllocator());
    return test::LoadRepositoryFile(relative, HlslTestMaxFileBytes, bytes) &&
           text.TryAssign(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()))
               .IsOk();
}

// text 안 line번째(0부터) 줄이다. 없으면 빈 값이다.
StringView HlslTestLine(StringView text, usize line) noexcept {
    usize start = 0;
    for (usize index = 0; index < line; ++index) {
        while (start < text.ByteCount() && text.Data()[start] != '\n') {
            ++start;
        }

        if (start >= text.ByteCount()) {
            return StringView();
        }

        ++start;
    }

    usize end = start;
    while (end < text.ByteCount() && text.Data()[end] != '\n') {
        ++end;
    }

    return StringView(text.Data() + start, end - start);
}

// 두 글의 첫 다른 줄 번호다.
usize HlslTestFirstDifferentLine(StringView left, StringView right) noexcept {
    usize line = 0;
    usize index = 0;
    while (index < left.ByteCount() && index < right.ByteCount() &&
           left.Data()[index] == right.Data()[index]) {
        if (left.Data()[index] == '\n') {
            ++line;
        }

        ++index;
    }

    return line;
}

// text가 Golden/Hlsl/name과 byte로 같은가. 다르면 첫 다른 줄(실제 원문 쪽)을 실패로 남긴다.
bool HlslTestMatchesGolden(StringView name, StringView text) noexcept {
    String relative(TestAllocator());
    String expected(TestAllocator());
    const bool located = relative.TryAppend(HlslTestGoldenFolder).IsOk() &&
                         relative.TryAppend(name).IsOk() &&
                         HlslTestReadSource(relative.View(), expected);
    if (located && expected.View() == text) {
        return true;
    }

    const usize line = located ? HlslTestFirstDifferentLine(expected.View(), text) : 0;
    StringBuilder<> message(TestAllocator());
    const bool built = located
                           ? message
                                 .TryAppendFormat("generated HLSL differs from {} at line {}: {}",
                                                  name, line + 1, HlslTestLine(text, line))
                                 .IsOk()
                           : message.TryAppendFormat("golden HLSL file {} is missing", name).IsOk();
    if (built) {
        test::RecordFailure(message.CString(), __FILE__, __LINE__);
    }

    return false;
}

// 최소 kernel(8.26.5절 "상수 하나 쓰기"·"입력 → 계산 → 출력"·죽은 값 제거): 생성은 상수 쓰기,
// 갱신은 입력 + 상수, 남김 mask는 둘 다 상수 참(압축 없음), uniform 0개.
void HlslTestMinimal(PlumeIrScript& spawn, PlumeIrScript& update) noexcept {
    PlumeIrBuilder ir;
    uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const PlumeIrValue one = ir.ConstantFloat(1.0f);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, one);
    auto spawned = ir.Finish();
    Need(static_cast<bool>(spawned), "minimal spawn IR was rejected");
    spawn = Move(spawned.Value());

    set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue sum = ir.Compute(PlumeVmOp::Add, {x, ir.ConstantFloat(2.0f)});
    // 죽은 값: 원문에 나오지 않는다.
    static_cast<void>(ir.Compute(PlumeVmOp::Mul, {x, x}));
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, sum);
    auto updated = ir.Finish();
    Need(static_cast<bool>(updated), "minimal update IR was rejected");
    update = Move(updated.Value());
}

// 전체 kernel: 성분 float 2·int 1·half 1, 영속 ID, 계산한 남김 mask(압축), thread uniform(생성
// SpawnInterval·ExecutionCount, 갱신 ExecutionCount), 난수·noise, 통계 구간(원문에 안 나옴).
void HlslTestFull(PlumeIrScript& spawn, PlumeIrScript& update) noexcept {
    PlumeIrBuilder ir;
    uint16 set = ir.AddDataSet({{2, 1, 1}, {2, 1, 1}});
    const uint32 interval = ir.AddUniform(PlumeIrType::Float);
    const uint32 count = ir.AddUniform(PlumeIrType::Int);
    const uint32 scale = ir.AddUniform(PlumeIrType::Float);
    const PlumeIrValue ids = ir.AcquireId(set);
    const PlumeIrValue spacing = ir.Uniform(interval);
    const PlumeIrValue factor = ir.Uniform(scale);
    const PlumeIrValue random = ir.Compute(PlumeVmOp::Random, {factor});
    const PlumeIrValue noise = ir.Compute(PlumeVmOp::Noise3D, {random, spacing, factor});
    const PlumeIrValue executions = ir.Uniform(count);
    const PlumeIrValue row = ir.ExecIndex();
    ir.AcquireIndex(set, ir.Compute(PlumeVmOp::CmpLtI, {row, executions}));
    ir.Output(set, PlumeVmComponentKind::Float, 0, random);
    ir.Output(set, PlumeVmComponentKind::Float, 1, noise);
    const PlumeIrValue id = ir.Project(ids, 0);
    ir.Output(set, PlumeVmComponentKind::Int32, 0, id);
    ir.Output(set, PlumeVmComponentKind::Half, 0, spacing);
    ir.UpdateId(set, id);
    auto spawned = ir.Finish();
    Need(static_cast<bool>(spawned), "full spawn IR was rejected");
    spawn = Move(spawned.Value());

    set = ir.AddDataSet({{2, 1, 1}, {2, 1, 1}});
    const uint32 previous = ir.AddUniform(PlumeIrType::Int);
    const uint32 delta = ir.AddUniform(PlumeIrType::Float);
    ir.EnterStat(ir.AddStatScope("Move"));
    const PlumeIrValue position = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue moved = ir.Compute(PlumeVmOp::Add, {position, ir.Uniform(delta)});
    const PlumeIrValue age = ir.Input(set, PlumeVmComponentKind::Float, 1);
    const PlumeIrValue persistent = ir.Input(set, PlumeVmComponentKind::Int32, 0);
    const PlumeIrValue color = ir.Input(set, PlumeVmComponentKind::Half, 0);
    const PlumeIrValue limit = ir.Compute(PlumeVmOp::I2F, {ir.Uniform(previous)});
    const PlumeIrValue alive = ir.Compute(PlumeVmOp::CmpLt, {age, limit});
    ir.ExitStat();
    ir.AcquireIndex(set, alive);
    ir.Output(set, PlumeVmComponentKind::Float, 0, moved);
    ir.Output(set, PlumeVmComponentKind::Float, 1, age);
    ir.Output(set, PlumeVmComponentKind::Int32, 0, persistent);
    ir.Output(set, PlumeVmComponentKind::Half, 0, color);
    ir.UpdateId(set, persistent);
    auto updated = ir.Finish();
    Need(static_cast<bool>(updated), "full update IR was rejected");
    update = Move(updated.Value());
}

// 포트 kernel(08.28.7절 백엔드 줄): 생성은 색 커브(입력 1·출력 4 — 둘만 씀), 갱신은 curl noise(입력
// 3·출력 3 — 가운데 출력은 쓰지 않음). 출력을 쓰지 않아도 호출은 낸다(효과 명령).
void HlslTestPorts(PlumeIrScript& spawn, PlumeIrScript& update) noexcept {
    const PlumeIrType one[] = {PlumeIrType::Float};
    const PlumeIrType three[] = {PlumeIrType::Float, PlumeIrType::Float, PlumeIrType::Float};
    const PlumeIrType four[] = {PlumeIrType::Float, PlumeIrType::Float, PlumeIrType::Float,
                                PlumeIrType::Float};
    PlumeIrBuilder ir;
    uint16 set = ir.AddDataSet({{3, 0, 0}, {3, 0, 0}});
    const uint32 color = ir.AddExternal(0, "SampleColorCurve", one, four);
    const PlumeIrValue time = ir.ConstantFloat(0.5f);
    const PlumeIrValue sampled = ir.ExternalCall(color, {time});
    const PlumeIrValue red = ir.Project(sampled, 0);
    const PlumeIrValue green = ir.Project(sampled, 1);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, red);
    ir.Output(set, PlumeVmComponentKind::Float, 1, green);
    ir.Output(set, PlumeVmComponentKind::Float, 2, time);
    auto spawned = ir.Finish();
    Need(static_cast<bool>(spawned), "port spawn IR was rejected");
    spawn = Move(spawned.Value());

    set = ir.AddDataSet({{3, 0, 0}, {3, 0, 0}});
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue y = ir.Input(set, PlumeVmComponentKind::Float, 1);
    const PlumeIrValue z = ir.Input(set, PlumeVmComponentKind::Float, 2);
    const uint32 noise = ir.AddExternal(0, "SampleNoiseField", three, three);
    const PlumeIrValue curl = ir.ExternalCall(noise, {x, y, z});
    const PlumeIrValue first = ir.Project(curl, 0);
    const PlumeIrValue third = ir.Project(curl, 2);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, first);
    ir.Output(set, PlumeVmComponentKind::Float, 1, y);
    ir.Output(set, PlumeVmComponentKind::Float, 2, third);
    auto updated = ir.Finish();
    Need(static_cast<bool>(updated), "port update IR was rejected");
    update = Move(updated.Value());
}

// 정보 포트 kernel(08.29.4절): 생성은 sprite GetSubUVDetails(입력 없음 — blend를 남김 mask로),
// 갱신은 mesh GetMeshLocalBounds(int 입력 — 크기 z만 씀)와 MousePosition(bool 입력 — y만 씀).
void HlslTestInfoPorts(PlumeIrScript& spawn, PlumeIrScript& update) noexcept {
    const PlumeIrType subUv[] = {PlumeIrType::Bool, PlumeIrType::Float, PlumeIrType::Float};
    const PlumeIrType meshIndex[] = {PlumeIrType::Int};
    const PlumeIrType nine[] = {PlumeIrType::Float, PlumeIrType::Float, PlumeIrType::Float,
                                PlumeIrType::Float, PlumeIrType::Float, PlumeIrType::Float,
                                PlumeIrType::Float, PlumeIrType::Float, PlumeIrType::Float};
    const PlumeIrType normalizedInput[] = {PlumeIrType::Bool};
    const PlumeIrType two[] = {PlumeIrType::Float, PlumeIrType::Float};
    PlumeIrBuilder ir;
    uint16 set = ir.AddDataSet({{2, 0, 0}, {2, 0, 0}});
    const uint32 details = ir.AddExternal(0, "GetSubUVDetails", Span<const PlumeIrType>(), subUv);
    const PlumeIrValue read = ir.ExternalCall(details, Span<const PlumeIrValue>());
    const PlumeIrValue blend = ir.Project(read, 0);
    const PlumeIrValue sizeX = ir.Project(read, 1);
    const PlumeIrValue sizeY = ir.Project(read, 2);
    ir.AcquireIndex(set, blend);
    ir.Output(set, PlumeVmComponentKind::Float, 0, sizeX);
    ir.Output(set, PlumeVmComponentKind::Float, 1, sizeY);
    auto spawned = ir.Finish();
    Need(static_cast<bool>(spawned), "info port spawn IR was rejected");
    spawn = Move(spawned.Value());

    set = ir.AddDataSet({{2, 0, 0}, {2, 0, 0}});
    const uint32 bounds = ir.AddExternal(0, "GetMeshLocalBounds", meshIndex, nine);
    const uint32 mouse = ir.AddExternal(1, "GetMousePosition", normalizedInput, two);
    const PlumeIrValue index = ir.ConstantInt(1);
    const PlumeIrValue box = ir.ExternalCall(bounds, {index});
    const PlumeIrValue normalized = ir.ConstantBool(true);
    const PlumeIrValue position = ir.ExternalCall(mouse, {normalized});
    const PlumeIrValue sizeZ = ir.Project(box, 8);
    const PlumeIrValue posY = ir.Project(position, 1);
    ir.AcquireIndex(set, normalized);
    ir.Output(set, PlumeVmComponentKind::Float, 0, sizeZ);
    ir.Output(set, PlumeVmComponentKind::Float, 1, posY);
    auto updated = ir.Finish();
    Need(static_cast<bool>(updated), "info port update IR was rejected");
    update = Move(updated.Value());
}

// 배열 포트 kernel(08.30.5절): 생성은 matrix LastIndex → Get16(성분 0·15)과 vec2 Get2(상수 index),
// 갱신은 float Length → IsValidIndex(남김 mask)·Get1, vec3 Get3, color Get4.
void HlslTestArrayPorts(PlumeIrScript& spawn, PlumeIrScript& update) noexcept {
    const PlumeIrType oneInt[] = {PlumeIrType::Int};
    const PlumeIrType oneBool[] = {PlumeIrType::Bool};
    PlumeIrType floats[HlslTestMatrixComponents];
    for (PlumeIrType& type : floats) {
        type = PlumeIrType::Float;
    }

    const auto floatOutputs = [&](usize count) noexcept {
        return Span<const PlumeIrType>(floats, count);
    };
    PlumeIrBuilder ir;
    uint16 set = ir.AddDataSet({{3, 0, 0}, {3, 0, 0}});
    const uint32 lastIndex = ir.AddExternal(0, "LastIndex", Span<const PlumeIrType>(), oneInt);
    const uint32 get16 = ir.AddExternal(0, "Get", oneInt, floatOutputs(HlslTestMatrixComponents));
    const uint32 get2 = ir.AddExternal(1, "Get", oneInt, floatOutputs(2));
    const PlumeIrValue last = ir.Project(ir.ExternalCall(lastIndex, Span<const PlumeIrValue>()), 0);
    const PlumeIrValue matrix = ir.ExternalCall(get16, {last});
    const PlumeIrValue first = ir.Project(matrix, 0);
    const PlumeIrValue fifteenth = ir.Project(matrix, HlslTestMatrixComponents - 1);
    const PlumeIrValue pairIndex = ir.ConstantInt(3);
    const PlumeIrValue pairY = ir.Project(ir.ExternalCall(get2, {pairIndex}), 1);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, first);
    ir.Output(set, PlumeVmComponentKind::Float, 1, fifteenth);
    ir.Output(set, PlumeVmComponentKind::Float, 2, pairY);
    auto spawned = ir.Finish();
    Need(static_cast<bool>(spawned), "array port spawn IR was rejected");
    spawn = Move(spawned.Value());

    set = ir.AddDataSet({{3, 0, 0}, {3, 0, 0}});
    const uint32 length = ir.AddExternal(0, "Length", Span<const PlumeIrType>(), oneInt);
    const uint32 valid = ir.AddExternal(0, "IsValidIndex", oneInt, oneBool);
    const uint32 get1 = ir.AddExternal(0, "Get", oneInt, floatOutputs(1));
    const uint32 get3 = ir.AddExternal(1, "Get", oneInt, floatOutputs(3));
    const uint32 get4 = ir.AddExternal(2, "Get", oneInt, floatOutputs(4));
    const PlumeIrValue count = ir.Project(ir.ExternalCall(length, Span<const PlumeIrValue>()), 0);
    const PlumeIrValue keep = ir.Project(ir.ExternalCall(valid, {count}), 0);
    const PlumeIrValue value = ir.Project(ir.ExternalCall(get1, {count}), 0);
    const PlumeIrValue vectorIndex = ir.ConstantInt(2);
    const PlumeIrValue vectorZ = ir.Project(ir.ExternalCall(get3, {vectorIndex}), 2);
    const PlumeIrValue colorIndex = ir.ConstantInt(0);
    const PlumeIrValue colorW = ir.Project(ir.ExternalCall(get4, {colorIndex}), 3);
    ir.AcquireIndex(set, keep);
    ir.Output(set, PlumeVmComponentKind::Float, 0, value);
    ir.Output(set, PlumeVmComponentKind::Float, 1, vectorZ);
    ir.Output(set, PlumeVmComponentKind::Float, 2, colorW);
    auto updated = ir.Finish();
    Need(static_cast<bool>(updated), "array port update IR was rejected");
    update = Move(updated.Value());
}

// 이미터 속성 kernel(08.31.7절): 생성은 GetLocalSpace(남김 mask), 갱신은 GetBounds(Valid 남김 mask·
// Max z)와 GetFixedBounds(Min x).
void HlslTestEmitterPropertiesPorts(PlumeIrScript& spawn, PlumeIrScript& update) noexcept {
    const PlumeIrType oneBool[] = {PlumeIrType::Bool};
    const PlumeIrType box[] = {PlumeIrType::Bool,  PlumeIrType::Float, PlumeIrType::Float,
                               PlumeIrType::Float, PlumeIrType::Float, PlumeIrType::Float,
                               PlumeIrType::Float};
    PlumeIrBuilder ir;
    uint16 set = ir.AddDataSet({{2, 0, 0}, {2, 0, 0}});
    const uint32 localSpace =
        ir.AddExternal(0, "GetLocalSpace", Span<const PlumeIrType>(), oneBool);
    const PlumeIrValue local =
        ir.Project(ir.ExternalCall(localSpace, Span<const PlumeIrValue>()), 0);
    const PlumeIrValue value = ir.ConstantFloat(1.5f);
    ir.AcquireIndex(set, local);
    ir.Output(set, PlumeVmComponentKind::Float, 0, value);
    ir.Output(set, PlumeVmComponentKind::Float, 1, value);
    auto spawned = ir.Finish();
    Need(static_cast<bool>(spawned), "emitter properties spawn IR was rejected");
    spawn = Move(spawned.Value());

    set = ir.AddDataSet({{2, 0, 0}, {2, 0, 0}});
    const uint32 bounds = ir.AddExternal(0, "GetBounds", Span<const PlumeIrType>(), box);
    const uint32 fixedBounds = ir.AddExternal(0, "GetFixedBounds", Span<const PlumeIrType>(), box);
    const PlumeIrValue current = ir.ExternalCall(bounds, Span<const PlumeIrValue>());
    const PlumeIrValue valid = ir.Project(current, 0);
    const PlumeIrValue maxZ = ir.Project(current, HlslTestBoundsOutputs - 1);
    const PlumeIrValue minX =
        ir.Project(ir.ExternalCall(fixedBounds, Span<const PlumeIrValue>()), 1);
    ir.AcquireIndex(set, valid);
    ir.Output(set, PlumeVmComponentKind::Float, 0, maxZ);
    ir.Output(set, PlumeVmComponentKind::Float, 1, minX);
    auto updated = ir.Finish();
    Need(static_cast<bool>(updated), "emitter properties update IR was rejected");
    update = Move(updated.Value());
}

constexpr PlumeGpuThreadUniform HlslTestFullSpawnThreads[] = {
    {0, PlumeGpuThreadValue::SpawnInterval}, {1, PlumeGpuThreadValue::ExecutionCount}};
constexpr PlumeGpuThreadUniform HlslTestFullUpdateThreads[] = {
    {0, PlumeGpuThreadValue::ExecutionCount}};

PlumeGpuKernelRequest HlslTestRequest(const PlumeIrScript& spawn,
                                      const PlumeIrScript& update) noexcept {
    PlumeGpuKernelRequest request;
    request.spawn = &spawn;
    request.update = &update;
    return request;
}

// 포트 golden 요청이다.
PlumeGpuKernelRequest HlslTestPortRequest(const PlumeIrScript& spawn,
                                          const PlumeIrScript& update) noexcept {
    PlumeGpuKernelRequest request = HlslTestRequest(spawn, update);
    request.spawnExternals = HlslTestPortSpawnExternals;
    request.updateExternals = HlslTestPortUpdateExternals;
    request.includes = HlslTestPortIncludes;
    request.portWords = HlslTestPortWords;
    return request;
}

// 상수만 쓰는 갱신 IR(출력 float 1·int 1)이다. 생성 IR 짝은 HlslTestSpawnFor.
PlumeIrScript HlslTestOpUpdate(PlumeVmOp op) noexcept {
    PlumeIrSignature signature;
    Need(PlumeIrComputeSignature(op, signature), "op has no compute signature");
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 1, 0}, {1, 1, 0}});
    PlumeIrValue operands[PlumeIrMaxComputeInputs];
    for (uint32 position = 0; position < signature.inputCount; ++position) {
        PlumeIrType type = signature.inputs[position];
        if (signature.generic) {
            type = position == 0 ? PlumeIrType::Bool : PlumeIrType::Float;
        }

        operands[position] = type == PlumeIrType::Float ? ir.ConstantFloat(0.5f)
                             : type == PlumeIrType::Int ? ir.ConstantInt(3)
                                                        : ir.ConstantBool(true);
    }

    const PlumeIrValue result =
        ir.Compute(op, Span<const PlumeIrValue>(operands, signature.inputCount));
    ir.AcquireIndex(set, ir.ConstantBool(true));
    const PlumeIrType resultType = signature.generic ? PlumeIrType::Float : signature.result;
    if (resultType == PlumeIrType::Float) {
        ir.Output(set, PlumeVmComponentKind::Float, 0, result);
    } else {
        ir.Output(set, PlumeVmComponentKind::Int32, 0, result);
    }

    auto script = ir.Finish();
    Need(static_cast<bool>(script), "op update IR was rejected");
    return Move(script.Value());
}

PlumeIrScript HlslTestSpawnFor(const uint16 (&outputs)[3]) noexcept {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{0, 0, 0}, {outputs[0], outputs[1], outputs[2]}});
    ir.AcquireIndex(set, ir.ConstantBool(true));
    auto script = ir.Finish();
    Need(static_cast<bool>(script), "empty spawn IR was rejected");
    return Move(script.Value());
}

bool HlslTestContains(StringView text, StringView part) noexcept {
    if (part.ByteCount() > text.ByteCount()) {
        return false;
    }

    for (usize start = 0; start + part.ByteCount() <= text.ByteCount(); ++start) {
        if (StringView(text.Data() + start, part.ByteCount()) == part) {
            return true;
        }
    }

    return false;
}

bool HlslTestIdentifierByte(char byte) noexcept {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
           (byte >= '0' && byte <= '9') || byte == '_';
}

// text의 줄 머리 함수 정의(반환 타입 단어 하나, 공백, 이름, '(')마다 이름이 prefix로 시작하지
// 않는 수다. defined에 정의 수를 센다(08.29.1절 — 포트 include 안 모든 함수는 파일 이름으로 시작).
uint32 HlslTestForeignDefinitions(StringView text, StringView prefix, uint32& defined) noexcept {
    constexpr StringView Returns[] = {"void ",  "uint ", "int ",    "float ", "bool ",
                                      "uint3 ", "int3 ", "float3 ", "float4 "};
    uint32 foreign = 0;
    defined = 0;
    usize start = 0;
    while (start < text.ByteCount()) {
        usize end = start;
        while (end < text.ByteCount() && text.Data()[end] != '\n') {
            ++end;
        }

        const StringView line = text.SliceBytes(start, end - start);
        for (const StringView type : Returns) {
            if (!line.StartsWith(type, StringComparison::CaseSensitive)) {
                continue;
            }

            usize cursor = type.ByteCount();
            while (cursor < line.ByteCount() && HlslTestIdentifierByte(line.Data()[cursor])) {
                ++cursor;
            }

            if (cursor > type.ByteCount() && cursor < line.ByteCount() &&
                line.Data()[cursor] == '(') {
                ++defined;
                const StringView name =
                    line.SliceBytes(type.ByteCount(), cursor - type.ByteCount());
                if (!name.StartsWith(prefix, StringComparison::CaseSensitive)) {
                    ++foreign;
                }
            }
        }

        start = end + 1;
    }

    return foreign;
}

// 주석(// 줄 끝까지)을 뺀 text에서 내장 함수 호출 name(이 바로 앞이 식별자 글자가 아닌 곳)의 수다.
uint32 HlslTestIntrinsicCalls(StringView text, StringView name) noexcept {
    uint32 found = 0;
    bool comment = false;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char byte = text.Data()[index];
        if (byte == '\n') {
            comment = false;
            continue;
        }

        if (comment) {
            continue;
        }

        if (byte == '/' && index + 1 < text.ByteCount() && text.Data()[index + 1] == '/') {
            comment = true;
            continue;
        }

        const usize end = index + name.ByteCount();
        if (end < text.ByteCount() && text.Data()[end] == '(' &&
            StringView(text.Data() + index, name.ByteCount()) == name &&
            (index == 0 || !HlslTestIdentifierByte(text.Data()[index - 1]))) {
            ++found;
        }
    }

    return found;
}

// 시뮬레이션 단계 golden(08.32-Pu10aSimulationStages.ko.md 8.32.10절)의 단계 수·포트 include·외부
// 칸이다. DirectSet 단계는 배열 포트 IsValidIndex를 부른다(입자에 닿지 않는 효과 명령).
constexpr usize HlslTestStageCount = 7;
constexpr StringView HlslTestStageIncludes[] = {"/Engine/Private/Plume/Ports/PlumeArrayPort.rsh"};
constexpr PlumeGpuKernelExternal HlslTestStageExternals[] = {{"PlumeArrayPort_IsValidIndex", 0}};
constexpr uint32 HlslTestStageWords = 2;
constexpr PlumeGpuThreadUniform HlslTestStagePartialThreads[] = {
    {0, PlumeGpuThreadValue::StageIteration}, {1, PlumeGpuThreadValue::ExecutionCount}};
constexpr PlumeGpuThreadUniform HlslTestStageWatchThreads[] = {
    {0, PlumeGpuThreadValue::StageNumLoops}};
constexpr PlumeGpuThreadUniform HlslTestStageGridThreads[] = {
    {0, PlumeGpuThreadValue::StageLoop}, {1, PlumeGpuThreadValue::StageNumIterations}};
constexpr PlumeGpuThreadUniform HlslTestStageVolumeThreads[] = {
    {0, PlumeGpuThreadValue::ExecutionCount}};
// 단계 1의 부분 쓰기 row 자리(float 1·half 0)와 상태 범위다.
constexpr uint16 HlslTestStagePartialSlots[] = {1, 3};
constexpr int32 HlslTestStageStateMin = -3;
constexpr int32 HlslTestStageStateMax = 5;
constexpr uint32 HlslTestStageUniformSlots[HlslTestStageCount] = {3, 0, 1, 1, 2, 1, 0};
constexpr StringView HlslTestStageCountTemplate =
    "Plume HLSL backend: {Count} simulation stages exceed the limit {Limit}";
constexpr StringView HlslTestStageMissingTemplate =
    "Plume HLSL backend: {Stage} has no IR or stage info";
constexpr StringView HlslTestStageDataPortTemplate =
    "Plume HLSL backend cannot iterate {Stage} over a data port yet";
constexpr StringView HlslTestStageSourceTemplate =
    "Plume HLSL backend: {Stage} has an unknown iteration source";
constexpr StringView HlslTestStageFlagsTemplate =
    "Plume HLSL backend: {Stage} has contradictory write flags";
constexpr StringView HlslTestStageLayoutTemplate =
    "Plume HLSL backend: {Stage} needs the update output layout for data set 0";
constexpr StringView HlslTestStageSlotsTemplate =
    "Plume HLSL backend: {Stage} lists partial write slots but doesn't update its particles "
    "partially";
constexpr StringView HlslTestStageSlotOrderTemplate =
    "Plume HLSL backend: {Stage} partial write slot {Slot} is outside {Count} components or out of "
    "order";
constexpr StringView HlslTestStageStateTemplate =
    "Plume HLSL backend: {Stage} state iteration component {Component} is outside {Count} int "
    "components";
constexpr StringView HlslTestStageDirectTemplate =
    "Plume HLSL backend: {Stage} iterates a direct set but touches the particle data set "
    "(instruction {Index})";
constexpr StringView HlslTestStagePartialTemplate =
    "Plume HLSL backend: {Stage} partial write slot {Slot} has no output";
constexpr StringView HlslTestStageRowTemplate =
    "Plume HLSL backend: {Stage} writes row slot {Slot} {Count} times (each slot needs one output)";
constexpr StringView HlslTestStageIdTemplate =
    "Plume HLSL backend: {Stage} kills particles without updating their persistent IDs";
constexpr StringView HlslTestThreadUnknownTemplate =
    "Plume HLSL backend: {Side} thread uniform slot {Slot} has the unknown value {Value}";
constexpr StringView HlslTestSpawnStageValueTemplate =
    "Plume HLSL backend: spawn thread uniform slot {Slot} is a simulation stage value";
constexpr StringView HlslTestStageThreadTemplate =
    "Plume HLSL backend: {Side} thread uniform slot {Slot} must be the execution count or a stage "
    "iteration value";
constexpr StringView HlslTestThreadTypeTemplate =
    "Plume HLSL backend: {Side} thread uniform slot {Slot} has type {Type}";
constexpr StringView HlslTestThreadTwiceTemplate =
    "Plume HLSL backend: {Side} thread uniform slot {Slot} is listed twice";
constexpr StringView HlslTestAcquireIdTemplate =
    "Plume HLSL backend: {Side} IR acquires a persistent ID (instruction {Index})";
constexpr StringView HlslTestNoAdvanceTemplate =
    "Plume HLSL backend: {Side} IR reads the particle data set without advancing (instruction "
    "{Index})";

// 단계 정보다(원천·쓰기 플래그 — 나머지는 기본값).
PlumeCompiledSimStageInfo HlslTestStageInfo(PlumeIterationSource source, bool writes, bool alive,
                                            bool partial) noexcept {
    PlumeCompiledSimStageInfo info(TestAllocator());
    info.source = source;
    info.writesParticles = writes;
    info.writesAlive = alive;
    info.partialParticleUpdate = partial;
    return info;
}

// 단계 IR을 끝낸다(입자 데이터셋 0 layout은 HlslTestFull과 같은 {2, 1, 1}).
PlumeIrScript HlslTestStageFinish(PlumeIrBuilder& ir) noexcept {
    auto script = ir.Finish();
    Need(static_cast<bool>(script), "simulation stage IR was rejected");
    return Move(script.Value());
}

// 입력을 그대로 넘기는 Particles 단계 IR이다(성분 셋 또는 넷 — half가 거짓이면 half 0을 쓰지
// 않음, updateId가 참이면 int 0으로 ID 표를 고침). 검사 시험이 쓴다.
PlumeIrScript HlslTestStageCopyIr(bool half, bool updateId) noexcept {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{2, 1, 1}, {2, 1, 1}});
    const PlumeIrValue position = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue age = ir.Input(set, PlumeVmComponentKind::Float, 1);
    const PlumeIrValue persistent = ir.Input(set, PlumeVmComponentKind::Int32, 0);
    const PlumeIrValue color = ir.Input(set, PlumeVmComponentKind::Half, 0);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, position);
    ir.Output(set, PlumeVmComponentKind::Float, 1, age);
    ir.Output(set, PlumeVmComponentKind::Int32, 0, persistent);
    if (half) {
        ir.Output(set, PlumeVmComponentKind::Half, 0, color);
    }

    if (updateId) {
        ir.UpdateId(set, persistent);
    }

    return HlslTestStageFinish(ir);
}

// 시뮬레이션 단계 kernel(골든 SimStages.hlsl — 8.32.10절): 생성·갱신은 HlslTestFull(영속 ID)이고
// 단계 일곱은
// 1 Particles 부분 쓰기(float 1·half 0) + 상태 반복(int 0, −3–5) + 반복 번호·ExecutionCount·단계
//   uniform,
// 2 Particles 죽임(난수 남김 mask — 압축과 버린 행 ID −1),
// 3 Particles 행 전체(단계 uniform 더하기 — 압축 없는 저장),
// 4 Particles 쓰지 않음 + 상태 반복(int 최솟값–0 — 효과 명령이 모두 걸러져 함수가 빔),
// 5 DirectSet 2D NumThreadsNoClipping(묶음 번호·반복 수를 포트에),
// 6 DirectSet 3D NumThreads(행 번호·ExecutionCount를 포트에 — 자름),
// 7 DirectSet 1D NumGroups(행 번호를 포트에)다.
struct HlslTestStageKernel {
    HlslTestStageKernel() noexcept : infos(TestAllocator()) {
    }

    PlumeIrScript spawn;
    PlumeIrScript update;
    PlumeIrScript scripts[HlslTestStageCount];
    Array<PlumeCompiledSimStageInfo> infos;
    PlumeGpuKernelStage stages[HlslTestStageCount];
};

void HlslTestStageScripts(PlumeIrScript (&scripts)[HlslTestStageCount]) noexcept {
    const PlumeIrType oneInt[] = {PlumeIrType::Int};
    const PlumeIrType oneBool[] = {PlumeIrType::Bool};
    PlumeIrBuilder ir;

    // 1: 부분 쓰기 + 상태 반복.
    uint16 set = ir.AddDataSet({{2, 1, 1}, {2, 1, 1}});
    const uint32 iteration = ir.AddUniform(PlumeIrType::Int);
    const uint32 executions = ir.AddUniform(PlumeIrType::Int);
    const uint32 rate = ir.AddUniform(PlumeIrType::Float);
    const PlumeIrValue position = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue age = ir.Input(set, PlumeVmComponentKind::Float, 1);
    const PlumeIrValue persistent = ir.Input(set, PlumeVmComponentKind::Int32, 0);
    const PlumeIrValue pass = ir.Uniform(iteration);
    const PlumeIrValue count = ir.Uniform(executions);
    const PlumeIrValue grow = ir.Uniform(rate);
    const PlumeIrValue passFloat = ir.Compute(PlumeVmOp::I2F, {pass});
    const PlumeIrValue older = ir.Compute(PlumeVmOp::Add, {age, grow});
    const PlumeIrValue countFloat = ir.Compute(PlumeVmOp::I2F, {count});
    const PlumeIrValue tint = ir.Compute(PlumeVmOp::Add, {passFloat, countFloat});
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, position);
    ir.Output(set, PlumeVmComponentKind::Float, 1, older);
    ir.Output(set, PlumeVmComponentKind::Int32, 0, persistent);
    ir.Output(set, PlumeVmComponentKind::Half, 0, tint);
    ir.UpdateId(set, persistent);
    scripts[0] = HlslTestStageFinish(ir);

    // 2: 죽임.
    set = ir.AddDataSet({{2, 1, 1}, {2, 1, 1}});
    const PlumeIrValue killedPosition = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue killedAge = ir.Input(set, PlumeVmComponentKind::Float, 1);
    const PlumeIrValue killedId = ir.Input(set, PlumeVmComponentKind::Int32, 0);
    const PlumeIrValue killedColor = ir.Input(set, PlumeVmComponentKind::Half, 0);
    const PlumeIrValue half = ir.ConstantFloat(0.5f);
    const PlumeIrValue chance = ir.Compute(PlumeVmOp::Random, {half});
    ir.AcquireIndex(set, ir.Compute(PlumeVmOp::CmpLt, {chance, half}));
    ir.Output(set, PlumeVmComponentKind::Float, 0, killedPosition);
    ir.Output(set, PlumeVmComponentKind::Float, 1, killedAge);
    ir.Output(set, PlumeVmComponentKind::Int32, 0, killedId);
    ir.Output(set, PlumeVmComponentKind::Half, 0, killedColor);
    ir.UpdateId(set, killedId);
    scripts[1] = HlslTestStageFinish(ir);

    // 3: 행 전체.
    set = ir.AddDataSet({{2, 1, 1}, {2, 1, 1}});
    const uint32 offset = ir.AddUniform(PlumeIrType::Float);
    const PlumeIrValue start = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue shift = ir.Uniform(offset);
    const PlumeIrValue moved = ir.Compute(PlumeVmOp::Add, {start, shift});
    const PlumeIrValue wholeAge = ir.Input(set, PlumeVmComponentKind::Float, 1);
    const PlumeIrValue wholeId = ir.Input(set, PlumeVmComponentKind::Int32, 0);
    const PlumeIrValue wholeColor = ir.Input(set, PlumeVmComponentKind::Half, 0);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, moved);
    ir.Output(set, PlumeVmComponentKind::Float, 1, wholeAge);
    ir.Output(set, PlumeVmComponentKind::Int32, 0, wholeId);
    ir.Output(set, PlumeVmComponentKind::Half, 0, wholeColor);
    ir.UpdateId(set, wholeId);
    scripts[2] = HlslTestStageFinish(ir);

    // 4: 쓰지 않음 + 상태 반복(입력 복사와 쓰지 않는 묶음 수 slot — 효과 명령이 모두 걸러짐).
    set = ir.AddDataSet({{2, 1, 1}, {2, 1, 1}});
    static_cast<void>(ir.AddUniform(PlumeIrType::Int));
    const PlumeIrValue watchPosition = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue watchAge = ir.Input(set, PlumeVmComponentKind::Float, 1);
    const PlumeIrValue watchId = ir.Input(set, PlumeVmComponentKind::Int32, 0);
    const PlumeIrValue watchColor = ir.Input(set, PlumeVmComponentKind::Half, 0);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, watchPosition);
    ir.Output(set, PlumeVmComponentKind::Float, 1, watchAge);
    ir.Output(set, PlumeVmComponentKind::Int32, 0, watchId);
    ir.Output(set, PlumeVmComponentKind::Half, 0, watchColor);
    ir.UpdateId(set, watchId);
    scripts[3] = HlslTestStageFinish(ir);

    // 5: DirectSet 2D — 묶음 번호·반복 수.
    static_cast<void>(ir.AddDataSet({{2, 1, 1}, {2, 1, 1}}));
    const uint32 loop = ir.AddUniform(PlumeIrType::Int);
    const uint32 iterations = ir.AddUniform(PlumeIrType::Int);
    uint32 valid = ir.AddExternal(0, "IsValidIndex", oneInt, oneBool);
    const PlumeIrValue loopIndex = ir.Uniform(loop);
    static_cast<void>(ir.ExternalCall(valid, {loopIndex}));
    const PlumeIrValue iterationCount = ir.Uniform(iterations);
    static_cast<void>(ir.ExternalCall(valid, {iterationCount}));
    scripts[4] = HlslTestStageFinish(ir);

    // 6: DirectSet 3D — 행 번호·ExecutionCount.
    static_cast<void>(ir.AddDataSet({{2, 1, 1}, {2, 1, 1}}));
    const uint32 elements = ir.AddUniform(PlumeIrType::Int);
    valid = ir.AddExternal(0, "IsValidIndex", oneInt, oneBool);
    const PlumeIrValue element = ir.ExecIndex();
    static_cast<void>(ir.ExternalCall(valid, {element}));
    const PlumeIrValue elementCount = ir.Uniform(elements);
    static_cast<void>(ir.ExternalCall(valid, {elementCount}));
    scripts[5] = HlslTestStageFinish(ir);

    // 7: DirectSet 1D — 행 번호.
    static_cast<void>(ir.AddDataSet({{2, 1, 1}, {2, 1, 1}}));
    valid = ir.AddExternal(0, "IsValidIndex", oneInt, oneBool);
    const PlumeIrValue cell = ir.ExecIndex();
    static_cast<void>(ir.ExternalCall(valid, {cell}));
    scripts[6] = HlslTestStageFinish(ir);
}

void HlslTestBuildStages(HlslTestStageKernel& kernel) noexcept {
    HlslTestFull(kernel.spawn, kernel.update);
    HlslTestStageScripts(kernel.scripts);
    kernel.infos.Clear();
    PlumeCompiledSimStageInfo partial =
        HlslTestStageInfo(PlumeIterationSource::Particles, true, false, true);
    partial.stateIteration = true;
    partial.stateComponent = 0;
    partial.stateMin = HlslTestStageStateMin;
    partial.stateMax = HlslTestStageStateMax;
    PlumeCompiledSimStageInfo watch =
        HlslTestStageInfo(PlumeIterationSource::Particles, false, false, false);
    watch.stateIteration = true;
    watch.stateComponent = 0;
    watch.stateMin = NumericLimits<int32>::Min();
    watch.stateMax = 0;
    PlumeCompiledSimStageInfo grid =
        HlslTestStageInfo(PlumeIterationSource::DirectSet, false, false, false);
    grid.dispatchType = PlumeGpuDispatchType::TwoD;
    grid.elementType = PlumeDirectDispatchElementType::NumThreadsNoClipping;
    PlumeCompiledSimStageInfo volume =
        HlslTestStageInfo(PlumeIterationSource::DirectSet, false, false, false);
    volume.dispatchType = PlumeGpuDispatchType::ThreeD;
    volume.elementType = PlumeDirectDispatchElementType::NumThreads;
    PlumeCompiledSimStageInfo line =
        HlslTestStageInfo(PlumeIterationSource::DirectSet, false, false, false);
    line.dispatchType = PlumeGpuDispatchType::OneD;
    line.elementType = PlumeDirectDispatchElementType::NumGroups;
    const bool pushed =
        kernel.infos.TryPushBack(Move(partial)) &&
        kernel.infos.TryPushBack(
            HlslTestStageInfo(PlumeIterationSource::Particles, true, true, false)) &&
        kernel.infos.TryPushBack(
            HlslTestStageInfo(PlumeIterationSource::Particles, true, false, false)) &&
        kernel.infos.TryPushBack(Move(watch)) && kernel.infos.TryPushBack(Move(grid)) &&
        kernel.infos.TryPushBack(Move(volume)) && kernel.infos.TryPushBack(Move(line));
    Need(pushed, "simulation stage infos did not fit");
    const Span<const PlumeGpuThreadUniform> threads[HlslTestStageCount] = {
        HlslTestStagePartialThreads, {}, {}, HlslTestStageWatchThreads, HlslTestStageGridThreads,
        HlslTestStageVolumeThreads,  {}};
    for (usize index = 0; index < HlslTestStageCount; ++index) {
        PlumeGpuKernelStage& stage = kernel.stages[index];
        stage.ir = &kernel.scripts[index];
        stage.info = &kernel.infos[index];
        stage.threadUniforms = threads[index];
        stage.externals = kernel.infos[index].source == PlumeIterationSource::DirectSet
                              ? Span<const PlumeGpuKernelExternal>(HlslTestStageExternals)
                              : Span<const PlumeGpuKernelExternal>();
        stage.partialSlots =
            index == 0 ? Span<const uint16>(HlslTestStagePartialSlots) : Span<const uint16>();
    }
}

PlumeGpuKernelRequest HlslTestStageRequest(const HlslTestStageKernel& kernel) noexcept {
    PlumeGpuKernelRequest request = HlslTestRequest(kernel.spawn, kernel.update);
    request.spawnThreadUniforms = HlslTestFullSpawnThreads;
    request.updateThreadUniforms = HlslTestFullUpdateThreads;
    request.includes = HlslTestStageIncludes;
    request.portWords = HlslTestStageWords;
    request.stages = kernel.stages;
    return request;
}

} // namespace

TEST(PlumeCompiler_HlslMinimalGolden) {
    PlumeIrScript spawn;
    PlumeIrScript update;
    HlslTestMinimal(spawn, update);
    auto kernel = CompilePlumeIrToHlsl(HlslTestRequest(spawn, update));
    REQUIRE(static_cast<bool>(kernel));
    CHECK(HlslTestMatchesGolden("Minimal.hlsl", kernel.Value().source.View()));
    const PlumeGpuKernelInfo& info = kernel.Value().info;
    CHECK(info.floatComponents == 1);
    CHECK(info.intComponents == 0);
    CHECK(info.halfComponents == 0);
    CHECK(info.spawnUniformSlots == 0);
    CHECK(info.updateUniformSlots == 0);
    CHECK(!info.usesIds);
    CHECK(!info.usesCompaction);
    CHECK(!info.usesNoise);
    CHECK(!info.usesRandom);
    CHECK(info.portWords == 0);
}

TEST(PlumeCompiler_HlslPortsGolden) {
    // 포트 GPU 함수(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절 5항): 정의 둘, include 차례, base
    // 상수, 출력 이름, 쓰지 않는 출력도 받는 호출.
    PlumeIrScript spawn;
    PlumeIrScript update;
    HlslTestPorts(spawn, update);
    const PlumeGpuKernelRequest request = HlslTestPortRequest(spawn, update);
    auto kernel = CompilePlumeIrToHlsl(request);
    REQUIRE(static_cast<bool>(kernel));
    CHECK(HlslTestMatchesGolden("Ports.hlsl", kernel.Value().source.View()));
    CHECK(kernel.Value().info.portWords == HlslTestPortWords);
    CHECK(kernel.Value().info.floatComponents == 3);
    auto again = CompilePlumeIrToHlsl(request);
    REQUIRE(static_cast<bool>(again));
    CHECK(again.Value().source.View() == kernel.Value().source.View());
}

TEST(PlumeCompiler_HlslInfoPortsGolden) {
    // 정보 포트 GPU 함수(08.29-Pu9g2InfoPortsGpu.ko.md 8.29.4절): 입력 없는 호출, int·bool 입력,
    // 플러그인 include(/Plugin/…가 /Engine/… 뒤 — byte 순), 상수가 아닌 남김 mask.
    PlumeIrScript spawn;
    PlumeIrScript update;
    HlslTestInfoPorts(spawn, update);
    PlumeGpuKernelRequest request = HlslTestRequest(spawn, update);
    request.spawnExternals = HlslTestInfoSpawnExternals;
    request.updateExternals = HlslTestInfoUpdateExternals;
    request.includes = HlslTestInfoIncludes;
    request.portWords = HlslTestInfoWords;
    auto kernel = CompilePlumeIrToHlsl(request);
    REQUIRE(static_cast<bool>(kernel));
    CHECK(HlslTestMatchesGolden("InfoPorts.hlsl", kernel.Value().source.View()));
    CHECK(kernel.Value().info.portWords == HlslTestInfoWords);
    CHECK(kernel.Value().info.floatComponents == 2);
}

TEST(PlumeCompiler_HlslArrayPortsGolden) {
    // 배열 포트 GPU 읽기(08.30-Pu9g3ArrayPortsGpuRead.ko.md 8.30.5절): Get1·2·3·4·16과
    // Length·IsValidIndex·LastIndex를 모두 부른다(ESSL은 부르지 않는 함수를 버리므로 golden이 모든
    // 함수를 부른다 — 8.28.7절).
    PlumeIrScript spawn;
    PlumeIrScript update;
    HlslTestArrayPorts(spawn, update);
    PlumeGpuKernelRequest request = HlslTestRequest(spawn, update);
    request.spawnExternals = HlslTestArraySpawnExternals;
    request.updateExternals = HlslTestArrayUpdateExternals;
    request.includes = HlslTestArrayIncludes;
    request.portWords = HlslTestArrayWords;
    auto kernel = CompilePlumeIrToHlsl(request);
    REQUIRE(static_cast<bool>(kernel));
    CHECK(HlslTestMatchesGolden("ArrayPorts.hlsl", kernel.Value().source.View()));
    CHECK(kernel.Value().info.portWords == HlslTestArrayWords);
    CHECK(kernel.Value().info.floatComponents == 3);
}

TEST(PlumeCompiler_HlslEmitterPropertiesGolden) {
    // 이미터 속성 GPU 함수(08.31-Pu9g4EmitterPropertiesGpu.ko.md 8.31.7절): 읽기 셋을 모두 부르고,
    // 같은 포트를 두 쪽이 부르면 칸 둘(생성 base 0, 갱신 base 15).
    PlumeIrScript spawn;
    PlumeIrScript update;
    HlslTestEmitterPropertiesPorts(spawn, update);
    PlumeGpuKernelRequest request = HlslTestRequest(spawn, update);
    request.spawnExternals = HlslTestEmitterPropertiesSpawnExternals;
    request.updateExternals = HlslTestEmitterPropertiesUpdateExternals;
    request.includes = HlslTestEmitterPropertiesIncludes;
    request.portWords = HlslTestEmitterPropertiesWords;
    auto kernel = CompilePlumeIrToHlsl(request);
    REQUIRE(static_cast<bool>(kernel));
    CHECK(HlslTestMatchesGolden("EmitterPropertiesPort.hlsl", kernel.Value().source.View()));
    CHECK(kernel.Value().info.portWords == HlslTestEmitterPropertiesWords);
    CHECK(kernel.Value().info.floatComponents == 2);
}

TEST(PlumeCompiler_HlslRejectsBadPorts) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeIrScript spawn;
    PlumeIrScript update;
    HlslTestPorts(spawn, update);

    // 외부 칸 수가 IR과 다름.
    {
        PlumeGpuKernelRequest request = HlslTestPortRequest(spawn, update);
        request.updateExternals = {};
        auto rejected = CompilePlumeIrToHlsl(request);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
        CHECK(logs.CountWith(LogLevel::Error, HlslTestExternalCountTemplate,
                             "Side=update;Expected=1;Count=0;") == 1);
    }

    // base가 포트 구역 밖.
    {
        const PlumeGpuKernelExternal outside[] = {{"PlumeCurlNoisePort_SampleNoiseField", 7}};
        PlumeGpuKernelRequest request = HlslTestPortRequest(spawn, update);
        request.updateExternals = outside;
        auto rejected = CompilePlumeIrToHlsl(request);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
        CHECK(logs.CountWith(LogLevel::Error, HlslTestPortBaseTemplate,
                             "Side=update;Index=0;Base=7;Words=7;") == 1);
    }

    // 포트 word 한도.
    {
        PlumeGpuKernelRequest request = HlslTestPortRequest(spawn, update);
        request.portWords = PlumeGpuKernelMaxPortWords + 1;
        auto rejected = CompilePlumeIrToHlsl(request);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
        CHECK(logs.Count(LogLevel::Error, HlslTestPortWordsTemplate) == 1);
    }

    // include: 차례 거꾸로, 같은 것 둘, 빔, /로 시작 안 함.
    const StringView reversed[] = {HlslTestPortIncludes[1], HlslTestPortIncludes[0]};
    const StringView repeated[] = {HlslTestPortIncludes[0], HlslTestPortIncludes[0]};
    const StringView empty[] = {StringView()};
    const StringView relative[] = {"Engine/Private/Plume/Ports/PlumeCurvePort.rsh"};
    const Span<const StringView> bad[] = {reversed, repeated, empty, relative};
    for (const Span<const StringView> includes : bad) {
        PlumeGpuKernelRequest request = HlslTestPortRequest(spawn, update);
        request.includes = includes;
        auto rejected = CompilePlumeIrToHlsl(request);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(logs.Count(LogLevel::Error, HlslTestIncludeTemplate) == 4);
}

TEST(PlumeCompiler_HlslFullGolden) {
    PlumeIrScript spawn;
    PlumeIrScript update;
    HlslTestFull(spawn, update);
    PlumeGpuKernelRequest request = HlslTestRequest(spawn, update);
    request.spawnThreadUniforms = HlslTestFullSpawnThreads;
    request.updateThreadUniforms = HlslTestFullUpdateThreads;
    auto kernel = CompilePlumeIrToHlsl(request);
    REQUIRE(static_cast<bool>(kernel));
    CHECK(HlslTestMatchesGolden("Full.hlsl", kernel.Value().source.View()));
    const PlumeGpuKernelInfo& info = kernel.Value().info;
    CHECK(info.floatComponents == 2);
    CHECK(info.intComponents == 1);
    CHECK(info.halfComponents == 1);
    CHECK(info.spawnUniformSlots == 3);
    CHECK(info.updateUniformSlots == 2);
    CHECK(info.usesIds);
    CHECK(info.usesCompaction);
    CHECK(info.usesNoise);
    CHECK(info.usesRandom);

    // 같은 요청은 같은 byte다.
    auto again = CompilePlumeIrToHlsl(request);
    REQUIRE(static_cast<bool>(again));
    CHECK(again.Value().source.View() == kernel.Value().source.View());
}

TEST(PlumeCompiler_HlslRejectsGpuGaps) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeIrScript spawn;
    PlumeIrScript update;
    HlslTestMinimal(spawn, update);

    // GPU 함수가 없는 외부 함수 호출(빈 hlsl 칸 — 08.28.2절 2항).
    PlumeIrBuilder ir;
    uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const PlumeIrType inputs[] = {PlumeIrType::Float};
    const PlumeIrType outputs[] = {PlumeIrType::Float};
    const uint32 external = ir.AddExternal(0, "SampleCurve", inputs, outputs);
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue sampled = ir.Project(ir.ExternalCall(external, {x}), 0);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, sampled);
    auto calling = ir.Finish();
    REQUIRE(static_cast<bool>(calling));
    const PlumeGpuKernelExternal missing[] = {{StringView(), 0}};
    PlumeGpuKernelRequest request = HlslTestRequest(spawn, calling.Value());
    request.updateExternals = missing;
    auto rejected = CompilePlumeIrToHlsl(request);
    CHECK(!rejected && rejected.Error() == ErrorCode::Unsupported);
    CHECK(logs.CountWith(LogLevel::Error, HlslTestExternalTemplate,
                         "Name=SampleCurve;Side=update;Index=1;") == 1);

    // 이벤트 데이터셋(1 이상).
    set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const uint16 events = ir.AddDataSet({{0, 0, 0}, {1, 0, 0}});
    const PlumeIrValue y = ir.Input(set, PlumeVmComponentKind::Float, 0);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, y);
    ir.AcquireIndex(events, ir.ConstantBool(true));
    ir.Output(events, PlumeVmComponentKind::Float, 0, y);
    auto eventing = ir.Finish();
    REQUIRE(static_cast<bool>(eventing));
    rejected = CompilePlumeIrToHlsl(HlslTestRequest(spawn, eventing.Value()));
    CHECK(!rejected && rejected.Error() == ErrorCode::Unsupported);
    CHECK(logs.Count(LogLevel::Error, HlslTestEventTemplate) == 1);
}

TEST(PlumeCompiler_HlslRejectsBadScripts) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeIrScript spawn;
    PlumeIrScript update;
    HlslTestMinimal(spawn, update);

    // IR이 없음.
    PlumeGpuKernelRequest request;
    request.update = &update;
    auto rejected = CompilePlumeIrToHlsl(request);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    // 갱신 IR 입력 ≠ 출력.
    PlumeIrBuilder ir;
    uint16 set = ir.AddDataSet({{2, 0, 0}, {1, 0, 0}});
    ir.AcquireIndex(set, ir.ConstantBool(true));
    auto uneven = ir.Finish();
    REQUIRE(static_cast<bool>(uneven));
    rejected = CompilePlumeIrToHlsl(HlslTestRequest(spawn, uneven.Value()));
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    // 생성 IR 출력 ≠ 갱신 IR 출력.
    const uint16 wider[3] = {2, 0, 0};
    const PlumeIrScript wideSpawn = HlslTestSpawnFor(wider);
    rejected = CompilePlumeIrToHlsl(HlslTestRequest(wideSpawn, update));
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    // 생성 IR이 입자 데이터를 읽음.
    set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const PlumeIrValue read = ir.Input(set, PlumeVmComponentKind::Float, 0);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, read);
    auto reading = ir.Finish();
    REQUIRE(static_cast<bool>(reading));
    rejected = CompilePlumeIrToHlsl(HlslTestRequest(reading.Value(), update));
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    // 갱신 IR의 noAdvance 입력.
    set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const PlumeIrValue first = ir.Input(set, PlumeVmComponentKind::Float, 0, true);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, first);
    auto fixed = ir.Finish();
    REQUIRE(static_cast<bool>(fixed));
    rejected = CompilePlumeIrToHlsl(HlslTestRequest(spawn, fixed.Value()));
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    // 갱신 IR의 AcquireId.
    set = ir.AddDataSet({{1, 1, 0}, {1, 1, 0}});
    const PlumeIrValue acquired = ir.Project(ir.AcquireId(set), 0);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Int32, 0, acquired);
    auto acquiring = ir.Finish();
    REQUIRE(static_cast<bool>(acquiring));
    const uint16 withInt[3] = {1, 1, 0};
    const PlumeIrScript intSpawn = HlslTestSpawnFor(withInt);
    rejected = CompilePlumeIrToHlsl(HlslTestRequest(intSpawn, acquiring.Value()));
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
}

TEST(PlumeCompiler_HlslRejectsBadThreadUniforms) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeIrScript spawn;
    PlumeIrScript update;
    HlslTestFull(spawn, update);
    PlumeGpuKernelRequest request = HlslTestRequest(spawn, update);

    // slot 밖.
    const PlumeGpuThreadUniform outside[] = {{3, PlumeGpuThreadValue::SpawnInterval}};
    request.spawnThreadUniforms = outside;
    auto rejected = CompilePlumeIrToHlsl(request);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    // 같은 slot 둘.
    const PlumeGpuThreadUniform twice[] = {{0, PlumeGpuThreadValue::SpawnInterval},
                                           {0, PlumeGpuThreadValue::InterpStartDt}};
    request.spawnThreadUniforms = twice;
    rejected = CompilePlumeIrToHlsl(request);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    // 형 불일치(slot 0은 Float인데 SpawnGroup은 Int).
    const PlumeGpuThreadUniform mistyped[] = {{0, PlumeGpuThreadValue::SpawnGroup}};
    request.spawnThreadUniforms = mistyped;
    rejected = CompilePlumeIrToHlsl(request);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    // 갱신 쪽은 ExecutionCount만(slot 1은 Float이라 형은 맞음).
    request.spawnThreadUniforms = HlslTestFullSpawnThreads;
    const PlumeGpuThreadUniform updateInterval[] = {{1, PlumeGpuThreadValue::SpawnInterval}};
    request.updateThreadUniforms = updateInterval;
    rejected = CompilePlumeIrToHlsl(request);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    // 바른 표는 통과한다.
    request.updateThreadUniforms = HlslTestFullUpdateThreads;
    CHECK(static_cast<bool>(CompilePlumeIrToHlsl(request)));
}

// thread uniform 다섯(8.26.5절)이 모두 생성 thread의 PlumeSpawnInfo 칸으로 읽히고 slot uniform
// 읽기로 나오지 않는다.
TEST(PlumeCompiler_HlslThreadUniformsReadSpawnInfo) {
    PlumeIrBuilder ir;
    uint16 set = ir.AddDataSet({{0, 0, 0}, {2, 3, 0}});
    const uint32 executions = ir.AddUniform(PlumeIrType::Int);
    const uint32 interval = ir.AddUniform(PlumeIrType::Float);
    const uint32 startDt = ir.AddUniform(PlumeIrType::Float);
    const uint32 group = ir.AddUniform(PlumeIrType::Int);
    const uint32 total = ir.AddUniform(PlumeIrType::Int);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, ir.Uniform(interval));
    ir.Output(set, PlumeVmComponentKind::Float, 1, ir.Uniform(startDt));
    ir.Output(set, PlumeVmComponentKind::Int32, 0, ir.Uniform(executions));
    ir.Output(set, PlumeVmComponentKind::Int32, 1, ir.Uniform(group));
    ir.Output(set, PlumeVmComponentKind::Int32, 2, ir.Uniform(total));
    auto spawned = ir.Finish();
    REQUIRE(static_cast<bool>(spawned));

    set = ir.AddDataSet({{2, 3, 0}, {2, 3, 0}});
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, ir.Input(set, PlumeVmComponentKind::Float, 0));
    auto updated = ir.Finish();
    REQUIRE(static_cast<bool>(updated));

    const PlumeGpuThreadUniform threads[] = {{0, PlumeGpuThreadValue::ExecutionCount},
                                             {1, PlumeGpuThreadValue::SpawnInterval},
                                             {2, PlumeGpuThreadValue::InterpStartDt},
                                             {3, PlumeGpuThreadValue::SpawnGroup},
                                             {4, PlumeGpuThreadValue::TotalSpawnedParticles}};
    PlumeGpuKernelRequest request = HlslTestRequest(spawned.Value(), updated.Value());
    request.spawnThreadUniforms = threads;
    auto kernel = CompilePlumeIrToHlsl(request);
    REQUIRE(static_cast<bool>(kernel));
    const StringView source = kernel.Value().source.View();
    CHECK(HlslTestContains(source, "= info.executionCount;"));
    CHECK(HlslTestContains(source, "= info.spawnInterval;"));
    CHECK(HlslTestContains(source, "= info.interpStartDt;"));
    CHECK(HlslTestContains(source, "= info.spawnGroup;"));
    CHECK(HlslTestContains(source, "= info.totalSpawnedParticles;"));
    CHECK(!HlslTestContains(source, "PlumeSpawnUniform("));
    CHECK(kernel.Value().info.spawnUniformSlots == 5);
}

TEST(PlumeCompiler_HlslOpCoverage) {
    String ops(TestAllocator());
    REQUIRE(HlslTestReadSource(HlslTestOpsPath, ops));
    const uint16 outputs[3] = {1, 1, 0};
    const PlumeIrScript spawn = HlslTestSpawnFor(outputs);
    uint32 covered = 0;
    for (uint16 code = 0; code < PlumeVmOpCount; ++code) {
        const PlumeVmOp op = static_cast<PlumeVmOp>(code);
        const PlumeVmOpInfo& opInfo = PlumeVmOpInfoOf(op);
        if (opInfo.form != PlumeVmOpForm::Compute) {
            continue;
        }

        // include에 정의가 있다.
        StringBuilder<> definition(TestAllocator());
        REQUIRE(static_cast<bool>(
            definition.TryAppendFormat("uint PlumeOp_{}(", StringView(opInfo.name))));
        CHECK(HlslTestContains(ops.View(), definition.View()));

        // 원문이 그 연산을 부른다.
        const PlumeIrScript update = HlslTestOpUpdate(op);
        auto kernel = CompilePlumeIrToHlsl(HlslTestRequest(spawn, update));
        REQUIRE(static_cast<bool>(kernel));
        StringBuilder<> call(TestAllocator());
        REQUIRE(static_cast<bool>(call.TryAppendFormat(" = PlumeOp_{}(", StringView(opInfo.name))));
        CHECK(HlslTestContains(kernel.Value().source.View(), call.View()));
        ++covered;
    }

    // 계산 꼴 연산 수(7.12절 표 — 입출력·효과·done을 뺀 VM 연산).
    CHECK(covered == 81);
}

TEST(PlumeCompiler_HlslPortIncludeNames) {
    // 포트 include 안 모든 함수(서술에 없는 보조 함수 포함)는 파일 이름으로 시작한다(08.29.1절 —
    // 등록의 HLSL 이름 겹침 검사는 서술 함수만 본다).
    const struct {
        StringView path;
        StringView prefix;
        uint32 minimum;
    } includes[] = {{HlslTestCurvePortPath, "PlumeCurvePort", 4},
                    {HlslTestCurlNoisePortPath, "PlumeCurlNoisePort", 1},
                    {HlslTestRendererInfoPortPath, "PlumeRendererInfoPort", 7},
                    {HlslTestMousePortPath, "PlumeMousePositionPort", 1},
                    {HlslTestArrayPortPath, "PlumeArrayPort", 8},
                    {HlslTestEmitterPropertiesPortPath, "PlumeEmitterPropertiesPort", 4}};
    for (const auto& include : includes) {
        String text(TestAllocator());
        REQUIRE(HlslTestReadSource(include.path, text));
        uint32 defined = 0;
        CHECK(HlslTestForeignDefinitions(text.View(), include.prefix, defined) == 0);
        CHECK(defined >= include.minimum);
    }

    // 검사 자체가 정의를 찾는다.
    uint32 defined = 0;
    CHECK(HlslTestForeignDefinitions("void PlumeXPort_A(uint b) {\nuint Other(uint a) {\n",
                                     "PlumeXPort", defined) == 1);
    CHECK(defined == 2);
}

TEST(PlumeCompiler_HlslIncludesAvoidIntrinsics) {
    // 7.12절과 뜻이 다르거나 정밀도가 장치마다 다른 내장 함수는 쓰지 않는다(8.26.4절).
    constexpr StringView Banned[] = {
        "min",   "max",  "clamp", "saturate", "frac",     "floor",   "ceil",  "trunc",    "round",
        "sign",  "step", "fmod",  "lerp",     "mad",      "isnan",   "isinf", "isfinite", "exp",
        "exp2",  "log",  "log2",  "sin",      "cos",      "tan",     "asin",  "acos",     "atan",
        "atan2", "pow",  "rcp",   "rsqrt",    "f32tof16", "f16tof32"};
    const StringView files[] = {
        HlslTestOpsPath,           HlslTestSimulationPath,           HlslTestCurvePortPath,
        HlslTestCurlNoisePortPath, HlslTestRendererInfoPortPath,     HlslTestMousePortPath,
        HlslTestArrayPortPath,     HlslTestEmitterPropertiesPortPath};
    for (StringView file : files) {
        String text(TestAllocator());
        REQUIRE(HlslTestReadSource(file, text));
        for (StringView name : Banned) {
            CHECK(HlslTestIntrinsicCalls(text.View(), name) == 0);
        }
    }

    // 검사 자체가 호출을 찾는다(주석·식별자 일부는 세지 않음).
    CHECK(HlslTestIntrinsicCalls("x = min(a, b);", "min") == 1);
    CHECK(HlslTestIntrinsicCalls("x = PlumeOp_min(a, b); // min(a, b)", "min") == 0);
}

TEST(PlumeCompiler_HlslSimStagesGolden) {
    HlslTestStageKernel stages;
    HlslTestBuildStages(stages);
    const PlumeGpuKernelRequest request = HlslTestStageRequest(stages);
    auto kernel = CompilePlumeIrToHlsl(request);
    REQUIRE(static_cast<bool>(kernel));
    CHECK(HlslTestMatchesGolden("SimStages.hlsl", kernel.Value().source.View()));
    const PlumeGpuKernelInfo& info = kernel.Value().info;
    CHECK(info.usesIds);
    CHECK(info.usesCompaction);
    CHECK(info.usesRandom);
    CHECK(info.portWords == HlslTestStageWords);
    REQUIRE(kernel.Value().stageUniformSlots.Size() == HlslTestStageCount);
    for (usize index = 0; index < HlslTestStageCount; ++index) {
        CHECK(kernel.Value().stageUniformSlots[index] == HlslTestStageUniformSlots[index]);
    }

    // 같은 요청은 같은 byte다.
    auto again = CompilePlumeIrToHlsl(request);
    REQUIRE(static_cast<bool>(again));
    CHECK(again.Value().source.View() == kernel.Value().source.View());
}

// 단계 서술은 단계 IR도 본다(8.32.7절 결과): 영속 ID·난수를 단계만 쓰면 kernel 정보에 나온다.
// 압축은 단계 0만 본다(단계 압축은 퍼뮤테이션 정의).
TEST(PlumeCompiler_HlslStageInfoScansStages) {
    PlumeIrScript spawn;
    PlumeIrScript update;
    HlslTestMinimal(spawn, update);
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue random = ir.Compute(PlumeVmOp::Random, {x});
    ir.AcquireIndex(set, ir.Compute(PlumeVmOp::CmpLt, {random, x}));
    ir.Output(set, PlumeVmComponentKind::Float, 0, x);
    const PlumeIrScript stageIr = HlslTestStageFinish(ir);
    const PlumeCompiledSimStageInfo killing =
        HlslTestStageInfo(PlumeIterationSource::Particles, true, true, false);
    PlumeGpuKernelStage stage;
    stage.ir = &stageIr;
    stage.info = &killing;
    PlumeGpuKernelRequest request = HlslTestRequest(spawn, update);
    request.stages = Span<const PlumeGpuKernelStage>(&stage, 1);
    auto kernel = CompilePlumeIrToHlsl(request);
    REQUIRE(static_cast<bool>(kernel));
    CHECK(kernel.Value().info.usesRandom);
    CHECK(!kernel.Value().info.usesIds);
    CHECK(!kernel.Value().info.usesCompaction);
    const StringView source = kernel.Value().source.View();
    CHECK(HlslTestContains(source,
                           "#if PLUME_SIMULATION_STAGE == 0\n#define PLUME_NO_COMPACTION 1\n"));
    CHECK(HlslTestContains(source,
                           "#elif PLUME_SIMULATION_STAGE == 1\n#define PLUME_NO_COMPACTION 0\n"));
}

TEST(PlumeCompiler_HlslRejectsBadStageShapes) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    HlslTestStageKernel kernel;
    HlslTestBuildStages(kernel);
    PlumeGpuKernelRequest request = HlslTestStageRequest(kernel);
    PlumeGpuKernelStage stages[HlslTestStageCount];
    const auto reset = [&]() noexcept {
        for (usize index = 0; index < HlslTestStageCount; ++index) {
            stages[index] = kernel.stages[index];
        }

        request.stages = stages;
    };
    const auto rejected = [&](ErrorCode code) noexcept {
        auto result = CompilePlumeIrToHlsl(request);
        return !result && result.Error() == code;
    };

    // 단계 수 101.
    PlumeGpuKernelStage many[PlumeGpuKernelMaxStages + 1];
    for (PlumeGpuKernelStage& stage : many) {
        stage = kernel.stages[2];
    }

    request.stages = many;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageCountTemplate, "Count=101;Limit=100;") == 1);

    // IR·정보 없음.
    reset();
    stages[1].ir = nullptr;
    CHECK(rejected(ErrorCode::InvalidArgument));
    reset();
    stages[6].info = nullptr;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageMissingTemplate, "Stage=stage 2;") == 1);
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageMissingTemplate, "Stage=stage 7;") == 1);

    // DataPort 원천(PU10c 전 Unsupported)·enum 밖 원천.
    reset();
    const PlumeCompiledSimStageInfo port =
        HlslTestStageInfo(PlumeIterationSource::DataPort, false, false, false);
    stages[4].info = &port;
    CHECK(rejected(ErrorCode::Unsupported));
    CHECK(logs.Count(LogLevel::Error, HlslTestStageDataPortTemplate) == 1);
    const PlumeCompiledSimStageInfo unknown =
        HlslTestStageInfo(static_cast<PlumeIterationSource>(7), false, false, false);
    stages[4].info = &unknown;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.Count(LogLevel::Error, HlslTestStageSourceTemplate) == 1);

    // 플래그 모순 넷: 쓰지 않는 부분 쓰기, 쓰지 않는 죽임, 입자를 쓰는 DirectSet, 행 전체 + 상태
    // 반복.
    reset();
    const PlumeCompiledSimStageInfo idlePartial =
        HlslTestStageInfo(PlumeIterationSource::Particles, false, false, true);
    stages[2].info = &idlePartial;
    CHECK(rejected(ErrorCode::InvalidArgument));
    const PlumeCompiledSimStageInfo idleKill =
        HlslTestStageInfo(PlumeIterationSource::Particles, false, true, false);
    stages[2].info = &idleKill;
    CHECK(rejected(ErrorCode::InvalidArgument));
    const PlumeCompiledSimStageInfo writingDirect =
        HlslTestStageInfo(PlumeIterationSource::DirectSet, true, false, false);
    stages[2].info = &writingDirect;
    CHECK(rejected(ErrorCode::InvalidArgument));
    PlumeCompiledSimStageInfo stateWhole =
        HlslTestStageInfo(PlumeIterationSource::Particles, true, false, false);
    stateWhole.stateIteration = true;
    stateWhole.stateComponent = 0;
    stages[2].info = &stateWhole;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageFlagsTemplate, "Stage=stage 3;") == 4);

    // Particles 단계 layout이 갱신 출력과 다름.
    reset();
    PlumeIrBuilder ir;
    const uint16 narrow = ir.AddDataSet({{1, 1, 1}, {1, 1, 1}});
    ir.AcquireIndex(narrow, ir.ConstantBool(true));
    const PlumeIrScript narrowIr = HlslTestStageFinish(ir);
    stages[3].ir = &narrowIr;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageLayoutTemplate, "Stage=stage 4;") == 1);

    // 부분 쓰기가 아닌데 행 자리, 성분 수 밖, 엄격 오름차순 아님.
    reset();
    stages[2].partialSlots = HlslTestStagePartialSlots;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageSlotsTemplate, "Stage=stage 3;") == 1);
    reset();
    const uint16 outside[] = {1, 4};
    stages[0].partialSlots = outside;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageSlotOrderTemplate,
                         "Stage=stage 1;Slot=4;Count=4;") == 1);
    const uint16 backwards[] = {3, 1};
    stages[0].partialSlots = backwards;
    CHECK(rejected(ErrorCode::InvalidArgument));
    const uint16 repeated[] = {1, 1};
    stages[0].partialSlots = repeated;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageSlotOrderTemplate,
                         "Stage=stage 1;Slot=1;Count=4;") == 2);

    // 상태 반복 성분이 int 성분 밖(int 성분 하나).
    reset();
    PlumeCompiledSimStageInfo stateOutside =
        HlslTestStageInfo(PlumeIterationSource::Particles, false, false, false);
    stateOutside.stateIteration = true;
    stateOutside.stateComponent = 1;
    stages[3].info = &stateOutside;
    CHECK(rejected(ErrorCode::InvalidArgument));
    stateOutside.stateComponent = -1;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageStateTemplate,
                         "Stage=stage 4;Component=1;Count=1;") == 1);
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageStateTemplate,
                         "Stage=stage 4;Component=-1;Count=1;") == 1);

    // 바른 단계는 통과한다.
    reset();
    CHECK(static_cast<bool>(CompilePlumeIrToHlsl(request)));
}

TEST(PlumeCompiler_HlslRejectsBadStageScripts) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    HlslTestStageKernel kernel;
    HlslTestBuildStages(kernel);
    PlumeGpuKernelRequest request = HlslTestStageRequest(kernel);
    PlumeGpuKernelStage stages[HlslTestStageCount];
    const auto reset = [&]() noexcept {
        for (usize index = 0; index < HlslTestStageCount; ++index) {
            stages[index] = kernel.stages[index];
        }

        request.stages = stages;
    };
    const auto rejected = [&](ErrorCode code) noexcept {
        auto result = CompilePlumeIrToHlsl(request);
        return !result && result.Error() == code;
    };

    // 단계 외부 칸 수가 IR과 다름·빈 GPU 함수(생성·갱신과 같은 규칙).
    reset();
    stages[4].externals = {};
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestExternalCountTemplate,
                         "Side=stage 5;Expected=1;Count=0;") == 1);
    const PlumeGpuKernelExternal missing[] = {{StringView(), 0}};
    stages[4].externals = missing;
    CHECK(rejected(ErrorCode::Unsupported));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestExternalTemplate,
                         "Name=IsValidIndex;Side=stage 5;Index=1;") == 1);

    // 단계 IR의 이벤트 데이터셋·noAdvance 입력·AcquireId.
    reset();
    PlumeIrBuilder ir;
    uint16 set = ir.AddDataSet({{2, 1, 1}, {2, 1, 1}});
    const uint16 events = ir.AddDataSet({{1, 0, 0}, {0, 0, 0}});
    static_cast<void>(set);
    static_cast<void>(ir.Input(events, PlumeVmComponentKind::Float, 0));
    const PlumeIrScript eventIr = HlslTestStageFinish(ir);
    stages[3].ir = &eventIr;
    CHECK(rejected(ErrorCode::Unsupported));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestEventTemplate,
                         "DataSet=1;Side=stage 4;Index=0;") == 1);

    reset();
    set = ir.AddDataSet({{2, 1, 1}, {2, 1, 1}});
    const PlumeIrValue first = ir.Input(set, PlumeVmComponentKind::Float, 0, true);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, first);
    const PlumeIrScript fixedIr = HlslTestStageFinish(ir);
    stages[3].ir = &fixedIr;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestNoAdvanceTemplate, "Side=stage 4;Index=0;") == 1);

    reset();
    set = ir.AddDataSet({{2, 1, 1}, {2, 1, 1}});
    const PlumeIrValue acquired = ir.Project(ir.AcquireId(set), 0);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Int32, 0, acquired);
    const PlumeIrScript acquiringIr = HlslTestStageFinish(ir);
    stages[3].ir = &acquiringIr;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestAcquireIdTemplate, "Side=stage 4;Index=0;") == 1);

    // DirectSet 단계가 입자 데이터셋에 닿음(단계 2의 IR — 첫 명령이 Input).
    reset();
    stages[6].ir = &kernel.scripts[1];
    stages[6].externals = {};
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageDirectTemplate, "Stage=stage 7;Index=0;") ==
          1);

    // 부분 쓰기: 행 자리(half 0 = row 3)에 Output이 없음(빈 행의 0이 저장되지 않게).
    reset();
    const PlumeIrScript noHalfIr = HlslTestStageCopyIr(false, true);
    const uint16 halfSlot[] = {3};
    stages[0].ir = &noHalfIr;
    stages[0].threadUniforms = {};
    stages[0].partialSlots = halfSlot;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStagePartialTemplate, "Stage=stage 1;Slot=3;") ==
          1);

    // 행 자리 밖 Output은 쓰지 않은 속성의 커밋이라 저장하지 않는다(half 0 계산이 모두 죽음).
    reset();
    const uint16 floatOnly[] = {1};
    stages[0].partialSlots = floatOnly;
    {
        auto kernelFloat = CompilePlumeIrToHlsl(request);
        REQUIRE(static_cast<bool>(kernelFloat));
        const StringView source = kernelFloat.Value().source.View();
        CHECK(HlslTestContains(source, "        PlumeStoreFloat(1u, i, row.values[1]);\n"));
        CHECK(!HlslTestContains(source, "PlumeStoreHalf("));
        CHECK(!HlslTestContains(source, "PlumeStageIterationIndex()"));
    }

    // 행 전체: 성분 하나를 쓰지 않음(half 0).
    reset();
    const PlumeIrScript threeIr = HlslTestStageCopyIr(false, true);
    stages[2].ir = &threeIr;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageRowTemplate,
                         "Stage=stage 3;Slot=3;Count=0;") == 1);

    // 죽이는 단계가 영속 ID를 고치지 않음(생성이 AcquireId를 씀).
    reset();
    const PlumeIrScript noIdIr = HlslTestStageCopyIr(true, false);
    stages[1].ir = &noIdIr;
    CHECK(rejected(ErrorCode::InvalidArgument));
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageIdTemplate, "Stage=stage 2;") == 1);

    // 쓰지 않는 단계는 같은 IR이 지난다(효과 명령이 걸러짐).
    reset();
    stages[2].ir = &threeIr;
    const PlumeCompiledSimStageInfo idle =
        HlslTestStageInfo(PlumeIterationSource::Particles, false, false, false);
    stages[2].info = &idle;
    CHECK(static_cast<bool>(CompilePlumeIrToHlsl(request)));
}

TEST(PlumeCompiler_HlslRejectsBadStageThreadUniforms) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    HlslTestStageKernel kernel;
    HlslTestBuildStages(kernel);
    PlumeGpuKernelRequest request = HlslTestStageRequest(kernel);
    PlumeGpuKernelStage stages[HlslTestStageCount];
    for (usize index = 0; index < HlslTestStageCount; ++index) {
        stages[index] = kernel.stages[index];
    }

    request.stages = stages;
    const auto rejected = [&]() noexcept {
        auto result = CompilePlumeIrToHlsl(request);
        return !result && result.Error() == ErrorCode::InvalidArgument;
    };

    // 생성 표의 단계 값(5 — 생성 slot 1은 Int).
    const PlumeGpuThreadUniform spawnStage[] = {{0, PlumeGpuThreadValue::SpawnInterval},
                                                {1, PlumeGpuThreadValue::StageIteration}};
    request.spawnThreadUniforms = spawnStage;
    CHECK(rejected());
    CHECK(logs.CountWith(LogLevel::Error, HlslTestSpawnStageValueTemplate, "Slot=1;") == 1);
    request.spawnThreadUniforms = HlslTestFullSpawnThreads;

    // enum 밖 값(갱신 표).
    const PlumeGpuThreadUniform unknown[] = {{0, static_cast<PlumeGpuThreadValue>(9)}};
    request.updateThreadUniforms = unknown;
    CHECK(rejected());
    CHECK(logs.CountWith(LogLevel::Error, HlslTestThreadUnknownTemplate,
                         "Side=update;Slot=0;Value=9;") == 1);
    request.updateThreadUniforms = HlslTestFullUpdateThreads;

    // 단계 표: 생성 값(SpawnGroup — Int라 형은 맞음), 같은 slot 둘, 형 불일치(slot 2는 Float).
    const PlumeGpuThreadUniform spawnValue[] = {{0, PlumeGpuThreadValue::SpawnGroup}};
    stages[0].threadUniforms = spawnValue;
    CHECK(rejected());
    CHECK(logs.CountWith(LogLevel::Error, HlslTestStageThreadTemplate, "Side=stage 1;Slot=0;") ==
          1);
    const PlumeGpuThreadUniform twice[] = {{0, PlumeGpuThreadValue::StageIteration},
                                           {0, PlumeGpuThreadValue::StageLoop}};
    stages[0].threadUniforms = twice;
    CHECK(rejected());
    CHECK(logs.CountWith(LogLevel::Error, HlslTestThreadTwiceTemplate, "Side=stage 1;Slot=0;") ==
          1);
    const PlumeGpuThreadUniform mistyped[] = {{2, PlumeGpuThreadValue::StageNumLoops}};
    stages[0].threadUniforms = mistyped;
    CHECK(rejected());
    CHECK(logs.CountWith(LogLevel::Error, HlslTestThreadTypeTemplate,
                         "Side=stage 1;Slot=2;Type=float;") == 1);

    // 단계 값 넷과 ExecutionCount는 모두 받는다.
    const PlumeGpuThreadUniform all[] = {{0, PlumeGpuThreadValue::StageNumIterations},
                                         {1, PlumeGpuThreadValue::StageLoop}};
    stages[0].threadUniforms = all;
    auto kernelAll = CompilePlumeIrToHlsl(request);
    REQUIRE(static_cast<bool>(kernelAll));
    CHECK(HlslTestContains(kernelAll.Value().source.View(),
                           "    const uint t3 = PlumeStageNumIterations();\n"
                           "    const uint t4 = PlumeStageLoopIndex();\n"));
}

} // namespace rocks::plume_compiler_test
