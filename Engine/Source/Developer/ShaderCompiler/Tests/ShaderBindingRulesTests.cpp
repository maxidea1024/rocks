#include "ShaderManagerTestSupport.h"

#include <Base/NumericLimits.h>
#include <ShaderCompiler/ShaderCompileManager.h>
#include <ShaderCompiler/ShaderNugget.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderGlesBindingHeader.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

// 워커 바인딩 정규화 시험이다(Docs/Design/ShaderSystem 16.1절 SSD29–SSD33 SH2b1, 7.3절 — 실제
// DXC·FXC· spirv-val을 관리자로 부른다): (a) D3D12·D3D11 FXC·Vulkan에서 리플렉션 오프셋 = 규칙
// 오프셋 = C++ 오프셋(루트 상수와 상수 버퍼, 값 1 대조)과 표가 다르면 모든 형식 오류, (b) 텍스처
// 17장을 공유 샘플러로 쓰는 PS가 넓은 형식에서 통과하고 GLES31_PC만 오류, (f) 스칼라
// 배열·float3x3·이름 없는 전역(모든 형식)과 bool(D3D 형식 — SPIR-V 경로는 DXC가 uint로 바꿔 구별할
// 수 없다)의 컴파일 거부, (g) Vulkan 단계 사이 location이 선언 순서가 아니라 TEXCOORDn이고 정점
// 입력이 ATTRIBUTEn이며 고쳐 쓴 모듈이 spirv-val을 통과한다, (h) 짝 없는 샘플러의 모든 형식 오류.
// 워커·도구가 없으면 SKIP이다.
using namespace rocks;

