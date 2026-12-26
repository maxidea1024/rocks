#include "VdbSources.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <TextureTools/SparseVolumeTextureImporter.h>

// VDB 임포터의 임포트 창 내용이다(Docs/Design/Renderer 48.11절 8 — UE SOpenVDBImportWindow·
// USparseVolumeTextureFactory 대응).
namespace rocks {

namespace {

using vdb_import::ComponentSlots;
using vdb_import::NoSource;
using vdb_import::SlotOptionNames;

constexpr LogCategory LogSparseVolumePreview{"SparseVolumeImport"};
// 화면에 보이는 이름의 byte 상한이다(파일의 이름은 길이에 제한이 없다).
constexpr usize MaxShownBytes = 512;
constexpr usize LabelBuilderBytes = 128;
// 소스 후보 목록에서 `<None>` 뒤의 첫 소스 번호다.
constexpr usize FirstSourceChoice = 1;

constexpr TextLiteral ImportWindowTitle = Loc("SparseVolumeImport.Title", "OpenVDB Import Options");
constexpr TextLiteral ImportStaticHeading =
    Loc("SparseVolumeImport.Static", "Import static OpenVDB");
constexpr TextLiteral ImportSequenceHeading =
    Loc("SparseVolumeImport.Animation", "Import OpenVDB animation");
constexpr TextLiteral NoSourceLabel = Loc("SparseVolumeImport.None", "<None>");
constexpr TextLiteral GridTableTitle = Loc("SparseVolumeImport.GridInfo", "Source File Grid Info");
constexpr TextLiteral GridIndexColumn = Loc("SparseVolumeImport.GridIndex", "Index");
constexpr TextLiteral GridNameColumn = Loc("SparseVolumeImport.GridName", "Name");
constexpr TextLiteral GridTypeColumn = Loc("SparseVolumeImport.GridType", "Type");
constexpr TextLiteral GridSizeColumn = Loc("SparseVolumeImport.GridSize", "Dimensions");
constexpr TextLiteral AttributeTitles[graphics::SparseVolumeAttributeCount] = {
    Loc("SparseVolumeImport.AttributesA", "Attributes A"),
    Loc("SparseVolumeImport.AttributesB", "Attributes B")};
constexpr TextLiteral ComponentLabels[ComponentSlots] = {Invariant("R"), Invariant("G"),
                                                         Invariant("B"), Invariant("A")};
constexpr TextLiteral UnknownCell = Invariant("-");

// 형식 후보다(UE 창과 같은 순서와 이름).
struct FormatChoice {
    SparseVolumeImportFormat format;
    StringView value;
    TextLiteral label;
};

constexpr FormatChoice FormatChoices[] = {
    {SparseVolumeImportFormat::Float32, "Float32",
     Loc("SparseVolumeImport.Float32", "32bit float")},
    {SparseVolumeImportFormat::Float16, "Float16",
     Loc("SparseVolumeImport.Float16", "16bit float")},
    {SparseVolumeImportFormat::Unorm8, "Unorm8", Loc("SparseVolumeImport.Unorm8", "8bit unorm")}};
constexpr StringView FormatPaths[graphics::SparseVolumeAttributeCount] = {"attributesA.format",
                                                                          "attributesB.format"};

// 파일에서 온 글을 보일 수 있는 길이로 자른 것이다. 잘못된 UTF-8이면 fallback이다.
Text ShownText(StringView value, const Text& fallback) noexcept {
    if (value.IsEmpty() || !value.IsValidUtf8()) {
        return fallback.Clone();
    }

    usize bytes = value.ByteCount();
    if (bytes > MaxShownBytes) {
        // 글자 중간에서 자르지 않는다(이어지는 byte는 10xxxxxx다).
        for (bytes = MaxShownBytes;
             bytes != 0 && (static_cast<uint8>(value.Data()[bytes]) & 0xC0u) == 0x80u; --bytes) {
        }
    }

    return Text::FromValue(value.SliceBytes(0, bytes));
}

Result<void> AddChoice(AssetImportChoiceList& list, StringView value, Text label) noexcept {
    AssetImportChoice choice(list.choices.GetAllocator());
    if (auto assigned = choice.value.TryAssign(value); !assigned) {
        return assigned;
    }

    choice.label = Move(label);
    return list.choices.TryPushBack(Move(choice));
}

// 형식 후보 목록(0번)과 소스 후보 목록(1번)이다.
Result<void> AddChoiceLists(Span<const vdb_import::Source> sources,
                            AssetImportOptionPreview& out) noexcept {
    Allocator& allocator = out.rows.GetAllocator();
    AssetImportChoiceList formats(allocator);
    for (const FormatChoice& choice : FormatChoices) {
        if (auto added = AddChoice(formats, choice.value, choice.label); !added) {
            return added;
        }
    }

    AssetImportChoiceList names(allocator);
    if (auto added = AddChoice(names, {}, NoSourceLabel); !added) {
        return added;
    }

    for (const vdb_import::Source& source : sources) {
        StringBuilder<LabelBuilderBytes> label(allocator);
        if (auto built = label.TryAppendFormat("{}. {}", source.grid, source.name.View()); !built) {
            return built;
        }

        if (auto added = AddChoice(names, source.name.View(), ShownText(label.View(), {}));
            !added) {
            return added;
        }
    }

    if (auto added = out.choiceLists.TryPushBack(Move(formats)); !added) {
        return added;
    }

    return out.choiceLists.TryPushBack(Move(names));
}

Result<void> AddAttribute(usize attribute, const vdb_import::Assignment& assignment,
                          AssetImportOptionPreview& out) noexcept {
    AssetImportOptionGroup group;
    group.title = AttributeTitles[attribute];
    group.firstRow = out.rows.Size();
    group.rowCount = 1 + ComponentSlots;
    usize format = 0;
    while (FormatChoices[format].format != assignment.importFormats[attribute]) {
        ++format;
    }

    if (auto added = out.AddRow(FormatPaths[attribute], {}, 0, format, false); !added) {
        return added;
    }

    for (usize component = 0; component < ComponentSlots; ++component) {
        const usize slot = attribute * ComponentSlots + component;
        const usize source = assignment.slots[slot];
        if (auto added = out.AddRow(SlotOptionNames[slot], ComponentLabels[component], 1,
                                    source == NoSource ? 0 : FirstSourceChoice + source, true);
            !added) {
            return added;
        }
    }

    return out.groups.TryPushBack(Move(group));
}

// 파일의 grid를 모두 적는다. 읽을 수 없는 grid도 보인다(왜 후보에 없는지 형식으로 안다).
Result<void> AddGridTable(const VdbFile& file, AssetImportSourceTable& table) noexcept {
    Allocator& allocator = table.cells.GetAllocator();
    table.title = GridTableTitle;
    for (const TextLiteral& column :
         {GridIndexColumn, GridNameColumn, GridTypeColumn, GridSizeColumn}) {
        if (auto added = table.columns.TryPushBack(Text(column)); !added) {
            return added;
        }
    }

    const Span<const VdbGridInfo> grids = file.Grids();
    if (auto reserved = table.cells.TryReserve(grids.Size() * table.columns.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < grids.Size(); ++index) {
        const VdbGridInfo& grid = grids[index];
        StringBuilder<LabelBuilderBytes> number(allocator);
        StringBuilder<LabelBuilderBytes> size(allocator);
        if (auto built = number.TryAppendFormat("{}.", index); !built) {
            return built;
        }

        if (grid.supported) {
            auto bounds = file.ReadBounds(index);
            if (!bounds && bounds.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(bounds.Error());
            }

            if (bounds) {
                const auto extent = [](int32 minimum, int32 maximum) noexcept {
                    return maximum > minimum ? int64{maximum} - minimum : int64{0};
                };
                const VdbBounds& box = bounds.Value();
                if (auto built = size.TryAppendFormat(
                        "{} x {} x {}", extent(box.minimum.x, box.maximum.x),
                        extent(box.minimum.y, box.maximum.y), extent(box.minimum.z, box.maximum.z));
                    !built) {
                    return built;
                }
            }
        }

        const Text unknown = UnknownCell;
        (void)table.cells.TryPushBack(Text::FromValue(number.View()));
        (void)table.cells.TryPushBack(ShownText(grid.name, unknown));
        (void)table.cells.TryPushBack(ShownText(grid.typeName, unknown));
        (void)table.cells.TryPushBack(ShownText(size.View(), unknown));
    }

    return Result<void>::Success();
}

} // namespace

Text SparseVolumeTextureImporter::OptionsHeading() const noexcept {
    return kind_ == SparseVolumeImportKind::Sequence ? ImportSequenceHeading : ImportStaticHeading;
}

Result<void> SparseVolumeTextureImporter::PreviewOptions(const AssetImportSource& source,
                                                         AssetImportOptionPreview& out) noexcept {
    Allocator& allocator = out.rows.GetAllocator();
    auto opened = VdbFile::Open(allocator, source.bytes);
    if (!opened) {
        if (opened.Error() != ErrorCode::OutOfMemory) {
            Log::Error(LogSparseVolumePreview,
                       "The grids of '{Path}' could not be listed ({Error})", source.path,
                       ErrorCodeName(opened.Error()));
        }

        return Result<void>::Failure(opened.Error());
    }

    const VdbFile& file = opened.Value();
    if (file.Grids().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<vdb_import::Source> sources(allocator);
    if (auto listed = vdb_import::ListSources(file, sources); !listed) {
        return listed;
    }

    if (sources.IsEmpty()) {
        Log::Error(LogSparseVolumePreview,
                   "'{Path}' has no grid of half, float or double values with a linear transform",
                   source.path);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    usize missing = NoSource;
    auto assignment = vdb_import::AssignSources(sources.View(), nullptr, missing);
    if (!assignment) {
        return Result<void>::Failure(assignment.Error());
    }

    out.title = ImportWindowTitle;
    if (auto added = AddChoiceLists(sources.View(), out); !added) {
        return added;
    }

    for (usize attribute = 0; attribute < usize(graphics::SparseVolumeAttributeCount);
         ++attribute) {
        if (auto added = AddAttribute(attribute, assignment.Value(), out); !added) {
            return added;
        }
    }

    return AddGridTable(file, out.table);
}

} // namespace rocks
