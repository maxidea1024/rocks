#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformTable.h"

#include "MaterialPlatformColumn.h"
#include "MaterialPlatformShaders.h"
#include "MaterialPlatforms.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <MaterialCompiler/MaterialResourceUse.h>

namespace rocks::editor {

namespace {

// DXIL 명령 수를 같은 셰이더의 DXBC 명령 수로 어림하는 비율이다(UE D3DShaderCompilerDXC.cpp
// 1213–1215행의 값).
constexpr uint64 DxilToDxbcNumerator = 119;
constexpr uint64 DxilToDxbcDenominator = 307;
// 보간기 하나가 나르는 scalar 수다.
constexpr uint32 InterpolatorScalars = 4;

constexpr TextLiteral PlatformNameRowText = Loc("MaterialEditor.PlatformStats.Name", "Name");
constexpr TextLiteral PlatformNameRowToolTip =
    Loc("MaterialEditor.PlatformStats.NameToolTip", "Name of the material");
constexpr TextLiteral PlatformQualityRowText =
    Loc("MaterialEditor.PlatformStats.Quality", "Quality");
constexpr TextLiteral PlatformQualityRowToolTip =
    Loc("MaterialEditor.PlatformStats.QualityToolTip", "Material quality level");
constexpr TextLiteral PlatformInstructionsText =
    Loc("MaterialEditor.PlatformStats.InstructionCount", "Instruction Count");
constexpr TextLiteral PlatformInstructionsToolTip = Loc(
    "MaterialEditor.PlatformStats.InstructionCountToolTip", "Number of instructions in the shader");
constexpr TextLiteral PlatformUnavailableText =
    Loc("MaterialEditor.PlatformStats.NotAvailable", "n/a");
constexpr TextLiteral PlatformUnusedText = Loc("MaterialEditor.PlatformStats.NotUsed", "Not used");
constexpr TextLiteral PlatformUnusedToolTip =
    Loc("MaterialEditor.PlatformStats.NotUsedToolTip",
        "The material does not use this shader on this platform");
constexpr TextLiteral PlatformFailedToolTip = Loc("MaterialEditor.PlatformStats.FailedToolTip",
                                                  "The shader has errors. See the messages above");
constexpr TextLiteral PlatformNotCompiledText =
    Loc("MaterialEditor.PlatformStats.NotCompiled", "The shader could not be compiled");

// 명령 수의 툴팁이다.
constexpr TextLiteral PlatformInstructionsLine =
    Loc("MaterialEditor.PlatformStats.InstructionsLine",
        "{Description}\nInstructions: {Count, number}");
constexpr TextLiteral PlatformInstructionKindsLine =
    Loc("MaterialEditor.PlatformStats.InstructionKinds",
        "{Text}\nTexture instructions: {Textures, number}\nFlow control instructions: {Flow, "
        "number}");
constexpr TextLiteral PlatformDxilLine =
    Loc("MaterialEditor.PlatformStats.DxilNote",
        "{Text}\nEstimated from {Count, number} DXIL instructions, so that it compares with "
        "Shader Model 5");
constexpr TextLiteral PlatformIntermediateLine =
    Loc("MaterialEditor.PlatformStats.IntermediateNote",
        "{Text}\nEstimated from the intermediate SPIR-V code of the shader");

constexpr TextLiteral PlatformSamplersText =
    Loc("MaterialEditor.PlatformStats.Samplers", "Samplers");
constexpr TextLiteral PlatformSamplersToolTip =
    Loc("MaterialEditor.PlatformStats.SamplersToolTip", "Texture samplers");
constexpr TextLiteral PlatformSamplersDetail =
    Loc("MaterialEditor.PlatformStats.SamplersDetail",
        "Texture samplers: {Used, number}/{Limit, number}");
constexpr TextLiteral PlatformLookupsText =
    Loc("MaterialEditor.PlatformStats.TextureLookups", "Texture Lookups (Est.)");
constexpr TextLiteral PlatformLookupsToolTip =
    Loc("MaterialEditor.PlatformStats.TextureLookupsToolTip",
        "Estimated number of textures the material reads in each shader stage");
constexpr TextLiteral PlatformLookupsValue =
    Loc("MaterialEditor.PlatformStats.TextureLookupsValue",
        "VS({Vertex, number}), PS({Pixel, number})", {.note = "Vertex and pixel shader"});
constexpr TextLiteral PlatformLookupsDetail =
    Loc("MaterialEditor.PlatformStats.TextureLookupsDetail",
        "Texture lookups (estimated): vertex shader {Vertex, number}, pixel shader {Pixel, "
        "number}");
constexpr TextLiteral PlatformInterpolatorsText =
    Loc("MaterialEditor.PlatformStats.Interpolators", "Interpolators");
constexpr TextLiteral PlatformInterpolatorsToolTip =
    Loc("MaterialEditor.PlatformStats.InterpolatorsToolTip",
        "Values the vertex shader sends to the pixel shader");
constexpr TextLiteral PlatformInterpolatorsDetail =
    Loc("MaterialEditor.PlatformStats.InterpolatorsDetail",
        "User interpolators: {Used, number}/{Limit, number} scalars ({Vectors, plural, "
        "one {# vector} other {# vectors}})\nTexture coordinates: {Coordinates, number}\nCustom: "
        "{Custom, number}");
constexpr TextLiteral PlatformRatioText =
    Loc("MaterialEditor.PlatformStats.UsedOfLimit", "{Used, number}/{Limit, number}");
constexpr TextLiteral PlatformShaderCountText =
    Loc("MaterialEditor.PlatformStats.ShaderCount", "Shader Count");
constexpr TextLiteral PlatformShaderCountToolTip =
    Loc("MaterialEditor.PlatformStats.ShaderCountToolTip",
        "Number of shaders that are compiled for the material");
constexpr TextLiteral PlatformShaderCountDetail =
    Loc("MaterialEditor.PlatformStats.ShaderCountDetail", "Shaders: {Count, number}");
constexpr TextLiteral PlatformPreshadersText =
    Loc("MaterialEditor.PlatformStats.PreshaderCount", "Preshader Count");
constexpr TextLiteral PlatformPreshadersToolTip =
    Loc("MaterialEditor.PlatformStats.PreshaderCountToolTip",
        "Constant expressions of the material that the CPU calculates");
constexpr TextLiteral PlatformPreshadersValue =
    Loc("MaterialEditor.PlatformStats.PreshaderCountValue",
        "Outputs: {Outputs, number}\nParameters: {Parameters, number}\nOperations: {Operations, "
        "number}");
constexpr TextLiteral PlatformDoublesText =
    Loc("MaterialEditor.PlatformStats.LargeCoordinates", "Large World Coordinate Usages (Est.)");
constexpr TextLiteral PlatformDoublesToolTip =
    Loc("MaterialEditor.PlatformStats.LargeCoordinatesToolTip",
        "Estimated number of operations on large world coordinates, by kind");
constexpr TextLiteral PlatformDoublesLine =
    Loc("MaterialEditor.PlatformStats.LargeCoordinatesLine",
        "{Kind}: VS({Vertex, number}), PS({Pixel, number})", {.note = "Vertex and pixel shader"});
constexpr TextLiteral PlatformLinesText = Invariant("{Text}\n{Line}");

// DoubleOperationKind의 차례다(UE ELWCFunctionKind의 표시 이름).
constexpr TextLiteral PlatformDoubleKinds[] = {
    Loc("MaterialEditor.PlatformStats.DoubleConstructor", "Constructor"),
    Loc("MaterialEditor.PlatformStats.DoublePromote", "Promote"),
    Loc("MaterialEditor.PlatformStats.DoubleDemote", "Demote"),
    Loc("MaterialEditor.PlatformStats.DoubleAdd", "Add"),
    Loc("MaterialEditor.PlatformStats.DoubleSubtract", "Subtract"),
    Loc("MaterialEditor.PlatformStats.DoubleDivide", "Divide"),
    Loc("MaterialEditor.PlatformStats.DoubleMultiplyVectorVector", "Multiply (Vector, Vector)"),
    Loc("MaterialEditor.PlatformStats.DoubleMultiplyVectorMatrix", "Multiply (Vector, Matrix)"),
    Loc("MaterialEditor.PlatformStats.DoubleMultiplyMatrixMatrix", "Multiply (Matrix, Matrix)"),
    Loc("MaterialEditor.PlatformStats.DoubleOther", "Other"),
};
static_assert(sizeof(PlatformDoubleKinds) / sizeof(PlatformDoubleKinds[0]) ==
              material::DoubleOperationKindCount);

// 묶음의 이름과 툴팁이다. MaterialPlatformStage의 차례다.
struct PlatformStageText {
    TextLiteral name;
    TextLiteral toolTip;
};

constexpr PlatformStageText PlatformStages[] = {
    {Loc("MaterialEditor.PlatformStats.PixelShader", "Pixel Shader"),
     Loc("MaterialEditor.PlatformStats.PixelShaderToolTip",
         "Pixel shaders that show what the material costs")},
    {Loc("MaterialEditor.PlatformStats.VertexShader", "Vertex Shader"),
     Loc("MaterialEditor.PlatformStats.VertexShaderToolTip",
         "Vertex shaders that show what the material costs")},
    {Loc("MaterialEditor.PlatformStats.ComputeShader", "Compute Shader"),
     Loc("MaterialEditor.PlatformStats.ComputeShaderToolTip",
         "Compute shaders that show what the material costs")},
};
static_assert(sizeof(PlatformStages) / sizeof(PlatformStages[0]) == MaterialPlatformStageCount);

constexpr TextLiteral PlatformNoQualityText =
    Loc("MaterialEditor.PlatformStats.NoQuality",
        "No material quality selected. Please use the 'Settings' button and choose the desired "
        "quality level to be analyzed.");
constexpr TextLiteral PlatformNoPlatformText =
    Loc("MaterialEditor.PlatformStats.NoPlatform",
        "No platform selected. Please use the 'Settings' button and choose desired platform to be "
        "analyzed.");
constexpr TextLiteral PlatformNotServedText =
    Loc("MaterialEditor.PlatformStats.NotServed",
        "This run does not compile shaders, so the instruction counts stay empty.");
constexpr TextLiteral PlatformErrorText =
    Loc("MaterialEditor.PlatformStats.ColumnError", "[{Material}/{Platform}: {Quality}] {Message}");
constexpr TextLiteral PlatformUncountedText =
    Loc("MaterialEditor.PlatformStats.Uncounted", "{Platform}: {Reason}");
constexpr TextLiteral PlatformWaitingText =
    Loc("MaterialEditor.PlatformStats.Compiling", "Compiling shaders: {Count, number} left");

// 복사한 글의 구분선이다(UE와 같다).
constexpr StringView PlatformCopyColumnLine = "=============================================\n";
constexpr StringView PlatformCopyShaderLine = "---------------------------------------------\n";

StringView FirstPlatformLine(StringView text) noexcept {
    const usize end = text.Find("\n");
    return end == StringView::NotFound ? text : text.SliceBytes(0, end);
}

const shader::MaterialShaderSlotResult* FindPlatformSlot(const MaterialPlatformColumn& column,
                                                         usize shader) noexcept {
    if (!column.answer || column.answer->error != ErrorCode::None) {
        return nullptr;
    }

    const Span<const shader::MaterialShaderSlotResult> slots = column.answer->report.slots.View();
    for (usize slot = 0; slot < column.rows.Size() && slot < slots.Size(); ++slot) {
        if (column.rows[slot] == shader) {
            return &slots[slot];
        }
    }

    return nullptr;
}

MaterialPlatformCell MakeUnusedCell() noexcept {
    return {.text = Text(PlatformUnusedText),
            .toolTip = Text(PlatformUnusedToolTip),
            .color = ui::ColorRef{ui::ColorSource::SubduedForeground}};
}

uint64 PlatformInstructions(const shader::ShaderStatistics& statistics) noexcept {
    return statistics.source == shader::ShaderStatisticsSource::Dxil
               ? statistics.instructions * DxilToDxbcNumerator / DxilToDxbcDenominator
               : statistics.instructions;
}

// 형식의 코드가 SPIR-V가 아닌데 SPIR-V를 세었는가다.
bool IsIntermediateCount(const MaterialPlatform& platform,
                         const shader::ShaderStatistics& statistics) noexcept {
    return statistics.source == shader::ShaderStatisticsSource::SpirV &&
           platform.facts.backend != shader::ShaderBackend::Vulkan;
}

Text SlotReason(const shader::MaterialShaderSlotResult& slot) noexcept {
    const StringView line = FirstPlatformLine(slot.diagnostics.View());
    return line.IsEmpty() ? Text(PlatformNotCompiledText) : Text::FromValue(line);
}

MaterialPlatformCell MakeInstructionCell(const MaterialPlatformColumn& column,
                                         const MaterialPlatformShader& item,
                                         usize shader) noexcept {
    // 다른 대상만 쓰는 행이다. 물을 것이 없으므로 답을 기다리지 않는다.
    if (!column.rows.Contains(shader)) {
        return MakeUnusedCell();
    }

    MaterialPlatformCell cell;
    if (column.answer && column.answer->error != ErrorCode::None) {
        cell.text = Text(PlatformUnavailableText);
        cell.toolTip = Text(PlatformNotCompiledText);
        return cell;
    }

    const shader::MaterialShaderSlotResult* slot = FindPlatformSlot(column, shader);
    if (slot == nullptr) {
        return cell;
    }

    switch (slot->status) {
    case shader::MaterialShaderSlotStatus::Unused:
        return MakeUnusedCell();
    case shader::MaterialShaderSlotStatus::Failed:
        cell.text = Text(PlatformUnavailableText);
        cell.toolTip = Text(PlatformFailedToolTip);
        return cell;
    case shader::MaterialShaderSlotStatus::Unsupported:
    case shader::MaterialShaderSlotStatus::NotCompiled:
        cell.text = Text(PlatformUnavailableText);
        cell.toolTip = SlotReason(*slot);
        return cell;
    case shader::MaterialShaderSlotStatus::Counted:
        break;
    }

    const shader::ShaderStatistics& statistics = slot->statistics;
    const uint64 shown = PlatformInstructions(statistics);
    cell.text = Text::Integer(static_cast<int64>(shown));
    cell.toolTip = Text::Format(Text(PlatformInstructionsLine),
                                {{"Description", Text(item.description)}, {"Count", shown}});
    if (statistics.source == shader::ShaderStatisticsSource::Dxil) {
        cell.toolTip = Text::Format(Text(PlatformDxilLine),
                                    {{"Text", Move(cell.toolTip)},
                                     {"Count", static_cast<uint64>(statistics.instructions)}});
    } else if (IsIntermediateCount(*column.platform, statistics)) {
        cell.toolTip = Text::Format(Text(PlatformIntermediateLine), {{"Text", Move(cell.toolTip)}});
    }

    cell.toolTip =
        Text::Format(Text(PlatformInstructionKindsLine),
                     {{"Text", Move(cell.toolTip)},
                      {"Textures", static_cast<uint64>(statistics.textureInstructions)},
                      {"Flow", static_cast<uint64>(statistics.flowControlInstructions)}});
    return cell;
}

MaterialPlatformCell MakeSamplerCell(const MaterialPlatformColumn& column) noexcept {
    const uint64 used = column.statistics.samplers;
    const uint64 limit = column.statistics.maxSamplers;
    return {.text = Text::Format(Text(PlatformRatioText), {{"Used", used}, {"Limit", limit}}),
            .toolTip =
                Text::Format(Text(PlatformSamplersDetail), {{"Used", used}, {"Limit", limit}})};
}

MaterialPlatformCell MakeLookupCell(const MaterialPlatformColumn& column) noexcept {
    const uint64 vertex = column.statistics.use.vertex.textureLookups;
    const uint64 pixel = column.statistics.use.pixel.textureLookups;
    return {.text =
                Text::Format(Text(PlatformLookupsValue), {{"Vertex", vertex}, {"Pixel", pixel}}),
            .toolTip =
                Text::Format(Text(PlatformLookupsDetail), {{"Vertex", vertex}, {"Pixel", pixel}})};
}

MaterialPlatformCell MakeInterpolatorCell(const MaterialPlatformColumn& column) noexcept {
    const uint32 used =
        column.statistics.texCoordInterpolants + column.statistics.customInterpolants;
    const uint32 vectors = (used + InterpolatorScalars - 1) / InterpolatorScalars;
    const uint64 limit = static_cast<uint64>(vectors) * InterpolatorScalars;
    return {.text = Text::Format(Text(PlatformRatioText),
                                 {{"Used", static_cast<uint64>(used)}, {"Limit", limit}}),
            .toolTip = Text::Format(
                Text(PlatformInterpolatorsDetail),
                {{"Used", static_cast<uint64>(used)},
                 {"Limit", limit},
                 {"Vectors", static_cast<uint64>(vectors)},
                 {"Coordinates", static_cast<uint64>(column.statistics.texCoordInterpolants)},
                 {"Custom", static_cast<uint64>(column.statistics.customInterpolants)}})};
}

MaterialPlatformCell MakeShaderCountCell(const MaterialPlatformColumn& column) noexcept {
    MaterialPlatformCell cell;
    if (column.answer && column.answer->error == ErrorCode::None) {
        const uint64 count = column.answer->report.shaderCount;
        cell.text = Text::Integer(static_cast<int64>(count));
        cell.toolTip = Text::Format(Text(PlatformShaderCountDetail), {{"Count", count}});
    }

    return cell;
}

MaterialPlatformCell MakePreshaderCell(const MaterialPlatformColumn& column) noexcept {
    MaterialPlatformCell cell;
    cell.text =
        Text::Format(Text(PlatformPreshadersValue),
                     {{"Outputs", static_cast<uint64>(column.statistics.constantOutputs)},
                      {"Parameters", static_cast<uint64>(column.statistics.constantParameters)},
                      {"Operations", static_cast<uint64>(column.statistics.constantOperations)}});
    cell.toolTip = cell.text.Clone();
    return cell;
}

MaterialPlatformCell MakeDoubleCell(const MaterialPlatformColumn& column) noexcept {
    MaterialPlatformCell cell;
    for (usize kind = 0; kind < material::DoubleOperationKindCount; ++kind) {
        const uint64 vertex = column.statistics.use.vertex.doubleOperations[kind];
        const uint64 pixel = column.statistics.use.pixel.doubleOperations[kind];
        if (vertex + pixel == 0) {
            continue;
        }

        Text line = Text::Format(
            Text(PlatformDoublesLine),
            {{"Kind", Text(PlatformDoubleKinds[kind])}, {"Vertex", vertex}, {"Pixel", pixel}});
        cell.text = cell.text.IsEmpty()
                        ? Move(line)
                        : Text::Format(Text(PlatformLinesText),
                                       {{"Text", Move(cell.text)}, {"Line", Move(line)}});
    }

    cell.toolTip = cell.text.Clone();
    return cell;
}

// 자원의 행 하나다.
struct PlatformResourceRow {
    TextLiteral name;
    TextLiteral toolTip;
    MaterialPlatformCell (*make)(const MaterialPlatformColumn&) noexcept;
};

constexpr PlatformResourceRow PlatformResourceRows[] = {
    {PlatformSamplersText, PlatformSamplersToolTip, &MakeSamplerCell},
    {PlatformLookupsText, PlatformLookupsToolTip, &MakeLookupCell},
    {PlatformInterpolatorsText, PlatformInterpolatorsToolTip, &MakeInterpolatorCell},
    {PlatformShaderCountText, PlatformShaderCountToolTip, &MakeShaderCountCell},
    {PlatformPreshadersText, PlatformPreshadersToolTip, &MakePreshaderCell},
    {PlatformDoublesText, PlatformDoublesToolTip, &MakeDoubleCell},
};

MaterialPlatformCell MakeNameCell(const TextLiteral& name, const TextLiteral& toolTip) noexcept {
    return {.text = Text(name), .toolTip = Text(toolTip)};
}

// 이름 열 셋을 채운 행이다. 비운 칸은 빈 셀이다.
Result<MaterialPlatformRow> MakePlatformRow(Allocator& allocator, MaterialPlatformCell&& group,
                                            MaterialPlatformCell&& shader = {},
                                            MaterialPlatformCell&& kind = {}) noexcept {
    MaterialPlatformRow row(allocator);
    MaterialPlatformCell* const names[MaterialPlatformNameColumns] = {&group, &shader, &kind};
    for (MaterialPlatformCell* name : names) {
        if (auto added = row.cells.TryPushBack(Move(*name)); !added) {
            return Result<MaterialPlatformRow>::Failure(added.Error());
        }
    }

    return Result<MaterialPlatformRow>::Success(Move(row));
}

// make(열)의 셀을 붙인 행을 더한다. 번역하지 못한 열은 isEveryColumn이 아니면 빈칸이다.
template <typename Make>
Result<void> AddPlatformRow(const MaterialPlatformStatsView& view,
                            Result<MaterialPlatformRow>&& made, bool isEveryColumn, Make&& make,
                            MaterialPlatformTable& out) noexcept {
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    MaterialPlatformRow row = Move(made.Value());
    for (const MaterialPlatformColumn& column : view.columns) {
        const bool isBlank = !isEveryColumn && column.IsBroken();
        if (auto added = row.cells.TryPushBack(isBlank ? MaterialPlatformCell{} : make(column));
            !added) {
            return added;
        }
    }

    return out.rows.TryPushBack(Move(row));
}

// 보이는 열이 모두 그 셰이더를 쓰지 않는가다. 물은 열은 답을 보고 안다.
bool IsUnusedShader(const MaterialPlatformStatsView& view, usize shader) noexcept {
    bool isKnown = false;
    for (const MaterialPlatformColumn& column : view.columns) {
        if (column.IsBroken()) {
            continue;
        }

        isKnown = true;
        if (!column.rows.Contains(shader)) {
            continue;
        }

        const shader::MaterialShaderSlotResult* slot = FindPlatformSlot(column, shader);
        if (slot == nullptr || slot->status != shader::MaterialShaderSlotStatus::Unused) {
            return false;
        }
    }

    return isKnown;
}

Result<void> AddShaderRows(const MaterialPlatformStatsView& view,
                           MaterialPlatformTable& out) noexcept {
    Allocator& allocator = out.rows.GetAllocator();
    for (usize number = 0; number < MaterialPlatformStageCount; ++number) {
        const auto stage = static_cast<MaterialPlatformStage>(number);
        bool isFirst = true;
        for (usize shader = 0; shader < view.shaders.Size(); ++shader) {
            const MaterialPlatformShader& item = view.shaders[shader];
            if (item.stage != stage || IsUnusedShader(view, shader)) {
                continue;
            }

            // 묶음의 이름은 첫 행에만 쓴다.
            MaterialPlatformCell group =
                isFirst ? MakeNameCell(PlatformStages[number].name, PlatformStages[number].toolTip)
                        : MaterialPlatformCell{};
            isFirst = false;
            auto added = AddPlatformRow(
                view,
                MakePlatformRow(
                    allocator, Move(group), MakeNameCell(item.name, item.description),
                    MakeNameCell(PlatformInstructionsText, PlatformInstructionsToolTip)),
                false,
                [&item, shader](const MaterialPlatformColumn& column) noexcept {
                    return MakeInstructionCell(column, item, shader);
                },
                out);
            if (!added) {
                return added;
            }
        }

        if (isFirst) {
            continue;
        }

        if (auto spaced = out.rows.TryPushBack(MaterialPlatformRow(allocator)); !spaced) {
            return spaced;
        }
    }

    return Result<void>::Success();
}

Result<void> AddNotice(MaterialPlatformNoticeKind kind, Text&& text,
                       MaterialPlatformTable& out) noexcept {
    return out.notices.TryPushBack({.kind = kind, .text = Move(text)});
}

Result<void> AddColumnErrors(const MaterialPlatformColumn& column,
                             MaterialPlatformTable& out) noexcept {
    const Array<String>* const lists[] = {&column.errors, &column.shaderErrors};
    for (const Array<String>* list : lists) {
        for (const String& error : *list) {
            auto added =
                AddNotice(MaterialPlatformNoticeKind::Error,
                          Text::Format(Text(PlatformErrorText),
                                       {{"Material", Text::FromValue(column.materialName.View())},
                                        {"Platform", MaterialPlatformLabel(*column.platform)},
                                        {"Quality", MaterialPlatformQualityLabel(column.quality)},
                                        {"Message", Text::FromValue(error.View())}}),
                          out);
            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// 명령 수를 셀 수 없는 까닭이다. 형식이 같은 열은 까닭도 같으므로 한 번만 알린다.
Result<void> AddUncountedNotice(const MaterialPlatformStatsView& view, usize index,
                                MaterialPlatformTable& out) noexcept {
    const auto findSlot = [](const MaterialPlatformColumn& column) noexcept {
        const shader::MaterialShaderSlotResult* found = nullptr;
        const usize count = column.answer && column.answer->error == ErrorCode::None
                                ? column.answer->report.slots.Size()
                                : 0;
        for (usize slot = 0; found == nullptr && slot < count; ++slot) {
            const shader::MaterialShaderSlotResult& result = column.answer->report.slots[slot];
            if (result.status == shader::MaterialShaderSlotStatus::Unsupported ||
                result.status == shader::MaterialShaderSlotStatus::NotCompiled) {
                found = &result;
            }
        }

        return found;
    };
    const MaterialPlatformColumn& column = view.columns[index];
    const shader::MaterialShaderSlotResult* slot = findSlot(column);
    if (slot == nullptr) {
        return Result<void>::Success();
    }

    for (usize before = 0; before < index; ++before) {
        const MaterialPlatformColumn& other = view.columns[before];
        if (other.platform == column.platform && findSlot(other) != nullptr) {
            return Result<void>::Success();
        }
    }

    return AddNotice(MaterialPlatformNoticeKind::Warning,
                     Text::Format(Text(PlatformUncountedText),
                                  {{"Platform", MaterialPlatformLabel(*column.platform)},
                                   {"Reason", SlotReason(*slot)}}),
                     out);
}

Result<void> AddNotices(const MaterialPlatformStatsView& view,
                        MaterialPlatformTable& out) noexcept {
    if (!view.hasQuality) {
        if (auto added =
                AddNotice(MaterialPlatformNoticeKind::Warning, Text(PlatformNoQualityText), out);
            !added) {
            return added;
        }
    }

    if (!view.hasPlatform) {
        if (auto added =
                AddNotice(MaterialPlatformNoticeKind::Warning, Text(PlatformNoPlatformText), out);
            !added) {
            return added;
        }
    }

    uint64 waiting = 0;
    for (usize index = 0; index < view.columns.Size(); ++index) {
        waiting += view.columns[index].IsWaiting() ? 1 : 0;
        Result<void> added = AddColumnErrors(view.columns[index], out);
        if (added) {
            added = AddUncountedNotice(view, index, out);
        }

        if (!added) {
            return added;
        }
    }

    for (const MaterialPlatformColumn& column : view.checked) {
        waiting += column.IsWaiting() ? 1 : 0;
        if (auto added = AddColumnErrors(column, out); !added) {
            return added;
        }
    }

    if (waiting == 0) {
        return Result<void>::Success();
    }

    return view.isServed
               ? AddNotice(MaterialPlatformNoticeKind::Info,
                           Text::Format(Text(PlatformWaitingText), {{"Count", waiting}}), out)
               : AddNotice(MaterialPlatformNoticeKind::Warning, Text(PlatformNotServedText), out);
}

Result<void> AddHeader(const MaterialPlatformStatsView& view, MaterialPlatformTable& out) noexcept {
    for (usize name = 0; name < MaterialPlatformNameColumns; ++name) {
        if (auto added = out.header.TryPushBack({}); !added) {
            return added;
        }
    }

    for (const MaterialPlatformColumn& column : view.columns) {
        const MaterialPlatform& platform = *column.platform;
        auto added = out.header.TryPushBack(
            {.text = MaterialPlatformLabel(platform),
             .toolTip = MaterialPlatformDescription(platform),
             .color = ui::ColorRef::FromTheme(MaterialPlatformCategoryColor(platform.category)),
             .isBold = true});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

MaterialPlatformCell MakeMaterialNameCell(const MaterialPlatformColumn& column) noexcept {
    MaterialPlatformCell cell{.text = Text::FromValue(column.materialName.View()),
                              .toolTip = Text::FromValue(column.materialName.View()),
                              .hasError = column.HasErrors()};
    const Array<String>* const lists[] = {&column.errors, &column.shaderErrors};
    for (const Array<String>* list : lists) {
        for (const String& error : *list) {
            cell.toolTip =
                Text::Format(Text(PlatformLinesText), {{"Text", Move(cell.toolTip)},
                                                       {"Line", Text::FromValue(error.View())}});
        }
    }

    return cell;
}

Result<void> AppendPlatformText(const Text& text, StringBuilderBase& out) noexcept {
    auto shown = ResolveText(text, TextContextSnapshot::Source());
    return shown ? out.TryAppend(shown.Value().value.View()) : Result<void>::Failure(shown.Error());
}

// 셰이더 하나의 구분선, 이름, 설명, 명령 수다.
Result<void> AppendShaderText(const MaterialPlatformShader& item,
                              const shader::ShaderStatistics& statistics,
                              StringBuilderBase& out) noexcept {
    Result<void> written = out.TryAppend(PlatformCopyShaderLine);
    if (written) {
        written = AppendPlatformText(Text(item.name), out);
    }

    if (written) {
        written = out.TryAppend("\n");
    }

    if (written) {
        written = AppendPlatformText(Text::Format(Text(PlatformInstructionsLine),
                                                  {{"Description", Text(item.description)},
                                                   {"Count", PlatformInstructions(statistics)}}),
                                     out);
    }

    return written ? out.TryAppend("\n") : Move(written);
}

} // namespace

Result<void> BuildMaterialPlatformTable(const MaterialPlatformStatsView& view,
                                        MaterialPlatformTable& out) noexcept {
    out.header.Clear();
    out.rows.Clear();
    out.notices.Clear();
    if (auto noted = AddNotices(view, out); !noted) {
        return noted;
    }

    if (view.columns.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& allocator = out.rows.GetAllocator();
    Result<void> added = AddHeader(view, out);
    if (added) {
        added = AddPlatformRow(
            view,
            MakePlatformRow(allocator, MakeNameCell(PlatformNameRowText, PlatformNameRowToolTip)),
            true, &MakeMaterialNameCell, out);
    }

    if (added) {
        added = AddPlatformRow(
            view,
            MakePlatformRow(allocator,
                            MakeNameCell(PlatformQualityRowText, PlatformQualityRowToolTip)),
            true,
            [](const MaterialPlatformColumn& column) noexcept {
                return MaterialPlatformCell{
                    .text = MaterialPlatformQualityLabel(column.quality),
                    .toolTip = MaterialPlatformQualityLabel(column.quality),
                    .color = ui::ColorRef::FromTheme(MaterialPlatformQualityColor(column.quality)),
                    .isBold = true};
            },
            out);
    }

    bool isReady = false;
    for (const MaterialPlatformColumn& column : view.columns) {
        isReady = isReady || !column.IsBroken();
    }

    if (!added || !isReady) {
        return added;
    }

    added = out.rows.TryPushBack(MaterialPlatformRow(allocator));
    if (added) {
        added = AddShaderRows(view, out);
    }

    for (const PlatformResourceRow& row : PlatformResourceRows) {
        if (added) {
            added = AddPlatformRow(view,
                                   MakePlatformRow(allocator, MakeNameCell(row.name, row.toolTip)),
                                   false, row.make, out);
        }
    }

    return added;
}

Result<void> WriteMaterialPlatformStatsText(const MaterialPlatformStatsView& view,
                                            String& out) noexcept {
    StringBuilder<> text(out.GetAllocator());
    // 대상이 하나면 이름을 적지 않는다(UE와 같다).
    bool hasInstances = false;
    for (const MaterialPlatformColumn& column : view.columns) {
        hasInstances = hasInstances || column.subject != 0;
    }

    for (const MaterialPlatformColumn& column : view.columns) {
        bool isNamed = false;
        for (usize shader = 0; shader < view.shaders.Size(); ++shader) {
            const shader::MaterialShaderSlotResult* slot = FindPlatformSlot(column, shader);
            if (slot == nullptr || slot->status != shader::MaterialShaderSlotStatus::Counted) {
                continue;
            }

            Result<void> written = Result<void>::Success();
            if (!isNamed) {
                written = text.TryAppend(text.View().IsEmpty() ? "" : "\n\n");
                if (written) {
                    written = text.TryAppend(PlatformCopyColumnLine);
                }

                if (written && hasInstances) {
                    written = text.TryAppendFormat("{}: ", column.materialName.View());
                }

                if (written) {
                    written = AppendPlatformText(MaterialPlatformLabel(*column.platform), text);
                }

                if (written) {
                    written = text.TryAppend(", ");
                }

                if (written) {
                    written =
                        AppendPlatformText(MaterialPlatformQualityLabel(column.quality), text);
                }
            }

            if (written) {
                written = text.TryAppend("\n");
            }

            isNamed = true;
            if (written) {
                written = AppendShaderText(view.shaders[shader], slot->statistics, text);
            }

            if (!written) {
                return written;
            }
        }
    }

    return out.TryAssign(text.View());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