namespace shader_binding_rules_tests_file {

using namespace rocks::shader;
using namespace rocks::shader_source_test;
using namespace rocks::shader_manager_test;

namespace {

constexpr char BindSource[] =
    "struct DrawConstants { float4x4 transform; float4 color; };\n"
    "ROCKS_ROOT_CONSTANTS(DrawConstants, Draw);\n"
    "cbuffer View { float4x4 viewProjection; float4 tint; float time; float padA; float2 padB; };\n"
    "Texture2D Albedo;\n"
    "SamplerState AlbedoSampler;\n"
    "Texture2D Noise;\n"
    "SamplerState SharedWrapSampler;\n"
    "struct VertexInput { float3 position : ATTRIBUTE0; float2 uv : ATTRIBUTE3; };\n"
    "struct Varyings { float4 position : SV_Position; float2 uv : TEXCOORD0; float4 color : "
    "TEXCOORD1; };\n"
    "Varyings MainVS(VertexInput input) {\n"
    "    Varyings output;\n"
    "    output.position = mul(float4(input.position, 1.0), mul(Draw.transform, viewProjection));\n"
    "    output.color = Draw.color * tint * (time + padA + padB.x);\n"
    "    output.uv = input.uv;\n"
    "    return output;\n"
    "}\n"
    "float4 MainPS(Varyings input) : SV_Target0 {\n"
    "    return Albedo.Sample(AlbedoSampler, input.uv) * Noise.Sample(SharedWrapSampler, input.uv) "
    "*\n"
    "           input.color;\n"
    "}\n";

// 5항 반례·짝·상한 원문이다(엔트리마다 하나).
constexpr char BadSource[] =
    "cbuffer ScalarArray { float scalars[2]; float after; };\n"
    "float4 ScalarArrayPS() : SV_Target0 { return scalars[1] + after; }\n"
    "cbuffer Matrix3 { float3x3 rotation; float scale; };\n"
    "float4 Matrix3PS() : SV_Target0 { return rotation[0].xyzz * scale; }\n"
    "cbuffer Flags { bool enabled; };\n"
    "float4 BoolPS() : SV_Target0 { return enabled ? 1.0 : 0.0; }\n"
    "float looseGlobal;\n"
    "float4 GlobalsPS() : SV_Target0 { return looseGlobal; }\n"
    "Texture2D Lonely;\n"
    "SamplerState LinearSampler;\n"
    "float4 PairPS(float4 p : SV_Position) : SV_Target0 { return Lonely.Sample(LinearSampler, "
    "p.xy); }\n"
    "struct Colored { float4 position : SV_Position; float4 color : COLOR0; };\n"
    "Colored ColorVS(float3 p : ATTRIBUTE0) { Colored o; o.position = p.xyzz; o.color = 1.0; "
    "return o; }\n";

// SH2b2 원문이다(SSD34–SSD36·SSD38·SSD40).
constexpr char MoreSource[] =
    "struct Reversed { float4 position : SV_Position; float4 b : TEXCOORD2; float4 a : TEXCOORD0; "
    "};\n"
    "Reversed ReversedVS(float3 p : ATTRIBUTE0) { Reversed o; o.position = p.xyzz; o.a = 1; o.b = "
    "2; return o; }\n"
    "struct Layered { float4 position : SV_Position; uint layer : SV_RenderTargetArrayIndex; };\n"
    "Layered LayerVS(float3 p : ATTRIBUTE0, uint id : SV_InstanceID) {\n"
    "    Layered o; o.position = p.xyzz; o.layer = id; return o;\n"
    "}\n"
    "float4 DebugPS(float4 p : SV_Position) : SV_Target0 {\n"
    "#if defined(ROCKS_DEBUG_BUFFER)\n"
    "    RocksDebugBuffer.Store(0, 1u);\n"
    "#endif\n"
    "    return p;\n"
    "}\n"
    "RWByteAddressBuffer Stray;\n"
    "float4 StrayPS(float4 p : SV_Position) : SV_Target0 { Stray.Store(0, 1u); return p; }\n"
    "Texture2D Albedo;\n"
    "SamplerState AlbedoSampler;\n"
    "SamplerState SharedWrapSampler;\n"
    "SamplerState SharedClampSampler;\n"
    "Texture2D Noise;\n"
    "float4 TwoSourcesPS(float4 p : SV_Position) : SV_Target0 {\n"
    "    return Albedo.Sample(AlbedoSampler, p.xy) + Albedo.Sample(SharedWrapSampler, p.xy);\n"
    "}\n"
    "float4 SharedPS(float4 p : SV_Position) : SV_Target0 {\n"
    "    return Albedo.Sample(AlbedoSampler, p.xy) + Noise.Sample(SharedClampSampler, p.xy);\n"
    "}\n"
    "ROCKS_IMAGE_FORMAT(rgba8) RWTexture2D<float4> Formatted;\n"
    "[numthreads(8, 8, 1)] void FormattedCS(uint3 id : SV_DispatchThreadID) { Formatted[id.xy] = "
    "1; }\n";

// 형식 지정 없는 storage image는 원문 전체 검사라 따로 둔다(SSD40).
constexpr char UnformattedSource[] = "RWTexture2D<float4> Unformatted;\n"
                                     "[numthreads(8, 8, 1)] void UnformattedCS(uint3 id : "
                                     "SV_DispatchThreadID) { Unformatted[id.xy] = 1; }\n";

// cube storage image 원문이다(16.1절 SH2g — RWTextureCube·RWTextureCubeArray, 같은 원소 타입의
// RWTexture2DArray와 이미지 타입을 공유한다).
constexpr char CubeSource[] =
    "ROCKS_IMAGE_FORMAT(r32f) RWTextureCube<float> Sky;\n"
    "ROCKS_IMAGE_FORMAT(r32f) RWTextureCubeArray<float> Skies;\n"
    "ROCKS_IMAGE_FORMAT(r32f) RWTexture2DArray<float> Plain;\n"
    "[numthreads(4, 4, 1)] void CubesCS(uint3 id : SV_DispatchThreadID) {\n"
    "    Sky[id] = 1.0; Skies[id] = 2.0; Plain[id] = 3.0;\n"
    "}\n"
    "[numthreads(4, 4, 1)] void SizedCS(uint3 id : SV_DispatchThreadID) {\n"
    "    uint w, h, faces; Sky.GetDimensions(w, h, faces); Sky[id] = (float)(w + h + faces);\n"
    "}\n";

// sampler와 짝지은 텍스처를 sampler 없이도 읽는 원문이다(16.1절 SSD101 — GetDimensions·Load).
// Plain은 Load만 쓴다.
constexpr char QuerySource[] =
    "Texture2D Field;\n"
    "SamplerState FieldSampler;\n"
    "Texture2D Plain;\n"
    "float4 QueryPS(float4 p : SV_Position) : SV_Target0 {\n"
    "    float w, h;\n"
    "    Field.GetDimensions(w, h);\n"
    "    return Field.SampleLevel(FieldSampler, p.xy / float2(w, h), 0.0) +\n"
    "           Field.Load(int3(p.xy, 0)) + Plain.Load(int3(p.xy, 0));\n"
    "}\n"
    "Texture2D Shadow;\n"
    "SamplerComparisonState ShadowSampler;\n"
    "float4 ShadowPS(float4 p : SV_Position) : SV_Target0 {\n"
    "    return Shadow.SampleCmpLevelZero(ShadowSampler, p.xy, 0.5);\n"
    "}\n"
    "float4 ShadowQueryPS(float4 p : SV_Position) : SV_Target0 {\n"
    "    float w, h;\n"
    "    Shadow.GetDimensions(w, h);\n"
    "    return Shadow.SampleCmpLevelZero(ShadowSampler, p.xy / float2(w, h), 0.5);\n"
    "}\n"
    // VS·PS가 함께 읽는 typed buffer다(16.1절 SSD102).
    "Buffer<float4> Shared;\n"
    "float4 SharedVS(uint id : SV_VertexID) : SV_Position {\n"
    "    return Shared.Load(id);\n"
    "}\n"
    "float4 SharedPS(float4 p : SV_Position) : SV_Target0 {\n"
    "    return Shared.Load(uint(p.x));\n"
    "}\n"
    // 같은 단계에 결합 텍스처와 typed buffer(크기 조회 포함)가 함께 있다.
    "float4 MixedPS(float4 p : SV_Position) : SV_Target0 {\n"
    "    uint count;\n"
    "    Shared.GetDimensions(count);\n"
    "    return Field.SampleLevel(FieldSampler, p.xy, 0.0) + Shared.Load(uint(p.x) % count);\n"
    "}\n";

// PS storage image 원문이다(7.2절 13항 개정 88). TwoTargetsPS는 색 대상 둘 뒤의 u register를 본다.
constexpr char PixelStorageSource[] =
    "ROCKS_IMAGE_FORMAT(r32ui) RWTexture3D<uint> Marks;\n"
    "float4 MarkPS(float4 p : SV_Position) : SV_Target0 {\n"
    "    Marks[uint3(p.xy, 1)] = 7u; return p;\n"
    "}\n"
    "struct Two { float4 a : SV_Target0; float4 b : SV_Target1; };\n"
    "Two TwoTargetsPS(float4 p : SV_Position) {\n"
    "    Marks[uint3(p.xy, 0)] = 3u; Two o; o.a = p; o.b = p; return o;\n"
    "}\n"
    "float4 MarkVS(uint id : SV_VertexID) : SV_Position {\n"
    "    Marks[uint3(id, 0, 0)] = 1u; return 0.0;\n"
    "}\n"
    "RWByteAddressBuffer Words;\n"
    "float4 WordsPS(float4 p : SV_Position) : SV_Target0 { Words.Store(0, 1u); return p; }\n";

// 직접 적은 u 번호(Board)와 자동 배정(Marks)을 섞은 원문이다. FXC는 쓰지 않는 자원의 적은 번호도
// 비워 두므로 번호마다 원문을 나눈다.
constexpr char FixedStorageSource[] =
    "ROCKS_IMAGE_FORMAT(r32ui) RWTexture3D<uint> Marks;\n"
    "ROCKS_IMAGE_FORMAT(r32ui) RWTexture2D<uint> Board : register(u7);\n"
    "float4 FixedPS(float4 p : SV_Position) : SV_Target0 {\n"
    "    Marks[uint3(p.xy, 0)] = 3u; Board[uint2(p.xy)] = 5u; return p;\n"
    "}\n";
// 적은 번호가 자동 배정의 첫 자리다.
constexpr char NextStorageSource[] =
    "ROCKS_IMAGE_FORMAT(r32ui) RWTexture3D<uint> Marks;\n"
    "ROCKS_IMAGE_FORMAT(r32ui) RWTexture2D<uint> First : register(u1);\n"
    "float4 NextPS(float4 p : SV_Position) : SV_Target0 {\n"
    "    Marks[uint3(p.xy, 0)] = 3u; First[uint2(p.xy)] = 5u; return p;\n"
    "}\n";

// 64 bit 정수 이미지다(개정 93). D3D12 리플렉션은 원소를 32 bit로 답하므로 표가 정한다.
constexpr char Wide64Source[] =
    "ROCKS_IMAGE_FORMAT(r64ui) RWTexture2D<uint64_t> Values;\n"
    "Texture2D<uint64_t> Written;\n"
    "[numthreads(1, 1, 1)] void MaxCS(uint3 id : SV_DispatchThreadID) {\n"
    "    InterlockedMax(Values[id.xy], Written.Load(int3(id.xy, 0)));\n"
    "}\n";

// 광선 추적 장면을 읽는 원문이다(Docs/Design/RayScene 3장). 버퍼와 섞어 slot 순서도 본다.
constexpr char TraceSource[] =
    "ByteAddressBuffer Rays;\n"
    "RaytracingAccelerationStructure RayScene;\n"
    "RWByteAddressBuffer Hits;\n"
    "[numthreads(1, 1, 1)] void TraceCS(uint3 id : SV_DispatchThreadID) {\n"
    "    RayDesc ray;\n"
    "    ray.Origin = asfloat(Rays.Load3(id.x * 32)); ray.TMin = 0.0;\n"
    "    ray.Direction = asfloat(Rays.Load3(id.x * 32 + 16)); ray.TMax = 1000.0;\n"
    "    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;\n"
    "    query.TraceRayInline(RayScene, RAY_FLAG_NONE, 0xff, ray);\n"
    "    query.Proceed();\n"
    "    Hits.Store(id.x * 4, query.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? 1u : 0u);\n"
    "}\n";

constexpr char TraceEntry[] = "/Project/Trace.rsf";
constexpr char BindEntry[] = "/Project/Bind.rsf";
constexpr char Wide64Entry[] = "/Project/Wide64.rsf";
constexpr char PixelStorageEntry[] = "/Project/PixelStorage.rsf";
constexpr char FixedStorageEntry[] = "/Project/FixedStorage.rsf";
constexpr char NextStorageEntry[] = "/Project/NextStorage.rsf";
constexpr char QueryEntry[] = "/Project/Query.rsf";
constexpr char CubeEntry[] = "/Project/Cube.rsf";
constexpr char UnformattedEntry[] = "/Project/Unformatted.rsf";
constexpr char MoreEntry[] = "/Project/More.rsf";
constexpr char BadEntry[] = "/Project/Bad.rsf";

// C++ 쪽 구조체와 손으로 쓴 표(7.2절 5항 — static_assert로 맞춘다)다.
struct alignas(16) DrawConstantsCpp {
    ShaderFloat4x4 transform;
    ShaderFloat4 color;
};

struct alignas(16) ViewCpp {
    ShaderFloat4x4 viewProjection;
    ShaderFloat4 tint;
    float time;
    float padA;
    ShaderFloat2 padB;
};

static_assert(offsetof(DrawConstantsCpp, color) == 64 && sizeof(DrawConstantsCpp) == 80);
static_assert(offsetof(ViewCpp, tint) == 64 && offsetof(ViewCpp, time) == 80 &&
              offsetof(ViewCpp, padA) == 84 && offsetof(ViewCpp, padB) == 88 &&
              sizeof(ViewCpp) == 96);

constexpr ShaderParameterMember DrawMembers[] = {
    {"transform", ShaderParameterType::Float4x4, offsetof(DrawConstantsCpp, transform), 0},
    {"color", ShaderParameterType::Float4, offsetof(DrawConstantsCpp, color), 0}};
constexpr ShaderParameterMember ViewMembers[] = {
    {"viewProjection", ShaderParameterType::Float4x4, offsetof(ViewCpp, viewProjection), 0},
    {"tint", ShaderParameterType::Float4, offsetof(ViewCpp, tint), 0},
    {"time", ShaderParameterType::Float, offsetof(ViewCpp, time), 0},
    {"padA", ShaderParameterType::Float, offsetof(ViewCpp, padA), 0},
    {"padB", ShaderParameterType::Float2, offsetof(ViewCpp, padB), 0}};
constexpr ShaderParameterLayout BindLayouts[] = {
    {"Draw", true, sizeof(DrawConstantsCpp), DrawMembers},
    {"View", false, sizeof(ViewCpp), ViewMembers}};

// Wide64Source의 자원 표다(생성 표가 만드는 것과 같은 칸).
constexpr ShaderParameterResource Wide64Resources[] = {
    {"Values", "", ShaderParameterResourceKind::GraphTextureUav, 0, ShaderResourceShape::Texture2D,
     ShaderComponentType::Uint64, 0, ShaderParameterSampler::None},
    {"Written", "", ShaderParameterResourceKind::GraphTexture, 16, ShaderResourceShape::Texture2D,
     ShaderComponentType::Uint64, 0, ShaderParameterSampler::None}};
constexpr ShaderParameterLayout Wide64Layouts[] = {
    {"Wide64", false, 0, {}, Wide64Resources, "rocks::Wide64Tables", "", ""}};

// 관리자 시험 한 벌에 D3D11_SM5·GLES31_PC snapshot과 시험 원문을 더한다.
struct BindingCase {
    BindingCase() noexcept : d3d11(TestAllocator()), gles(TestAllocator()) {
    }

