#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <Platform/File.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainSampleFile.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/World/TerrainHeightExport.h>
#include <TerrainTools/World/TerrainImportTransform.generated.h>
#include <TerrainTools/World/TerrainImportTransform.h>
#include <TerrainTools/World/TerrainRegionOps.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/NoticeKind.h>

#include "../Private/Import/TerrainRegionExport.h"
#include "../Private/Tools/TerrainImportGizmo.h"
#include "TerrainImportTestFolder.h"
#include "TerrainPanelTestSupport.h"

// Import/Export 도구를 켠 지형 편집 모드의 장면이다(Docs/Design/Terrain 8.9.8절 TN7g3). 도구와
// 패널의 시험이 함께 쓴다.
namespace rocks::test::terrain_editor::transfer_support {

using namespace panel_support;
using import_support::ImportTestFolder;

// 시험 지형의 정점(0–21 × 0–14)이다.
inline constexpr TerrainFileSize TransferTestExtent{.width = 22, .height = 15};
inline constexpr TerrainFileSize TransferTestSmall{.width = 8, .height = 8};
// region 격자 1인 시험 지형의 타일 수다. component마다 파일 하나다.
inline constexpr usize TransferTestTiles = 6;
// TerrainToolSettings::importTransform과 exportEditLayer의 id다(TerrainEditor.rocksids.json).
inline constexpr Guid TransferTestTransformField{0x008d6efc30884e80ull, 0x801bcc1cc11c1c7full};
inline constexpr Guid TransferTestLayerField{0x6e50ce1e17ed4ab8ull, 0x86e1626e29b07c96ull};
// flipYAxis와 exportSingleFile의 id다.
inline constexpr Guid TransferTestFlipField{0xac2fe273d2e64079ull, 0x8f1656faf5baaeaeull};
inline constexpr Guid TransferTestSingleField{0x1c30c36fa593486dull, 0x8f7c1e704b7d1967ull};

// Base는 패널을 만들 수 있는 지형 모드의 장면이다.
template <typename Base>
struct TransferSceneOf : Base {
    using Base::Base;
    using Base::FinishImport;
    using Base::host;
    using Base::Mode;
    using Base::modes;
    using Base::Settle;
    using Base::Start;
    using Base::tools;
    using Base::view;
    using Base::WithSettings;

    bool StartTransfer(AssetEnv& env) noexcept {
        return folder.created && Start(env) && Settle() &&
               Mode()->SetTool(TerrainToolKind::ImportExport) && Settle();
    }

    TransactionHistory& Level() noexcept {
        return tools.setup.History();
    }

    TransactionHistory& Settings() noexcept {
        return Mode()->Settings().History();
    }

    // 도구의 gizmo다. 내보내기면 null이다. 다른 도구에서는 부르지 않는다.
    TerrainImportGizmo* Gizmo() noexcept {
        return static_cast<TerrainImportGizmo*>(Mode()->GizmoTarget());
    }

    IntVec2 Position() noexcept {
        IntVec2 position;
        WithSettings([&](const TerrainToolSettings& settings) noexcept {
            position = settings.importPosition;
        });
        return position;
    }

    bool SetPosition(IntVec2 position) noexcept {
        return Mode()->Settings().SetImportPosition(position, "Test").IsOk();
    }

    // 패널의 칸과 같은 명령으로 바꾼다.
    bool SetTransform(TerrainImportTransform transform) noexcept {
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<TerrainImportTransform>::Id();
        value.signedInteger = static_cast<int64>(transform);
        return SetField(TransferTestTransformField, value);
    }

    bool SetExportsLayer(bool exportsLayer) noexcept {
        return SetFlag(TransferTestLayerField, exportsLayer);
    }

    bool SetFlag(const Guid& field, bool isOn) noexcept {
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::Bool;
        value.boolean = isOn;
        return SetField(field, value);
    }

    // 대상 지형을 region 격자로 나눈다. 0이면 region을 없앤다.
    bool Divide(int32 gridSize) noexcept {
        {
            auto scope = Level().BeginUnrecorded();
            TerrainDiscardChangeSink sink;
            if (!scope || !ChangeTerrainGridSize(tools.setup.GetWorld(), Mode()->TerrainGuid(),
                                                 gridSize, sink)) {
                return false;
            }
        }

        // 앞에서 바꾼 설정이 시작한 파일 읽기까지 기다린다.
        modes.RequestUpdate();
        FinishImport();
        return true;
    }

    bool HasFile(StringView name) noexcept {
        const StringView path = folder.Path(name);
        platform::FileInfo info;
        return static_cast<bool>(
            ImportTestFolder::Files().Stat(path.Data(), path.ByteCount(), info));
    }

    bool SetField(const Guid& field, const FieldValue& value) noexcept {
        TerrainToolDocument& settings = Mode()->Settings();
        const ObjectHandle target = settings.Settings();
        editor::CommandHeader header;
        header.requestId = ++requests;
        header.document = settings.Document().Id();
        const PathStep step{field};
        return settings.Commands()
            .SetProperty(header, Span<const ObjectHandle>(&target, 1),
                         PropertyPath{Span<const PathStep>(&step, 1)}, value)
            .IsSuccess();
    }

