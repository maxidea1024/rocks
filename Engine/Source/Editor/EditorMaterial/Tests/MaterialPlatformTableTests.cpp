#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/PlatformStats/MaterialPlatformTable.h"
#include "MaterialPlatformTestBench.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// Platform Stats의 표와 복사할 글의 시험이다(Docs/Design/MaterialEditor 14.6절 MED93·MED98).
namespace material_platform_table_tests_file {

using namespace material_platform_test;
using editor::MaterialPlatformCell;
using editor::MaterialPlatformNoticeKind;
using editor::MaterialPlatformRow;
using editor::MaterialPlatformStatsView;
using editor::MaterialPlatformTable;
using shader::MaterialShaderSlotStatus;
using shader::ShaderStatisticsSource;

constexpr usize NameColumns = editor::MaterialPlatformNameColumns;

struct TableBench {
    TableBench() noexcept : columns(allocator), shaders(allocator), table(allocator) {
        platforms = MakeTestPlatforms(allocator);
        ok = platforms &&
             editor::CollectMaterialPlatformShaders(material::MaterialTraitsDesc{}, {}, shaders);
    }

    // 번역한 열이다. isTranslated가 거짓이면 번역하지 못한 열이다.
    bool Add(StringView format, MaterialQualityLevel quality = MaterialQualityLevel::High,
             bool isTranslated = true) noexcept {
        MaterialPlatformColumn column(allocator);
        column.platform = FindTestPlatform(*platforms, format);
        column.quality = quality;
        if (!column.materialName.TryAssign("M_Rock")) {
            return false;
        }

        if (isTranslated) {
            shader::MaterialShaderBundle bundle;
            bundle.formatId = format;
            bundle.materialSource = "float4 MaterialColor();";
            auto copied = shader::MakeDevelopmentMaterialBundle(allocator, bundle);
            auto request =
                SharedPtr<shader::ShaderStatisticsRequest>::TryMake(allocator, allocator);
            if (!copied || !request) {
                return false;
            }

            column.statistics.bundle = Move(copied.Value());
            for (usize row = 0; row < shaders.Size(); ++row) {
                if (!column.rows.TryPushBack(row)) {
                    return false;
                }
            }

            column.request =
                SharedPtr<const shader::ShaderStatisticsRequest>(Move(request.Value()));
        }

        return column.platform != nullptr && columns.TryPushBack(Move(column)).IsOk();
    }

    bool Answer(usize column, const shader::ShaderStatistics& statistics,
                MaterialShaderSlotStatus status = MaterialShaderSlotStatus::Counted,
                StringView diagnostics = {}) noexcept {
        columns[column].answer =
            MakeTestAnswer(allocator, shaders.Size(), statistics, status, diagnostics);
        return static_cast<bool>(columns[column].answer);
    }

    MaterialPlatformStatsView View() const noexcept {
        const usize listed = columns.Size() - checked;
        return {.shaders = shaders.View(),
                .columns = columns.View().Slice(0, listed),
                .checked = columns.View().Slice(listed, checked)};
    }

    bool Build() noexcept {
        return editor::BuildMaterialPlatformTable(View(), table).IsOk();
    }

    // 첫 열이나 둘째 열의 이름이 name인 행이다(없으면 null).
    const MaterialPlatformRow* Row(StringView name) noexcept {
        for (const MaterialPlatformRow& row : table.rows) {
            for (usize column = 0; column + 1 < NameColumns && column < row.cells.Size();
                 ++column) {
                if (Shown(row.cells[column].text).View() == name) {
                    return &row;
                }
            }
        }

        return nullptr;
    }

    // name 행의 column번째 값이다(없으면 빈 셀).
    const MaterialPlatformCell& Value(StringView name, usize column = 0) noexcept {
        const MaterialPlatformRow* row = Row(name);
        CHECK(row != nullptr && row->cells.Size() > NameColumns + column);
        return row != nullptr && row->cells.Size() > NameColumns + column
                   ? row->cells[NameColumns + column]
                   : blank;
    }

    String Shown(const Text& text) noexcept {
        return ShownText(allocator, text);
    }