    bool Make(const char* tag, const char*& skip) noexcept {
        if (!test.Make(tag, skip)) {
            return false;
        }

        SHADER_MANAGER_TEST_REQUIRE(test.fixture.Write("Project/Shaders/Bind.rsf", BindSource));
        SHADER_MANAGER_TEST_REQUIRE(test.fixture.Write("Project/Shaders/Bad.rsf", BadSource));
        SHADER_MANAGER_TEST_REQUIRE(test.fixture.Write("Project/Shaders/More.rsf", MoreSource));
        SHADER_MANAGER_TEST_REQUIRE(
            test.fixture.Write("Project/Shaders/Unformatted.rsf", UnformattedSource));
        SHADER_MANAGER_TEST_REQUIRE(test.fixture.Write("Project/Shaders/Cube.rsf", CubeSource));
        SHADER_MANAGER_TEST_REQUIRE(test.fixture.Write("Project/Shaders/Query.rsf", QuerySource));
        SHADER_MANAGER_TEST_REQUIRE(
            test.fixture.Write("Project/Shaders/PixelStorage.rsf", PixelStorageSource));
        SHADER_MANAGER_TEST_REQUIRE(
            test.fixture.Write("Project/Shaders/FixedStorage.rsf", FixedStorageSource));
        SHADER_MANAGER_TEST_REQUIRE(
            test.fixture.Write("Project/Shaders/NextStorage.rsf", NextStorageSource));
        SHADER_MANAGER_TEST_REQUIRE(test.fixture.Write("Project/Shaders/Wide64.rsf", Wide64Source));
        SHADER_MANAGER_TEST_REQUIRE(test.fixture.Write("Project/Shaders/Trace.rsf", TraceSource));
        SHADER_MANAGER_TEST_REQUIRE(
            LoadShaderFormatSnapshot(ShaderFormatDirectory, "D3D11_SM5", d3d11));
        SHADER_MANAGER_TEST_REQUIRE(
            LoadShaderFormatSnapshot(ShaderFormatDirectory, "GLES31_PC", gles));
        return true;
    }

    ShaderCompileJob Job(const ShaderFormatSnapshot& format, const char* entry, const char* point,
                         uint32 stage,
                         Span<const ShaderParameterLayout> layouts = {}) const noexcept {
        ShaderCompileJob job;
        job.format = &format;
        job.entryPath = StringView(entry);
        job.entryPoint = StringView(point);
        job.stage = stage;
        job.options = DefaultShaderCompileOptions(format.definition);
        job.parameterLayouts = layouts;
        return job;
    }