    bool Key(const editor::EditorViewportKey& key) noexcept {
        EditorModeCall call(modes);
        return call.Mode()->OnKey(*view, key);
    }

    // 정점마다 다른 값이다.
    static uint16 PatternHeight(IntVec2 at) noexcept {
        return static_cast<uint16>(20000 + at.x * 37 + at.y * 101);
    }

    static TerrainHeightImage Pattern(const TerrainFileSize& size) noexcept {
        TerrainHeightImage image;
        image.size = size;
        CHECK(image.values.TryReserve(size.Count()));
        for (int32 y = 0; y < size.height; ++y) {
            for (int32 x = 0; x < size.width; ++x) {
                CHECK(image.values.TryPushBack(PatternHeight(IntVec2(x, y))));
            }
        }

        return image;
    }

    static TerrainHeightImage Flat(const TerrainFileSize& size, uint16 height) noexcept {
        TerrainHeightImage image = Pattern(size);
        for (uint16& value : image.values) {
            value = height;
        }

        return image;
    }

    bool WriteImage(StringView name, const TerrainHeightImage& image) noexcept {
        const StringView path = folder.Path(name);
        return TerrainHeightFile::Write(ImportTestFolder::Files(), path,
                                        tools.setup.service.FileFormats().FindHeight(path), image)
                   .outcome == TerrainFileOutcome::Success;
    }

    bool ReadImage(StringView name, TerrainHeightImage& image, bool flipY = false) noexcept {
        const StringView path = folder.Path(name);
        TerrainHeightFile file;
        if (file.Open(ImportTestFolder::Files(), path,
                      tools.setup.service.FileFormats().FindHeight(path), flipY)
                .IsError()) {
            return false;
        }

        image.size = file.Sizes()[0];
        return !file.Read(ImportTestFolder::Files(), 0, image.values).IsError();
    }

    // 파일을 골라 다 읽는다.
    bool Choose(StringView name) noexcept {
        Mode()->ChooseImportFile(folder.Path(name), false);
        FinishImport();
        const TerrainHeightReading* reading = Mode()->ImportReading();
        return reading != nullptr && !reading->report.IsError();
    }

    // 단추를 누르고, 다시 읽을 파일이 있으면 끝까지 기다린다.
    void Import() noexcept {
        Mode()->ImportFiles(*host);
        FinishImport();
    }

    // 복사본을 시험 폴더의 names로 내보내기 시작한다: 높이, 칠 layer의 차례다. 내보낼 것이 없으면
    // 아무 일도 없다.
    template <typename... Names>
    void StartRegionExport(const Names&... names) noexcept {
        const StringView given[] = {names...};
        TerrainRegionExport wanted;
        CHECK(Mode()->CollectRegionExport(wanted));
        CHECK(wanted.items.IsEmpty() || wanted.items.Size() == sizeof...(names));
        for (usize index = 0; index < wanted.items.Size() && index < sizeof...(names); ++index) {
            CHECK(wanted.items[index].path.TryAssign(folder.Path(given[index])));
        }

        Mode()->ExportRegionFiles(wanted);
    }

    bool ShowsRegion(ui::NoticeKind kind, const Text& expected) noexcept {
        const Optional<TerrainEditNotice> notice = Mode()->RegionFileNotice();
        return notice && notice->kind == kind && IsSameText(notice->message, expected);
    }

    // 지금 고른 edit layer의 높이다.
    TerrainHeightImage Layer() noexcept {
        TerrainHeightImage image;
        CHECK(ReadTerrainLayerHeights(tools.setup.GetWorld(), Mode()->TerrainGuid(),
                                      tools.target->EditLayer(), image));
        CHECK(image.size == TransferTestExtent);
        return image;
    }

    TerrainHeightImage Merged() noexcept {
        TerrainHeightImage image;
        CHECK(ReadTerrainMergedHeights(tools.setup.GetWorld(), Mode()->TerrainGuid(), image));
        return image;
    }

    static bool IsSame(const TerrainHeightImage& left, const TerrainHeightImage& right) noexcept {
        if (!(left.size == right.size) || left.values.Size() != right.values.Size()) {
            return false;
        }

        for (usize index = 0; index < left.values.Size(); ++index) {
            if (left.values[index] != right.values[index]) {
                return false;
            }
        }

        return true;
    }

    bool ShowsNotice(ui::NoticeKind kind, const Text& expected) noexcept {
        const Optional<TerrainEditNotice> notice = Mode()->TransferNotice();
        return notice && notice->kind == kind && IsSameText(notice->message, expected);
    }

    static bool IsSameText(const Text& left, const Text& right) noexcept {
        SourceTextContextProvider source;
        auto shown = ResolveText(right, source.Acquire());
        return shown && PanelShowsAs(left, shown.Value().value.View());
    }

    ImportTestFolder folder;
    uint64 requests = 1000;
};

using TransferScene = TransferSceneOf<PanelScene>;

} // namespace rocks::test::terrain_editor::transfer_support

#endif // ROCKS_WITH_EDITOR_DATA