    SystemAllocator allocator;
    SharedPtr<const MaterialPlatforms> platforms;
    Array<MaterialPlatformColumn> columns;
    // 뒤에서 이만큼은 표에 없는 열이다.
    usize checked = 0;
    Array<MaterialPlatformShader> shaders;
    MaterialPlatformTable table;
    MaterialPlatformCell blank;
    bool ok = false;
};

// 행의 차례와 묶음의 이름, 값의 글이다.
TEST(MaterialPlatformTable_ListsTheRows) {
    TableBench bench;
    REQUIRE(bench.ok && bench.Add(PlatformVulkan));
    MaterialPlatformColumn& column = bench.columns[0];
    column.statistics.samplers = 3;
    column.statistics.maxSamplers = 16;
    column.statistics.texCoordInterpolants = 4;
    column.statistics.customInterpolants = 1;
    column.statistics.constantOutputs = 1;
    column.statistics.constantParameters = 2;
    column.statistics.constantOperations = 5;
    column.statistics.use.pixel.textureLookups = 4;
    column.statistics.use.pixel.doubleOperations[0] = 2;
    column.statistics.use.vertex.doubleOperations[3] = 1;
    REQUIRE(bench.Answer(0, {.source = ShaderStatisticsSource::SpirV,
                             .instructions = 120,
                             .textureInstructions = 4,
                             .flowControlInstructions = 2}));
    REQUIRE(bench.Build());

    REQUIRE(bench.table.header.Size() == NameColumns + 1);
    CHECK(bench.table.header[0].text.IsEmpty());
    CHECK(bench.Shown(bench.table.header[NameColumns].text).View() == "Vulkan SM5");
    CHECK(bench.table.header[NameColumns].isBold);

    // 이름, 품질, 빈 행, 픽셀, 빈 행, 정점, 빈 행, 자원 여섯이다.
    constexpr StringView Names[] = {"Name",
                                    "Quality",
                                    "",
                                    "Pixel Shader",
                                    "",
                                    "Vertex Shader",
                                    "",
                                    "Samplers",
                                    "Texture Lookups (Est.)",
                                    "Interpolators",
                                    "Shader Count",
                                    "Preshader Count",
                                    "Large World Coordinate Usages (Est.)"};
    constexpr usize RowCount = sizeof(Names) / sizeof(Names[0]);
    REQUIRE(bench.table.rows.Size() == RowCount);
    for (usize row = 0; row < RowCount; ++row) {
        const MaterialPlatformRow& item = bench.table.rows[row];
        REQUIRE(item.cells.IsEmpty() == Names[row].IsEmpty());
        CHECK(item.cells.IsEmpty() || bench.Shown(item.cells[0].text).View() == Names[row]);
        CHECK(item.cells.IsEmpty() || item.cells.Size() == bench.table.header.Size());
    }

    CHECK(bench.Shown(bench.table.rows[3].cells[1].text).View() == "Dynamically lit object");
    CHECK(bench.Shown(bench.table.rows[3].cells[2].text).View() == "Instruction Count");
    CHECK(bench.Shown(bench.Value("Name").text).View() == "M_Rock");
    CHECK(!bench.Value("Name").hasError);
    CHECK(bench.Shown(bench.Value("Quality").text).View() == "High Quality");
    CHECK(bench.Value("Quality").isBold);
    CHECK(bench.Shown(bench.Value("Pixel Shader").text).View() == "120");
    CHECK(bench.Shown(bench.Value("Pixel Shader").toolTip).View() ==
          "Base pass pixel shader with dynamic lighting\nInstructions: 120\n"
          "Texture instructions: 4\nFlow control instructions: 2");
    CHECK(bench.Shown(bench.Value("Samplers").text).View() == "3/16");
    CHECK(bench.Shown(bench.Value("Texture Lookups (Est.)").text).View() == "VS(0), PS(4)");
    CHECK(bench.Shown(bench.Value("Interpolators").text).View() == "5/8");
    CHECK(bench.Shown(bench.Value("Shader Count").text).View() == "40");
    CHECK(bench.Shown(bench.Value("Preshader Count").text).View() ==
          "Outputs: 1\nParameters: 2\nOperations: 5");
    CHECK(bench.Shown(bench.Value("Large World Coordinate Usages (Est.)").text).View() ==
          "Constructor: VS(0), PS(2)\nAdd: VS(1), PS(0)");
    CHECK(bench.table.notices.IsEmpty());
}

// DXIL은 DXBC로 어림해 보이고 센 값을 툴팁에 적는다. SPIR-V를 거치는 형식은 어림이라고 적는다.
TEST(MaterialPlatformTable_ExplainsEstimates) {
    TableBench bench;
    REQUIRE(bench.ok && bench.Add(PlatformD3D12) && bench.Add(PlatformGles) &&
            bench.Add(PlatformD3D11));
    REQUIRE(bench.Answer(0, {.source = ShaderStatisticsSource::Dxil, .instructions = 308}) &&
            bench.Answer(1, {.source = ShaderStatisticsSource::SpirV, .instructions = 308}) &&
            bench.Answer(2, {.source = ShaderStatisticsSource::Dxbc, .instructions = 308}));
    REQUIRE(bench.Build());
    // 308 * 119 / 307의 정수 몫이다.
    CHECK(bench.Shown(bench.Value("Pixel Shader", 0).text).View() == "119");
    CHECK(bench.Shown(bench.Value("Pixel Shader", 0).toolTip)
              .View()
              .Contains("Estimated from 308 DXIL instructions"));
    CHECK(bench.Shown(bench.Value("Pixel Shader", 1).text).View() == "308");
    CHECK(
        bench.Shown(bench.Value("Pixel Shader", 1).toolTip).View().Contains("intermediate SPIR-V"));
    CHECK(!bench.Shown(bench.Value("Pixel Shader", 2).toolTip).View().Contains("Estimated"));
}

// 번역하지 못한 열은 이름과 품질뿐이다. 모두 그러면 나머지 행이 없다. 오류는 표 위에 알린다.
TEST(MaterialPlatformTable_ShowsBrokenColumns) {
    TableBench bench;
    REQUIRE(bench.ok && bench.Add(PlatformD3D12, MaterialQualityLevel::Low, false));
    String error(bench.allocator);
    REQUIRE(error.TryAssign("Add: Missing input") &&
            bench.columns[0].errors.TryPushBack(Move(error)));
    REQUIRE(bench.Build());
    CHECK(bench.table.rows.Size() == 2);
    CHECK(bench.Value("Name").hasError);
    CHECK(bench.Shown(bench.Value("Name").toolTip).View() == "M_Rock\nAdd: Missing input");
    REQUIRE(bench.table.notices.Size() == 1);
    CHECK(bench.table.notices[0].kind == MaterialPlatformNoticeKind::Error);
    CHECK(bench.Shown(bench.table.notices[0].text).View() ==
          "[M_Rock/DirectX SM6: Low Quality] Add: Missing input");

    REQUIRE(bench.Add(PlatformVulkan) &&
            bench.Answer(1, {.source = ShaderStatisticsSource::SpirV, .instructions = 9}));
    REQUIRE(bench.Build());
    CHECK(bench.table.rows.Size() > 2);
    CHECK(bench.Value("Pixel Shader", 0).text.IsEmpty() &&
          bench.Value("Samplers", 0).text.IsEmpty());
    CHECK(bench.Shown(bench.Value("Pixel Shader", 1).text).View() == "9");
}

// 답이 없는 칸은 비었고 남은 열의 수를 알린다. 답할 쪽이 없으면 까닭을 알린다.
TEST(MaterialPlatformTable_TellsWhatIsMissing) {
    TableBench bench;
    REQUIRE(bench.ok && bench.Add(PlatformD3D12) && bench.Add(PlatformVulkan));
    REQUIRE(bench.Build());
    CHECK(bench.Value("Pixel Shader").text.IsEmpty() && bench.Value("Shader Count").text.IsEmpty());
    CHECK(!bench.Value("Samplers").text.IsEmpty());
    REQUIRE(bench.table.notices.Size() == 1);
    CHECK(bench.table.notices[0].kind == MaterialPlatformNoticeKind::Info);
    CHECK(bench.Shown(bench.table.notices[0].text).View() == "Compiling shaders: 2 left");

    MaterialPlatformStatsView view = bench.View();
    view.isServed = false;
    REQUIRE(editor::BuildMaterialPlatformTable(view, bench.table));
    REQUIRE(bench.table.notices.Size() == 1);
    CHECK(bench.table.notices[0].kind == MaterialPlatformNoticeKind::Warning);

    view = {};
    view.hasPlatform = false;
    view.hasQuality = false;
    REQUIRE(editor::BuildMaterialPlatformTable(view, bench.table));
    CHECK(bench.table.rows.IsEmpty() && bench.table.header.IsEmpty());
    REQUIRE(bench.table.notices.Size() == 2);
    CHECK(bench.Shown(bench.table.notices[0].text).View().StartsWith("No material quality"));
    CHECK(bench.Shown(bench.table.notices[1].text).View().StartsWith("No platform selected"));
}

// 셀 수 없는 형식은 까닭을 한 번만 알린다. 모든 열이 쓰지 않는 셰이더는 행이 없다.
TEST(MaterialPlatformTable_TellsWhyThereIsNoCount) {
    TableBench bench;
    REQUIRE(bench.ok && bench.Add(PlatformVulkan, MaterialQualityLevel::Low) &&
            bench.Add(PlatformVulkan));
    for (const usize column : {usize{0}, usize{1}}) {
        REQUIRE(bench.Answer(column, {}, MaterialShaderSlotStatus::Unsupported,
                             "No tool counts this format\nDetails"));
    }

    REQUIRE(bench.Build());
    CHECK(bench.Shown(bench.Value("Pixel Shader").text).View() == "n/a");
    CHECK(bench.Shown(bench.Value("Pixel Shader").toolTip).View() == "No tool counts this format");
    REQUIRE(bench.table.notices.Size() == 1);
    CHECK(bench.Shown(bench.table.notices[0].text).View() ==
          "Vulkan SM5: No tool counts this format");

    REQUIRE(bench.Answer(0, {}, MaterialShaderSlotStatus::Unused) &&
            bench.Answer(1, {.source = ShaderStatisticsSource::SpirV, .instructions = 5}));
    REQUIRE(bench.Build());
    CHECK(bench.Shown(bench.Value("Pixel Shader", 0).text).View() == "Not used");
    REQUIRE(bench.Answer(1, {}, MaterialShaderSlotStatus::Unused) && bench.Build());
    CHECK(bench.Row("Pixel Shader") == nullptr && bench.Row("Vertex Shader") == nullptr);
    CHECK(bench.Row("Samplers") != nullptr);
}

// 표에 없는 열은 오류와 남은 수로만 보인다. 열마다 자기 이름을 쓴다.
TEST(MaterialPlatformTable_TellsTheErrorsOfCheckedColumns) {
    TableBench bench;
    REQUIRE(bench.ok && bench.Add(PlatformVulkan) && bench.Add(PlatformVulkan) &&
            bench.Add(PlatformVulkan));
    bench.checked = 1;
    bench.columns[1].subject = 1;
    bench.columns[2].subject = 2;
    String error(bench.allocator);
    REQUIRE(bench.columns[1].materialName.TryAssign("MI_Shown") &&
            bench.columns[2].materialName.TryAssign("MI_Checked") && error.TryAssign("broken") &&
            bench.columns[2].errors.TryPushBack(Move(error)));
    REQUIRE(bench.Build());
    CHECK(bench.table.header.Size() == NameColumns + 2);
    CHECK(bench.Shown(bench.Value("Name", 0).text).View() == "M_Rock");
    CHECK(bench.Shown(bench.Value("Name", 1).text).View() == "MI_Shown");
    REQUIRE(bench.table.notices.Size() == 2);
    CHECK(bench.Shown(bench.table.notices[0].text).View() ==
          "[MI_Checked/Vulkan SM5: High Quality] broken");
    CHECK(bench.Shown(bench.table.notices[1].text).View() == "Compiling shaders: 3 left");

    // 인스턴스의 열이 있으면 복사한 글도 이름을 적는다.
    const shader::ShaderStatistics counted{.source = ShaderStatisticsSource::SpirV,
                                           .instructions = 12};
    REQUIRE(bench.Answer(1, counted) && bench.Answer(2, counted));
    String text(bench.allocator);
    REQUIRE(editor::WriteMaterialPlatformStatsText(bench.View(), text));
    CHECK(text.View().Contains("\nMI_Shown: Vulkan SM5, High Quality\n"));
    CHECK(!text.View().Contains("MI_Checked"));
}

// 복사한 글은 형식마다 이름과 셰이더의 명령 수다. 센 셰이더가 없으면 비었다.
TEST(MaterialPlatformTable_WritesTheCopiedText) {
    TableBench bench;
    REQUIRE(bench.ok && bench.Add(PlatformVulkan));
    String text(bench.allocator);
    REQUIRE(editor::WriteMaterialPlatformStatsText(bench.View(), text));
    CHECK(text.IsEmpty());

    REQUIRE(bench.Answer(0, {.source = ShaderStatisticsSource::SpirV, .instructions = 12}));
    REQUIRE(editor::WriteMaterialPlatformStatsText(bench.View(), text));
    CHECK(text.View() == "=============================================\n"
                         "Vulkan SM5, High Quality\n"
                         "---------------------------------------------\n"
                         "Dynamically lit object\n"
                         "Base pass pixel shader with dynamic lighting\n"
                         "Instructions: 12\n"
                         "\n"
                         "---------------------------------------------\n"
                         "Static Mesh\n"
                         "Base pass vertex shader for static meshes\n"
                         "Instructions: 12\n");
}

} // namespace material_platform_table_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