    ManagerCase test;
    ShaderFormatSnapshot d3d11;
    ShaderFormatSnapshot gles;
};

bool Compile(BindingCase& binding, const char* work, Span<const ShaderCompileJob> jobs,
             Array<ShaderCompileJobResult>& results) noexcept {
    ShaderCompileManager manager(binding.test.Config(work));
    SHADER_MANAGER_TEST_REQUIRE(manager.Start());
    SHADER_MANAGER_TEST_REQUIRE(manager.Compile(jobs, results));
    manager.Shutdown();
    return results.Size() == jobs.Size();
}

bool Failed(const ShaderCompileJobResult& result, const char* part) noexcept {
    const bool failed = result.status == ShaderCompileStatus::CompileError &&
                        strstr(result.diagnostics.CStr(), part) != nullptr;
    if (!failed) {
        fprintf(stderr, "expected a compile error with '%s', got %s: %s\n", part,
                ShaderCompileStatusName(result.status), result.diagnostics.CStr());
    }

    return failed;
}

// 결과의 값 1을 읽는다(bytes가 layout보다 오래 산다 — 결과가 들고 있다).
bool ReadLayout(const ShaderCompileJobResult& result, ShaderBindingLayout& layout) noexcept {
    SHADER_MANAGER_TEST_REQUIRE(result.status == ShaderCompileStatus::Success);
    SHADER_MANAGER_TEST_REQUIRE(result.values.Has(ShaderNuggetValue::BindingLayout));
    const ShaderReadStatus read = DecodeShaderBindingLayout(
        result.values.Part(ShaderNuggetValue::BindingLayout).View(), layout);
    SHADER_MANAGER_TEST_REQUIRE(read);
    return true;
}

const ShaderBindingResource* Named(const ShaderBindingLayout& layout, const char* name) noexcept {
    for (const ShaderBindingResource& resource : layout.resources) {
        if (resource.name == StringView(name)) {
            return &resource;
        }
    }

    return nullptr;
}

// text에서 needle이 든 줄이다. 없으면 빈 view다.
StringView LineWith(const String& text, const char* needle) noexcept {
    const char* found = strstr(text.CStr(), needle);
    if (found == nullptr) {
        return StringView();
    }

    const char* begin = found;
    while (begin > text.CStr() && begin[-1] != '\n') {
        --begin;
    }

    const char* end = strchr(found, '\n');
    return StringView(begin, end != nullptr ? static_cast<usize>(end - begin) : strlen(begin));
}

// SPIR-V에서 이름에 part가 든 변수의 Location 장식이다. 없으면 NumericLimits<uint32>::Max().
uint32 SpirvLocation(const Array<uint8>& code, const char* part) noexcept {
    constexpr uint32 OpName = 5;
    constexpr uint32 OpDecorate = 71;
    constexpr uint32 DecorationLocation = 30;
    constexpr usize HeaderWords = 5;
    const usize words = code.Size() / sizeof(uint32);
    const auto word = [&](usize index) noexcept {
        uint32 value = 0;
        memcpy(&value, code.Data() + index * sizeof(uint32), sizeof(value));
        return value;
    };
    uint32 target = 0;
    for (usize at = HeaderWords; at < words;) {
        const uint32 first = word(at);
        const uint32 count = first >> 16;
        if (count == 0) {
            break;
        }

        if ((first & 0xFFFFu) == OpName && count >= 3) {
            const char* name =
                reinterpret_cast<const char*>(code.Data() + (at + 2) * sizeof(uint32));
            if (strstr(name, part) != nullptr) {
                target = word(at + 1);
            }
        }

        at += count;
    }

    for (usize at = HeaderWords; target != 0 && at < words;) {
        const uint32 first = word(at);
        const uint32 count = first >> 16;
        if (count == 0) {
            break;
        }

        if ((first & 0xFFFFu) == OpDecorate && count >= 4 && word(at + 1) == target &&
            word(at + 2) == DecorationLocation) {
            return word(at + 3);
        }

        at += count;
    }

    return NumericLimits<uint32>::Max();
}

} // namespace

TEST(ShaderBindingRules_WorkerLayoutsMatchCxxOnEveryFormat) {
    BindingCase binding;
    const char* skip = nullptr;
    if (!binding.Make("bindinglayouts", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderBindingRules_WorkerLayoutsMatchCxxOnEveryFormat: %s\n", skip);
        }

        return;
    }

    const ShaderFormatSnapshot* formats[] = {&binding.test.d3d12, &binding.d3d11,
                                             &binding.test.vulkan};
    Array<ShaderCompileJob> jobs(TestAllocator());
    for (const ShaderFormatSnapshot* format : formats) {
        REQUIRE(jobs.TryPushBack(
            binding.Job(*format, BindEntry, "MainVS", ShaderStageVertex, BindLayouts)));
        REQUIRE(jobs.TryPushBack(
            binding.Job(*format, BindEntry, "MainPS", ShaderStagePixel, BindLayouts)));
    }

    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(Compile(binding, "BindWork", jobs.View(), results));
    PrintFailures(results, results.Size());
    for (usize format = 0; format < 3; ++format) {
        ShaderBindingLayout vertex(TestAllocator());
        ShaderBindingLayout pixel(TestAllocator());
        REQUIRE(ReadLayout(results[format * 2], vertex));
        REQUIRE(ReadLayout(results[format * 2 + 1], pixel));
        // VS: 정점 입력 ATTRIBUTE0·3, 루트 상수 80 byte, 상수 버퍼 View의 멤버 오프셋 = C++ 오프셋.
        CHECK(vertex.attributeMask == 0b1001 &&
              vertex.rootConstantBytes == sizeof(DrawConstantsCpp));
        const ShaderBindingResource* view = Named(vertex, "View");
        REQUIRE(view != nullptr);
        CHECK(view->kind == ShaderResourceKind::ConstantBuffer &&
              view->constantBufferBytes == sizeof(ViewCpp));
        const Span<const ShaderBindingMember> members = vertex.MembersOf(*view);
        REQUIRE(members.Size() == 5);
        for (usize index = 0; index < members.Size(); ++index) {
            CHECK(members[index].name == ViewMembers[index].name &&
                  members[index].offset == ViewMembers[index].offset);
        }

        // PS: render target 0, 자기 샘플러·공유 샘플러, 위치는 형식마다 다르지만 겹치지 않는다.
        CHECK(pixel.renderTargetMask == 1 && pixel.rootConstantBytes == 0);
        const ShaderBindingResource* albedo = Named(pixel, "Albedo");
        const ShaderBindingResource* noise = Named(pixel, "Noise");
        const ShaderBindingResource* shared = Named(pixel, "SharedWrapSampler");
        REQUIRE(albedo != nullptr && noise != nullptr && shared != nullptr &&
                Named(pixel, "AlbedoSampler") != nullptr);
        // 출처: D3D는 이름 규칙까지(Noise는 None), SPIR-V 형식은 사용 쌍으로 SharedWrap이다(SSD36).
        const ShaderSamplerSource noiseSource =
            format == 2 ? ShaderSamplerSource::SharedWrap : ShaderSamplerSource::None;
        CHECK(albedo->samplerSource == ShaderSamplerSource::Own &&
              noise->samplerSource == noiseSource && shared->sharedSampler);
        if (format == 2) {
            // Vulkan binding은 종류 순서(텍스처 → 샘플러)로 0부터 잇는다(7.2절 4항).
            CHECK(albedo->slot == 0 && noise->slot == 1 &&
                  Named(pixel, "AlbedoSampler")->slot == 2 && shared->slot == 3);
        } else {
            // D3D register는 선언 순서(t0·t1, s0·s1 — SSD30)다.
            CHECK(albedo->slot == 0 && noise->slot == 1 && shared->slot == 1);
        }
    }

    // VS·PS 연결(SSD37): 모든 형식에서 PS 입력이 VS 출력의 앞부분이다.
    for (usize format = 0; format < 3; ++format) {
        ShaderBindingLayout vertex(TestAllocator());
        ShaderBindingLayout pixel(TestAllocator());
        REQUIRE(ReadLayout(results[format * 2], vertex));
        REQUIRE(ReadLayout(results[format * 2 + 1], pixel));
        CHECK(vertex.interStageMask == 0b11 && pixel.interStageMask == 0b11);
        CHECK(CheckShaderStageLink(vertex, pixel));
    }

    // Vulkan: 단계 사이 location은 TEXCOORDn이다(7.2절 7항, 7.3절 (g)).
    const Array<uint8>& vulkanVertex = results[4].values.Part(ShaderNuggetValue::Code);
    const Array<uint8>& vulkanPixel = results[5].values.Part(ShaderNuggetValue::Code);
    CHECK(SpirvLocation(vulkanVertex, "TEXCOORD0") == 0 &&
          SpirvLocation(vulkanVertex, "TEXCOORD1") == 1);
    CHECK(SpirvLocation(vulkanPixel, "TEXCOORD0") == 0 &&
          SpirvLocation(vulkanPixel, "TEXCOORD1") == 1);
    CHECK(SpirvLocation(vulkanVertex, "ATTRIBUTE3") == 3);

    // 표가 셰이더와 다르면 모든 형식에서 오류다(7.3절 (a)).
    const ShaderParameterMember shifted[] = {
        {"viewProjection", ShaderParameterType::Float4x4, 0, 0},
        {"tint", ShaderParameterType::Float4, 64, 0},
        {"time", ShaderParameterType::Float, 84, 0},
        {"padA", ShaderParameterType::Float, 88, 0},
        {"padB", ShaderParameterType::Float2, 88, 0}};
    const ShaderParameterLayout wrong[] = {{"Draw", true, sizeof(DrawConstantsCpp), DrawMembers},
                                           {"View", false, sizeof(ViewCpp), shifted}};
    // 표 자체가 규칙을 어기면 job 오류다(관리자가 거른다).
    Array<ShaderCompileJob> wrongJobs(TestAllocator());
    for (const ShaderFormatSnapshot* format : formats) {
        REQUIRE(wrongJobs.TryPushBack(
            binding.Job(*format, BindEntry, "MainVS", ShaderStageVertex, wrong)));
    }

    Array<ShaderCompileJobResult> wrongResults(TestAllocator());
    REQUIRE(Compile(binding, "BindWrong", wrongJobs.View(), wrongResults));
    for (const ShaderCompileJobResult& result : wrongResults) {
        CHECK(result.status == ShaderCompileStatus::InvalidJob);
    }

    const ShaderParameterMember late[] = {{"viewProjection", ShaderParameterType::Float4x4, 0, 0},
                                          {"tint", ShaderParameterType::Float4, 64, 0},
                                          {"time", ShaderParameterType::Float, 80, 0},
                                          {"padA", ShaderParameterType::Float, 84, 0},
                                          {"padC", ShaderParameterType::Float2, 88, 0}};
    const ShaderParameterLayout renamed[] = {{"Draw", true, sizeof(DrawConstantsCpp), DrawMembers},
                                             {"View", false, sizeof(ViewCpp), late}};
    wrongJobs.Clear();
    for (const ShaderFormatSnapshot* format : formats) {
        REQUIRE(wrongJobs.TryPushBack(
            binding.Job(*format, BindEntry, "MainVS", ShaderStageVertex, renamed)));
    }

    REQUIRE(Compile(binding, "BindRenamed", wrongJobs.View(), wrongResults));
    for (const ShaderCompileJobResult& result : wrongResults) {
        CHECK(Failed(result, "does not match the shader member"));
    }
}

TEST(ShaderBindingRules_WorkerRejectsCounterexamplesAndNarrowFormats) {
    BindingCase binding;
    const char* skip = nullptr;
    if (!binding.Make("bindingbad", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderBindingRules_WorkerRejectsCounterexamplesAndNarrowFormats: %s\n",
                   skip);
        }

        return;
    }

    struct Bad {
        const char* entry;
        uint32 stage;
        const char* part;
        bool spirv;
    };

    const Bad cases[] = {{"ScalarArrayPS", ShaderStagePixel, "arrays need 16-byte elements", true},
                         {"Matrix3PS", ShaderStagePixel, "type is not allowed", true},
                         {"BoolPS", ShaderStagePixel, "type is not allowed", false},
                         {"GlobalsPS", ShaderStagePixel, "$Globals", true},
                         {"PairPS", ShaderStagePixel, "sampler 'LinearSampler'", true},
                         {"ColorVS", ShaderStageVertex, "COLOR", true}};
    const ShaderFormatSnapshot* formats[] = {&binding.test.d3d12, &binding.d3d11,
                                             &binding.test.vulkan};
    Array<ShaderCompileJob> jobs(TestAllocator());
    for (const Bad& bad : cases) {
        for (const ShaderFormatSnapshot* format : formats) {
            REQUIRE(jobs.TryPushBack(binding.Job(*format, BadEntry, bad.entry, bad.stage)));
        }
    }

    // 텍스처 17장(공유 샘플러): 128장 형식 통과, GLES31_PC만 오류(7.3절 (b)·(h)).
    char wide[2048];
    int written = snprintf(wide, sizeof(wide), "SamplerState SharedWrapSampler;\n");
    for (int index = 0; index < 17; ++index) {
        written += snprintf(wide + written, sizeof(wide) - static_cast<usize>(written),
                            "Texture2D Layer%d;\n", index);
    }

    written +=
        snprintf(wide + written, sizeof(wide) - static_cast<usize>(written),
                 "float4 WidePS(float4 p : SV_Position) : SV_Target0 {\n    float4 sum = 0;\n");
    for (int index = 0; index < 17; ++index) {
        written += snprintf(wide + written, sizeof(wide) - static_cast<usize>(written),
                            "    sum += Layer%d.Sample(SharedWrapSampler, p.xy);\n", index);
    }

    (void)snprintf(wide + written, sizeof(wide) - static_cast<usize>(written),
                   "    return sum;\n}\n");
    REQUIRE(binding.test.fixture.Write("Project/Shaders/Wide.rsf", StringView(wide)));
    const usize wideFirst = jobs.Size();
    for (const ShaderFormatSnapshot* format : formats) {
        REQUIRE(jobs.TryPushBack(
            binding.Job(*format, "/Project/Wide.rsf", "WidePS", ShaderStagePixel)));
    }

