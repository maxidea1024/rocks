#include "ShaderManagerTestSupport.h"

#include <Base/NumericLimits.h>
#include <ShaderCompiler/MaterialShaderStatistics.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <string.h>

// 머티리얼 대표 셰이더의 명령 수 시험이다(Docs/Design/ShaderSystem 16.3절 SSD104). 워커나 도구
// 저장소가 없으면 컴파일하는 시험만 SKIP이다.
using namespace rocks;

namespace material_shader_statistics_tests_file {

using namespace rocks::shader;
using namespace rocks::shader_source_test;
using namespace rocks::shader_manager_test;

namespace {

constexpr StringView CountedFormatId = "D3D12_SM6";

constexpr char CountedPassSource[] = "#include \"/Engine/Generated/Material.rsh\"\n"
                                     "float4 PSMain(float4 uv : TEXCOORD0) : SV_Target {\n"
                                     "    return MaterialColor(uv);\n"
                                     "}\n";
constexpr char CountedShort[] = "float4 MaterialColor(float4 uv) { return uv; }\n";
constexpr char CountedLong[] = "float4 MaterialColor(float4 uv) {\n"
                               "    return sin(uv) * cos(uv.yzwx) + sqrt(abs(uv.zwxy));\n"
                               "}\n";
constexpr char CountedBroken[] = "float4 MaterialColor(float4 uv) { return missing; }\n";

ROCKS_SHADER_TYPE_NAME(CountedFirstName, "StatisticsFirstPixel");
ROCKS_SHADER_TYPE_NAME(CountedSecondName, "StatisticsSecondPixel");
ROCKS_SHADER_TYPE_NAME(CountedAbsentName, "StatisticsAbsentPixel");

constexpr ShaderTypeDesc MakeCountedType(ShaderTypeName name) noexcept {
    ShaderTypeDesc desc = MakeShaderTypeDesc(name, "/Project/StatisticsPass.rsf", "PSMain",
                                             ShaderStagePixel, ShaderTypeOwner::Project);
    desc.flags = ShaderTypeMaterialShader;
    return desc;
}

constexpr ShaderTypeDesc CountedFirst = MakeCountedType(CountedFirstName);
constexpr ShaderTypeDesc CountedSecond = MakeCountedType(CountedSecondName);

MaterialShaderBundle MakeCountedBundle(const char* source, uint8 set) noexcept {
    MaterialShaderBundle bundle;
    bundle.formatId = CountedFormatId;
    memset(bundle.shaderSetId.bytes, set, sizeof(bundle.shaderSetId.bytes));
    bundle.materialSource = StringView(source);
    return bundle;
}

} // namespace

// 앞 후보가 먼저이고, 한 타입에서는 첫 조합이다. 정점 입력 축이 있는 타입은 칸의 정점 입력만 본다.
TEST(MaterialShaderStatistics_SlotsPickTheFirstCandidate) {
    constexpr VertexInputTypeId StaticInput = 7;
    constexpr VertexInputTypeId SkinnedInput = 8;
    const ShaderLibraryCombination plans[] = {
        {.type = &CountedFirst, .vertexInputType = StaticInput, .permutationId = 0},
        {.type = &CountedFirst, .vertexInputType = StaticInput, .permutationId = 1},
        {.type = &CountedFirst, .vertexInputType = SkinnedInput, .permutationId = 0},
        {.type = &CountedSecond}};
    const uint64 first = CountedFirstName.hash;
    const uint64 second = CountedSecondName.hash;
    const uint64 absent = CountedAbsentName.hash;
    CHECK(FindMaterialShaderSlot(plans, {.types = {first}, .vertexInputType = StaticInput}) == 0);
    CHECK(FindMaterialShaderSlot(plans, {.types = {first}, .vertexInputType = SkinnedInput}) == 2);
    CHECK(FindMaterialShaderSlot(plans, {.types = {first}}) == IndexNone);
    CHECK(FindMaterialShaderSlot(
              plans, {.types = {absent, second, first}, .vertexInputType = StaticInput}) == 3);
    CHECK(FindMaterialShaderSlot(plans, {.types = {absent}}) == IndexNone);
    // 0 뒤의 후보는 보지 않는다.
    CHECK(FindMaterialShaderSlot(plans, {.types = {0, second}}) == IndexNone);
    CHECK(FindMaterialShaderSlot({}, {.types = {second}}) == IndexNone);
}

// 칸마다 고른 셰이더의 명령 수를 받고, 같은 셰이더는 한 번만 컴파일하며, 셰이더의 오류는 그 칸의
// 상태다. 모르는 정점 입력과 형식이 다른 묶음은 실패다. 자리만 둔 형식은 컴파일하지 않는다.
TEST(MaterialShaderStatistics_CountsTheChosenShaders) {
    ManagerCase test;
    const char* skip = nullptr;
    if (!test.Make("materialstatistics", skip)) {
        if (skip != nullptr) {
            printf("[SKIP] MaterialShaderStatistics_CountsTheChosenShaders: %s\n", skip);
        }

        return;
    }

    REQUIRE(test.fixture.Write("Project/Shaders/StatisticsPass.rsf", CountedPassSource));
    ShaderCompileManager manager(test.Config("StatisticsWork"));
    REQUIRE(manager.Start());
    ShaderTypeRegistry registry(TestAllocator());
    const ShaderTypeDesc* const types[] = {&CountedFirst, &CountedSecond};
    REQUIRE(registry.Register(types));

    const MaterialShaderSlot slots[] = {{.types = {CountedAbsentName.hash, CountedFirstName.hash}},
                                        {.types = {CountedAbsentName.hash}},
                                        {.types = {CountedFirstName.hash, CountedSecondName.hash}}};
    MaterialShaderStatisticsDesc desc;
    desc.allocator = &TestAllocator();
    desc.registry = &registry;
    desc.manager = &manager;
    desc.format = &test.d3d12;
    desc.bundle = MakeCountedBundle(CountedShort, 1);
    desc.slots = slots;
    MaterialShaderStatisticsReport report(TestAllocator());
    const Array<MaterialShaderSlotResult>& results = report.slots;
    CHECK(CompileMaterialShaderStatistics(desc, report).Error() == ErrorCode::NotReady);
    REQUIRE(registry.Freeze());

    REQUIRE(CompileMaterialShaderStatistics(desc, report));
    REQUIRE(results.Size() == 3);
    CHECK(report.shaderCount == 2);
    CHECK(results[0].status == MaterialShaderSlotStatus::Counted);
    CHECK(results[0].type == CountedFirstName.hash);
    CHECK(results[0].statistics.source == ShaderStatisticsSource::Dxil);
    CHECK(results[0].statistics.instructions > 0);
    CHECK(results[1].status == MaterialShaderSlotStatus::Unused && results[1].type == 0);
    CHECK(results[2].status == MaterialShaderSlotStatus::Counted);
    CHECK(results[2].statistics == results[0].statistics);
    const uint32 shortCount = results[0].statistics.instructions;

    desc.bundle = MakeCountedBundle(CountedLong, 2);
    REQUIRE(CompileMaterialShaderStatistics(desc, report));
    REQUIRE(results.Size() == 3);
    CHECK(results[0].statistics.instructions > shortCount);

    desc.bundle = MakeCountedBundle(CountedBroken, 3);
    REQUIRE(CompileMaterialShaderStatistics(desc, report));
    REQUIRE(results.Size() == 3);
    CHECK(results[0].status == MaterialShaderSlotStatus::Failed);
    CHECK(results[0].type == CountedFirstName.hash);
    CHECK(strstr(results[0].diagnostics.CStr(), "missing") != nullptr);
    CHECK(results[1].status == MaterialShaderSlotStatus::Unused);

    const VertexInputTypeId unknown[] = {CountedAbsentName.hash};
    desc.bundle = MakeCountedBundle(CountedShort, 1);
    desc.bundle.vertexInputTypes = unknown;
    CHECK(CompileMaterialShaderStatistics(desc, report).Error() == ErrorCode::InvalidArgument);
    CHECK(results.IsEmpty());
    desc.bundle = MakeCountedBundle(CountedShort, 1);
    desc.bundle.formatId = "VULKAN_SM5";
    CHECK(CompileMaterialShaderStatistics(desc, report).Error() == ErrorCode::InvalidArgument);

    // 자리만 둔 형식은 칸 모두가 Unsupported다.
    ShaderFormatSnapshot placeholder(TestAllocator());
    REQUIRE(LoadShaderFormatSnapshot(ShaderFormatDirectory, "VULKAN_ANDROID", placeholder));
    REQUIRE(placeholder.definition.state == ShaderFormatState::Placeholder);
    desc.format = &placeholder;
    desc.bundle.formatId = "VULKAN_ANDROID";
    REQUIRE(CompileMaterialShaderStatistics(desc, report));
    REQUIRE(results.Size() == 3);
    CHECK(report.shaderCount == 0);
    CHECK(results[0].status == MaterialShaderSlotStatus::Unsupported &&
          results[2].status == MaterialShaderSlotStatus::Unsupported);
    manager.Shutdown();
}

} // namespace material_shader_statistics_tests_file