    REQUIRE(jobs.TryPushBack(
        binding.Job(binding.gles, "/Project/Wide.rsf", "WidePS", ShaderStagePixel)));

    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(Compile(binding, "BadWork", jobs.View(), results));
    usize index = 0;
    for (const Bad& bad : cases) {
        for (usize format = 0; format < 3; ++format) {
            const ShaderCompileJobResult& result = results[index++];
            if (format == 2 && !bad.spirv) {
                // SPIR-V 경로는 상수 버퍼 bool을 uint로 바꿔 내므로 규칙이 보지 못한다(D3D 형식이
                // 잡는다).
                CHECK(result.status == ShaderCompileStatus::Success);
                continue;
            }

            CHECK(Failed(result, bad.part));
        }
    }

    ShaderBindingLayout layout(TestAllocator());
    for (usize format = 0; format < 3; ++format) {
        CHECK(ReadLayout(results[wideFirst + format], layout));
        CHECK(layout.resources.Size() == 18);
    }

    CHECK(
        Failed(results[wideFirst + 3], "sampled texture count 17 exceeds the GLES31_PC limit 16"));
}

TEST(ShaderBindingRules_WorkerFeaturesPairsAndFallback) {
    BindingCase binding;
    const char* skip = nullptr;
    if (!binding.Make("bindingmore", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderBindingRules_WorkerFeaturesPairsAndFallback: %s\n", skip);
        }

        return;
    }

    const ShaderFormatSnapshot& d3d12 = binding.test.d3d12;
    const ShaderFormatSnapshot& d3d11 = binding.d3d11;
    const ShaderFormatSnapshot& vulkan = binding.test.vulkan;
    Array<ShaderCompileJob> jobs(TestAllocator());
    const auto add = [&](const ShaderFormatSnapshot& format, const char* point, uint32 stage,
                         uint32 features = 0, bool development = false) noexcept {
        ShaderCompileJob job = binding.Job(format, MoreEntry, point, stage);
        job.requiredFeatures = features;
        job.developmentOnly = development;
        REQUIRE(jobs.TryPushBack(job));
    };
    // 0–2: 거꾸로 선언한 단계 사이 변수 — D3D는 순서 오류, Vulkan은 location = n.
    add(d3d12, "ReversedVS", ShaderStageVertex);
    add(d3d11, "ReversedVS", ShaderStageVertex);
    add(vulkan, "ReversedVS", ShaderStageVertex);
    // 3–6: layer 출력 — 요구 기능이 있으면 D3D12·Vulkan 통과, 없으면 오류(SSD35, 7.3절 (j) 컴파일).
    const uint32 layerFeature = ShaderFeatureVertexViewportLayerOutput;
    add(d3d12, "LayerVS", ShaderStageVertex, layerFeature);
    add(vulkan, "LayerVS", ShaderStageVertex, layerFeature);
    add(d3d12, "LayerVS", ShaderStageVertex);
    add(vulkan, "LayerVS", ShaderStageVertex);
    // 7–10: PS 진단 버퍼(SSD34, 7.3절 (k)) — 개발 전용 PS는 예약 위치, D3D11은 전처리 오류, 진단
    // 퍼뮤테이션이 아니면 선언이 없다.
    const uint32 debugFeature = ShaderFeatureDebugPixelUav;
    add(d3d12, "DebugPS", ShaderStagePixel, debugFeature, true);
    add(vulkan, "DebugPS", ShaderStagePixel, debugFeature, true);
    add(d3d11, "DebugPS", ShaderStagePixel, debugFeature, true);
    add(d3d12, "DebugPS", ShaderStagePixel);
    // 11–12: 진단 버퍼가 아닌 PS UAV는 오류.
    add(d3d12, "StrayPS", ShaderStagePixel, debugFeature, true);
    add(vulkan, "StrayPS", ShaderStagePixel);
    // 13–16: 사용 쌍(SSD36) — Vulkan만 쌍을 본다.
    add(vulkan, "TwoSourcesPS", ShaderStagePixel);
    add(d3d12, "TwoSourcesPS", ShaderStagePixel);
    add(vulkan, "SharedPS", ShaderStagePixel);
    add(d3d12, "SharedPS", ShaderStagePixel);
    // 17–19: ROCKS_IMAGE_FORMAT 원문 검사(SSD40) — SPIR-V 형식만.
    for (const ShaderFormatSnapshot* format : {&vulkan, &d3d12}) {
        REQUIRE(jobs.TryPushBack(
            binding.Job(*format, UnformattedEntry, "UnformattedCS", ShaderStageCompute)));
    }

    add(vulkan, "FormattedCS", ShaderStageCompute);
    // 20–21: D3D11 대체 경로(HLSL 2021 — SSD38)의 register·ATTRIBUTEn·루트 상수.
    for (const char* point : {"MainVS", "MainPS"}) {
        ShaderCompileJob job =
            binding.Job(d3d11, BindEntry, point,
                        point[4] == 'V' ? ShaderStageVertex : ShaderStagePixel, BindLayouts);
        job.options.hlsl2021 = true;
        REQUIRE(jobs.TryPushBack(job));
    }

    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(Compile(binding, "MoreWork", jobs.View(), results));
    CHECK(Failed(results[0], "ascending n order"));
    CHECK(Failed(results[1], "ascending n order"));
    REQUIRE(results[2].status == ShaderCompileStatus::Success);
    const Array<uint8>& reversed = results[2].values.Part(ShaderNuggetValue::Code);
    CHECK(SpirvLocation(reversed, "TEXCOORD0") == 0 && SpirvLocation(reversed, "TEXCOORD2") == 2);
    ShaderBindingLayout layout(TestAllocator());
    REQUIRE(ReadLayout(results[2], layout));
    CHECK(layout.interStageMask == 0b101);

    CHECK(results[3].status == ShaderCompileStatus::Success);
    CHECK(results[4].status == ShaderCompileStatus::Success);
    CHECK(Failed(results[5], "vertexViewportLayerOutput"));
    CHECK(Failed(results[6], "vertexViewportLayerOutput"));

    for (const usize index : {7u, 8u}) {
        REQUIRE(ReadLayout(results[index], layout));
        const ShaderBindingResource* debug = Named(layout, "RocksDebugBuffer");
        REQUIRE(debug != nullptr);
        CHECK(debug->kind == ShaderResourceKind::StorageBufferReadWrite && debug->slot == 0);
    }

    CHECK(results[9].status == ShaderCompileStatus::PreprocessError &&
          strstr(results[9].diagnostics.CStr(), "debugPixelUav") != nullptr);
    REQUIRE(ReadLayout(results[10], layout));
    CHECK(Named(layout, "RocksDebugBuffer") == nullptr);
    CHECK(Failed(results[11], "uavStages"));
    CHECK(Failed(results[12], "uavStages"));

    CHECK(Failed(results[13], "exactly one sampler source"));
    CHECK(results[14].status == ShaderCompileStatus::Success);
    REQUIRE(ReadLayout(results[15], layout));
    CHECK(Named(layout, "Noise")->samplerSource == ShaderSamplerSource::SharedClamp &&
          Named(layout, "Albedo")->samplerSource == ShaderSamplerSource::Own);
    REQUIRE(ReadLayout(results[16], layout));
    CHECK(Named(layout, "Noise")->samplerSource == ShaderSamplerSource::None);

    CHECK(Failed(results[17], "ROCKS_IMAGE_FORMAT"));
    CHECK(results[18].status == ShaderCompileStatus::Success);
    CHECK(results[19].status == ShaderCompileStatus::Success);

    // 대체 경로도 FXC 직접 경로와 같은 위치·크기다(register 선언 순서, 루트 상수 b13 → 값 1 밖).
    ShaderBindingLayout vertex(TestAllocator());
    ShaderBindingLayout pixel(TestAllocator());
    REQUIRE(ReadLayout(results[20], vertex));
    REQUIRE(ReadLayout(results[21], pixel));
    CHECK(vertex.attributeMask == 0b1001 && vertex.rootConstantBytes == sizeof(DrawConstantsCpp));
    const ShaderBindingResource* view = Named(vertex, "View");
    REQUIRE(view != nullptr);
    CHECK(view->slot == 0 && view->constantBufferBytes == sizeof(ViewCpp));
    CHECK(Named(pixel, "Albedo")->slot == 0 && Named(pixel, "Noise")->slot == 1 &&
          Named(pixel, "AlbedoSampler")->slot == 0 && Named(pixel, "SharedWrapSampler")->slot == 1);
    CHECK(Named(pixel, "Noise")->samplerSource == ShaderSamplerSource::SharedWrap);
    CHECK(CheckShaderStageLink(vertex, pixel));
}

// PS storage image(7.2절 13항 개정 88, 7.3절 (l)): pixelStorage 요구 PS만 통과하고, 요구 없는 PS·VS
// storage image·PS RW 버퍼는 오류다. D3D11은 u register가 색 대상 수부터다(FXC 직접 경로와
// SPIRV-Cross 대체 경로 둘 다).
TEST(ShaderBindingRules_WorkerPixelStorageImages) {
    BindingCase binding;
    const char* skip = nullptr;
    if (!binding.Make("bindingpixelstorage", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderBindingRules_WorkerPixelStorageImages: %s\n", skip);
        }

        return;
    }

    ShaderFormatSnapshot gles(TestAllocator());
    REQUIRE(LoadShaderFormatSnapshot(ShaderFormatDirectory, "GLES31_PC", gles));
    const ShaderFormatSnapshot& d3d12 = binding.test.d3d12;
    const ShaderFormatSnapshot& d3d11 = binding.d3d11;
    const ShaderFormatSnapshot& vulkan = binding.test.vulkan;
    Array<ShaderCompileJob> jobs(TestAllocator());
    const auto add = [&](const ShaderFormatSnapshot& format, const char* point, uint32 stage,
                         uint32 features, bool hlsl2021 = false,
                         const char* entry = PixelStorageEntry) noexcept {
        ShaderCompileJob job = binding.Job(format, entry, point, stage);
        job.requiredFeatures = features;
        if (hlsl2021) {
            job.options.hlsl2021 = true;
        }

        REQUIRE(jobs.TryPushBack(job));
    };
    const uint32 storage = ShaderFeaturePixelStorage;
    // 0–3: 통과(D3D12·Vulkan·GLES·D3D11).
    add(d3d12, "MarkPS", ShaderStagePixel, storage);
    add(vulkan, "MarkPS", ShaderStagePixel, storage);
    add(gles, "MarkPS", ShaderStagePixel, storage);
    add(d3d11, "MarkPS", ShaderStagePixel, storage);
    // 4–5: D3D11 색 대상 둘 — FXC 직접 경로와 SPIRV-Cross 대체 경로.
    add(d3d11, "TwoTargetsPS", ShaderStagePixel, storage);
    add(d3d11, "TwoTargetsPS", ShaderStagePixel, storage, true);
    // 6–8: 요구 없는 PS, VS storage image, PS RW 버퍼는 오류.
    add(d3d12, "MarkPS", ShaderStagePixel, 0);
    add(vulkan, "MarkVS", ShaderStageVertex, storage);
    add(d3d12, "WordsPS", ShaderStagePixel, storage);
    // 9–12: D3D11의 직접 적은 번호 — FXC 직접 경로와 SPIRV-Cross 대체 경로.
    add(d3d11, "FixedPS", ShaderStagePixel, storage, false, FixedStorageEntry);
    add(d3d11, "FixedPS", ShaderStagePixel, storage, true, FixedStorageEntry);
    add(d3d11, "NextPS", ShaderStagePixel, storage, false, NextStorageEntry);
    add(d3d11, "NextPS", ShaderStagePixel, storage, true, NextStorageEntry);

    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(Compile(binding, "PixelStorageWork", jobs.View(), results));
    ShaderBindingLayout layout(TestAllocator());
    for (const usize index : {0u, 1u, 2u, 3u}) {
        REQUIRE(ReadLayout(results[index], layout));
        const ShaderBindingResource* marks = Named(layout, "Marks");
        REQUIRE(marks != nullptr);
        CHECK(marks->kind == ShaderResourceKind::StorageImage &&
              marks->shape == ShaderResourceShape::Texture3D &&
              marks->component == ShaderComponentType::Uint);
        if (index == 3u) {
            CHECK(marks->slot == 1);
        }
    }

    for (const usize index : {4u, 5u}) {
        REQUIRE(ReadLayout(results[index], layout));
        const ShaderBindingResource* marks = Named(layout, "Marks");
        REQUIRE(marks != nullptr);
        CHECK(marks->slot == 2);
    }

    CHECK(Failed(results[6], "pixelStorage"));
    CHECK(Failed(results[7], "uavStages"));
    CHECK(Failed(results[8], "uavStages"));

    for (const usize index : {9u, 10u}) {
        REQUIRE(ReadLayout(results[index], layout));
        const ShaderBindingResource* marks = Named(layout, "Marks");
        const ShaderBindingResource* board = Named(layout, "Board");
        REQUIRE(marks != nullptr && board != nullptr);
        CHECK(board->slot == 7);
        CHECK(marks->slot == 1);
    }

    for (const usize index : {11u, 12u}) {
        REQUIRE(ReadLayout(results[index], layout));
        const ShaderBindingResource* marks = Named(layout, "Marks");
        const ShaderBindingResource* first = Named(layout, "First");
        REQUIRE(marks != nullptr && first != nullptr);
        CHECK(first->slot == 1);
        CHECK(marks->slot == 2);
    }
}

// 64 bit 정수 이미지(개정 93): D3D12와 Vulkan이 컴파일하고, 표의 원소 타입과 맞는다. 표가 없으면
// SPIR-V는 폭을 알지만 D3D12 리플렉션은 32 bit로 답한다.
TEST(ShaderBindingRules_WorkerWide64Images) {
    BindingCase binding;
    const char* skip = nullptr;
    if (!binding.Make("bindingwide64", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderBindingRules_WorkerWide64Images: %s\n", skip);
        }

        return;
    }

    Array<ShaderCompileJob> jobs(TestAllocator());
    for (const ShaderFormatSnapshot* format : {&binding.test.d3d12, &binding.test.vulkan}) {
        REQUIRE(jobs.TryPushBack(
            binding.Job(*format, Wide64Entry, "MaxCS", ShaderStageCompute, Wide64Layouts)));
        REQUIRE(jobs.TryPushBack(binding.Job(*format, Wide64Entry, "MaxCS", ShaderStageCompute)));
    }

    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(Compile(binding, "Wide64Work", jobs.View(), results));
    PrintFailures(results, results.Size());
    ShaderBindingLayout layout(TestAllocator());
    for (const usize index : {0u, 1u, 2u, 3u}) {
        REQUIRE(ReadLayout(results[index], layout));
        const ShaderComponentType expected =
            index == 1 ? ShaderComponentType::Uint : ShaderComponentType::Uint64;
        const ShaderBindingResource* values = Named(layout, "Values");
        const ShaderBindingResource* written = Named(layout, "Written");
        REQUIRE(values != nullptr && written != nullptr);
        CHECK(values->kind == ShaderResourceKind::StorageImage && values->component == expected);
        CHECK(written->kind == ShaderResourceKind::SampledTexture &&
              written->component == expected);
    }
}

// 가속 구조(Docs/Design/RayScene 3장): D3D12와 Vulkan이 컴파일하고 읽는 버퍼 자리에 놓인다. 요구
// 기능이 없으면 오류이고, FXC 형식은 컴파일하지 못한다.
TEST(ShaderBindingRules_WorkerAccelerationStructures) {
    BindingCase binding;
    const char* skip = nullptr;
    if (!binding.Make("bindingtrace", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderBindingRules_WorkerAccelerationStructures: %s\n", skip);
        }

        return;
    }

    Array<ShaderCompileJob> jobs(TestAllocator());
    const ShaderFormatSnapshot* const formats[] = {&binding.test.d3d12, &binding.test.vulkan,
                                                   &binding.test.d3d12, &binding.d3d11};
    for (usize index = 0; index < 4; ++index) {
        ShaderCompileJob job =
            binding.Job(*formats[index], TraceEntry, "TraceCS", ShaderStageCompute);
        job.requiredFeatures = index == 2 ? 0u : static_cast<uint32>(ShaderFeatureRayQuery);
        REQUIRE(jobs.TryPushBack(job));
    }

    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(Compile(binding, "TraceWork", jobs.View(), results));
    PrintFailures(results, 2);
    ShaderBindingLayout layout(TestAllocator());
    for (const usize index : {0u, 1u}) {
        REQUIRE(ReadLayout(results[index], layout));
        const ShaderBindingResource* scene = Named(layout, "RayScene");
        const ShaderBindingResource* rays = Named(layout, "Rays");
        REQUIRE(scene != nullptr && rays != nullptr);
        CHECK(scene->kind == ShaderResourceKind::StorageBufferRead &&
              scene->shape == ShaderResourceShape::AccelerationStructure &&
              scene->component == ShaderComponentType::None && scene->structureStride == 0);
        CHECK(rays->kind == ShaderResourceKind::StorageBufferRead &&
              rays->shape == ShaderResourceShape::RawBuffer && rays->slot != scene->slot);
    }

    CHECK(Failed(results[2], "rayQuery"));
    CHECK(results[3].status == ShaderCompileStatus::CompileError);
}

TEST(ShaderBindingRules_WorkerGlesEmulatesConstantBuffers) {
    BindingCase binding;
    const char* skip = nullptr;
    if (!binding.Make("bindinggles", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderBindingRules_WorkerGlesEmulatesConstantBuffers: %s\n", skip);
        }

        return;
    }

    ShaderFormatSnapshot gles(TestAllocator());
    REQUIRE(LoadShaderFormatSnapshot(ShaderFormatDirectory, "GLES31_PC", gles));
    Array<ShaderCompileJob> jobs(TestAllocator());
    REQUIRE(
        jobs.TryPushBack(binding.Job(gles, BindEntry, "MainVS", ShaderStageVertex, BindLayouts)));
    REQUIRE(
        jobs.TryPushBack(binding.Job(gles, BindEntry, "MainPS", ShaderStagePixel, BindLayouts)));
    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(Compile(binding, "GlesWork", jobs.View(), results));
    PrintFailures(results, results.Size());
    ShaderBindingLayout vertex(TestAllocator());
    ShaderBindingLayout pixel(TestAllocator());
    REQUIRE(ReadLayout(results[0], vertex));
    REQUIRE(ReadLayout(results[1], pixel));
    // 값 1: 루트 상수 80 byte, View는 상수 버퍼 순번 0, 텍스처 유닛 PS 0·1, 연결.
    CHECK(vertex.rootConstantBytes == sizeof(DrawConstantsCpp) && Named(vertex, "View")->slot == 0);
    CHECK(Named(pixel, "Albedo")->slot == 0 && Named(pixel, "Noise")->slot == 1);
    CHECK(CheckShaderStageLink(vertex, pixel));
    // 값 0: 상수 버퍼·루트 상수가 vec4 배열이 되고 원래 이름이 남지 않는다(SSD42).
    const Array<uint8>& vertexCode = results[0].values.Part(ShaderNuggetValue::Code);
    const Array<uint8>& pixelCode = results[1].values.Part(ShaderNuggetValue::Code);
    String vertexText(TestAllocator());
    String pixelText(TestAllocator());
    REQUIRE(vertexText.TryAssign(
        StringView(reinterpret_cast<const char*>(vertexCode.Data()), vertexCode.Size())));
    REQUIRE(pixelText.TryAssign(
        StringView(reinterpret_cast<const char*>(pixelCode.Data()), pixelCode.Size())));
    const bool vertexOk = strstr(vertexText.CStr(), "uniform highp vec4 vc0_h[6];") != nullptr &&
                          strstr(vertexText.CStr(), "uniform highp vec4 vu_h[5];") != nullptr &&
                          strstr(vertexText.CStr(), "View.") == nullptr &&
                          strstr(vertexText.CStr(), "Draw.") == nullptr;
    if (!vertexOk) {
        fprintf(stderr, "GLES vertex ESSL:\n%s\n", vertexText.CStr());
    }

    CHECK(vertexOk);
    const bool pixelOk =
        strstr(pixelText.CStr(), "ps0") != nullptr && strstr(pixelText.CStr(), "ps1") != nullptr;
    if (!pixelOk) {
        fprintf(stderr, "GLES pixel ESSL:\n%s\n", pixelText.CStr());
    }

    CHECK(pixelOk);
    // 값 2: VS 배열·복사 표, PS 샘플러 유닛과 출처.
    REQUIRE(results[0].values.Has(ShaderNuggetValue::GlesCopyTable));
    ShaderGlesBindingHeader vertexHeader(TestAllocator());
    REQUIRE(DecodeShaderGlesBindingHeader(
        results[0].values.Part(ShaderNuggetValue::GlesCopyTable).View(), vertexHeader));
    REQUIRE(vertexHeader.arrays.Size() == 2);
    CHECK(vertexHeader.arrays[0].buffer == 0 && vertexHeader.arrays[0].vec4Count == 6 &&
          vertexHeader.arrays[1].buffer == ShaderGlesRootConstantsBuffer &&
          vertexHeader.arrays[1].vec4Count == 5 && vertexHeader.attributeMask == 0b1001);
    REQUIRE(vertexHeader.copies.Size() == 2);
    CHECK(vertexHeader.copies[0].bytes == sizeof(ViewCpp) &&
          vertexHeader.copies[1].bytes == sizeof(DrawConstantsCpp));
    ShaderGlesBindingHeader pixelHeader(TestAllocator());
    REQUIRE(DecodeShaderGlesBindingHeader(
        results[1].values.Part(ShaderNuggetValue::GlesCopyTable).View(), pixelHeader));
    REQUIRE(pixelHeader.samplers.Size() == 2);
    CHECK(pixelHeader.samplers[0].unit == 0 && pixelHeader.samplers[0].name == StringView("ps0") &&
          pixelHeader.samplers[0].source == ShaderSamplerSource::Own);
    CHECK(pixelHeader.samplers[1].unit == 1 &&
          pixelHeader.samplers[1].source == ShaderSamplerSource::SharedWrap);
}

// cube storage image(16.1절 SH2g): GLES는 imageCube·imageCubeArray와 값 1 Cube·CubeArray 모양,
// 같은 원소 타입의 2D 배열은 image2DArray 그대로, Vulkan·D3D12는 2DArray 모양, GLES에서
// GetDimensions는 오류다.
TEST(ShaderBindingRules_WorkerGlesCubeStorageImages) {
    BindingCase binding;
    const char* skip = nullptr;
    if (!binding.Make("bindingcube", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderBindingRules_WorkerGlesCubeStorageImages: %s\n", skip);
        }

        return;
    }

    ShaderFormatSnapshot gles(TestAllocator());
    REQUIRE(LoadShaderFormatSnapshot(ShaderFormatDirectory, "GLES31_PC", gles));
    Array<ShaderCompileJob> jobs(TestAllocator());
    for (const ShaderFormatSnapshot* format : {&gles, &binding.test.vulkan, &binding.test.d3d12}) {
        REQUIRE(jobs.TryPushBack(binding.Job(*format, CubeEntry, "CubesCS", ShaderStageCompute)));
    }

    REQUIRE(jobs.TryPushBack(binding.Job(gles, CubeEntry, "SizedCS", ShaderStageCompute)));
    REQUIRE(jobs.TryPushBack(
        binding.Job(binding.test.vulkan, CubeEntry, "SizedCS", ShaderStageCompute)));
    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(Compile(binding, "CubeWork", jobs.View(), results));
    PrintFailures(results, 3);
    const ShaderResourceShape expected[3][3] = {
        {ShaderResourceShape::TextureCube, ShaderResourceShape::TextureCubeArray,
         ShaderResourceShape::Texture2DArray},
        {ShaderResourceShape::Texture2DArray, ShaderResourceShape::Texture2DArray,
         ShaderResourceShape::Texture2DArray},
        {ShaderResourceShape::Texture2DArray, ShaderResourceShape::Texture2DArray,
         ShaderResourceShape::Texture2DArray}};
    const char* names[3] = {"Sky", "Skies", "Plain"};
    for (usize format = 0; format < 3; ++format) {
        ShaderBindingLayout layout(TestAllocator());
        REQUIRE(ReadLayout(results[format], layout));
        for (usize index = 0; index < 3; ++index) {
            const ShaderBindingResource* resource = Named(layout, names[index]);
            REQUIRE(resource != nullptr);
            CHECK(resource->kind == ShaderResourceKind::StorageImage &&
                  resource->shape == expected[format][index] &&
                  resource->component == ShaderComponentType::Float);
        }
    }

    const Array<uint8>& code = results[0].values.Part(ShaderNuggetValue::Code);
    String essl(TestAllocator());
    REQUIRE(essl.TryAssign(StringView(reinterpret_cast<const char*>(code.Data()), code.Size())));
    const bool esslOk = strstr(essl.CStr(), "imageCube Sky;") != nullptr &&
                        strstr(essl.CStr(), "imageCubeArray Skies;") != nullptr &&
                        strstr(essl.CStr(), "image2DArray Plain;") != nullptr;
    if (!esslOk) {
        fprintf(stderr, "GLES cube ESSL:\n%s\n", essl.CStr());
    }

    CHECK(esslOk);
    CHECK(Failed(results[3], "GetDimensions on RWTextureCube"));
    CHECK(results[4].status == ShaderCompileStatus::Success);
}

// sampler와 짝지은 텍스처의 sampler 없는 읽기(16.1절 SSD101): GLES는 dummy 결합(`ps0q`)에
// 진짜 결합(`ps0`)과 같은 유닛을 주고, Load만 쓰는 텍스처는 dummy 결합 하나(`ps1`)다. 값 2
// 샘플러 표는 진짜 결합만 든다. 비교 sampler와 결합한 텍스처는 크기 조회 없이는 컴파일되고
// 크기를 조회하면 CompileError다(한 유닛에 sampler2DShadow와 sampler2D).
TEST(ShaderBindingRules_WorkerGlesSampledTextureQueries) {
    BindingCase binding;
    const char* skip = nullptr;
    if (!binding.Make("bindingquery", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderBindingRules_WorkerGlesSampledTextureQueries: %s\n", skip);
        }

        return;
    }

    ShaderFormatSnapshot gles(TestAllocator());
    REQUIRE(LoadShaderFormatSnapshot(ShaderFormatDirectory, "GLES31_PC", gles));
    Array<ShaderCompileJob> jobs(TestAllocator());
    REQUIRE(jobs.TryPushBack(binding.Job(gles, QueryEntry, "QueryPS", ShaderStagePixel)));
    REQUIRE(jobs.TryPushBack(binding.Job(gles, QueryEntry, "ShadowPS", ShaderStagePixel)));
    REQUIRE(jobs.TryPushBack(binding.Job(gles, QueryEntry, "ShadowQueryPS", ShaderStagePixel)));
    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(Compile(binding, "QueryWork", jobs.View(), results));
    PrintFailures(results, 2);
    ShaderBindingLayout layout(TestAllocator());
    REQUIRE(ReadLayout(results[0], layout));
    CHECK(Named(layout, "Field")->slot == 0 && Named(layout, "Plain")->slot == 1);
    CHECK(results[1].status == ShaderCompileStatus::Success);
    CHECK(Failed(results[2], "comparison-sampled texture"));
    const Array<uint8>& code = results[0].values.Part(ShaderNuggetValue::Code);
    String essl(TestAllocator());
    REQUIRE(essl.TryAssign(StringView(reinterpret_cast<const char*>(code.Data()), code.Size())));
    const StringView sampled = LineWith(essl, " ps0;");
    const StringView queried = LineWith(essl, " ps0q;");
    const StringView loaded = LineWith(essl, " ps1;");
    const auto bound = [](StringView line, const char* binding) noexcept {
        return line.Find(StringView(binding)) != StringView::NotFound;
    };
    const bool esslOk = bound(sampled, "binding = 0") && bound(queried, "binding = 0") &&
                        bound(loaded, "binding = 1") &&
                        strstr(essl.CStr(), "textureSize(ps0q") != nullptr &&
                        strstr(essl.CStr(), "texelFetch(ps0q") != nullptr &&
                        strstr(essl.CStr(), "texelFetch(ps1") != nullptr;
    if (!esslOk) {
        fprintf(stderr, "GLES query ESSL:\n%s\n", essl.CStr());
    }

    CHECK(esslOk);
    ShaderGlesBindingHeader header(TestAllocator());
    REQUIRE(DecodeShaderGlesBindingHeader(
        results[0].values.Part(ShaderNuggetValue::GlesCopyTable).View(), header));
    REQUIRE(header.samplers.Size() == 2);
    CHECK(header.samplers[0].unit == 0 && header.samplers[0].name == StringView("ps0") &&
          header.samplers[0].source == ShaderSamplerSource::Own);
    CHECK(header.samplers[1].unit == 1 && header.samplers[1].name == StringView("ps1") &&
          header.samplers[1].source == ShaderSamplerSource::None);
}

// VS·PS가 함께 읽는 typed buffer(16.1절 SSD102): 원문 이름이 단계마다 다른 유닛의 같은 uniform이
// 되면 GL 링크 오류이므로, 결합 sampler처럼 `vs0`(유닛 16)·`ps0`(유닛 0)으로 바꾸고 값 2 샘플러
// 표의 이름도 같다.
TEST(ShaderBindingRules_WorkerGlesTypedBufferStageNames) {
    BindingCase binding;
    const char* skip = nullptr;
    if (!binding.Make("bindingtyped", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] ShaderBindingRules_WorkerGlesTypedBufferStageNames: %s\n", skip);
        }

        return;
    }

    ShaderFormatSnapshot gles(TestAllocator());
    REQUIRE(LoadShaderFormatSnapshot(ShaderFormatDirectory, "GLES31_PC", gles));
    Array<ShaderCompileJob> jobs(TestAllocator());
    REQUIRE(jobs.TryPushBack(binding.Job(gles, QueryEntry, "SharedVS", ShaderStageVertex)));
    REQUIRE(jobs.TryPushBack(binding.Job(gles, QueryEntry, "SharedPS", ShaderStagePixel)));
    REQUIRE(jobs.TryPushBack(binding.Job(gles, QueryEntry, "MixedPS", ShaderStagePixel)));
    Array<ShaderCompileJobResult> results(TestAllocator());
    REQUIRE(Compile(binding, "TypedWork", jobs.View(), results));
    PrintFailures(results, results.Size());
    struct Expected {
        const char* name;
        const char* unit;
        uint16 headerUnit;
    };

    const Expected expected[] = {{"vs0", "binding = 16", 16}, {"ps0", "binding = 0", 0}};
    for (usize index = 0; index < 2; ++index) {
        REQUIRE(results[index].status == ShaderCompileStatus::Success);
        const Array<uint8>& code = results[index].values.Part(ShaderNuggetValue::Code);
        String essl(TestAllocator());
        REQUIRE(
            essl.TryAssign(StringView(reinterpret_cast<const char*>(code.Data()), code.Size())));
        char declaration[32];
        (void)snprintf(declaration, sizeof(declaration), "samplerBuffer %s;", expected[index].name);
        const StringView line = LineWith(essl, declaration);
        const bool esslOk = line.Find(StringView(expected[index].unit)) != StringView::NotFound &&
                            strstr(essl.CStr(), "Shared") == nullptr;
        if (!esslOk) {
            fprintf(stderr, "GLES typed buffer ESSL:\n%s\n", essl.CStr());
        }

        CHECK(esslOk);
        ShaderGlesBindingHeader header(TestAllocator());
        REQUIRE(DecodeShaderGlesBindingHeader(
            results[index].values.Part(ShaderNuggetValue::GlesCopyTable).View(), header));
        REQUIRE(header.samplers.Size() == 1);
        CHECK(header.samplers[0].unit == expected[index].headerUnit &&
              header.samplers[0].name == StringView(expected[index].name) &&
              header.samplers[0].source == ShaderSamplerSource::None);
    }

    // 결합 텍스처와 typed buffer가 같은 단계에 있으면 같은 유닛 공간의 다른 순번 이름이고, typed
    // buffer 크기 조회(textureSize)도 바뀐 이름을 쓴다.
    REQUIRE(results[2].status == ShaderCompileStatus::Success);
    ShaderGlesBindingHeader mixed(TestAllocator());
    REQUIRE(DecodeShaderGlesBindingHeader(
        results[2].values.Part(ShaderNuggetValue::GlesCopyTable).View(), mixed));
    REQUIRE(mixed.samplers.Size() == 2);
    const usize typedIndex = mixed.samplers[0].source == ShaderSamplerSource::None ? 0 : 1;
    const ShaderGlesSampler& typed = mixed.samplers[typedIndex];
    const ShaderGlesSampler& sampled = mixed.samplers[1 - typedIndex];
    CHECK(typed.source == ShaderSamplerSource::None && sampled.source == ShaderSamplerSource::Own &&
          typed.unit != sampled.unit && typed.name != sampled.name);
    const Array<uint8>& mixedCode = results[2].values.Part(ShaderNuggetValue::Code);
    String mixedEssl(TestAllocator());
    REQUIRE(mixedEssl.TryAssign(
        StringView(reinterpret_cast<const char*>(mixedCode.Data()), mixedCode.Size())));
    String typedName(TestAllocator());
    REQUIRE(typedName.TryAssign(typed.name));
    char typedDeclaration[32];
    char typedQuery[32];
    char typedUnit[32];
    (void)snprintf(typedDeclaration, sizeof(typedDeclaration), "samplerBuffer %s;",
                   typedName.CStr());
    (void)snprintf(typedQuery, sizeof(typedQuery), "textureSize(%s", typedName.CStr());
    (void)snprintf(typedUnit, sizeof(typedUnit), "binding = %u", static_cast<uint32>(typed.unit));
    const StringView typedLine = LineWith(mixedEssl, typedDeclaration);
    const bool mixedOk = typedLine.Find(StringView(typedUnit)) != StringView::NotFound &&
                         strstr(mixedEssl.CStr(), typedQuery) != nullptr &&
                         strstr(mixedEssl.CStr(), "Shared") == nullptr;
    if (!mixedOk) {
        fprintf(stderr, "GLES mixed ESSL:\n%s\n", mixedEssl.CStr());
    }

    CHECK(mixedOk);
}

} // namespace shader_binding_rules_tests_file
