#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"
#include "../Mode/TerrainEditNotice.h"
#include "../Tools/TerrainToolKind.h"
#include "../Tools/TerrainToolMode.h"
#include "../Tools/TerrainToolTable.h"
#include "TerrainRegionExportSteps.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Brush/TerrainBrushKind.h>
#include <TerrainTools/World/TerrainPaintValues.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <UiFramework/Controls/NoticeKind.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinCommitReason.h>

namespace rocks {

namespace editor {

class TransactionScope;

} // namespace editor

namespace ui {

class Button;
class EditableTextBox;
class TextComboBox;
struct SegmentOption;

} // namespace ui

class TerrainEditLayerSection;
class TerrainHeightDropperButton;
class TerrainLayerFileRows;
class TerrainNewLayerRows;
class TerrainScriptBrushSection;
class TerrainLayerSection;
struct TerrainSplineOptions;

// 지형 패널의 설정 줄이다(Docs/Design/Terrain 7.9.6절과 8.9.3절 — UE FLandscapeEditorDetails와
// FLandscapeEditorDetailCustomization_NewLandscape). TerrainToolSettings의 Inspector 배치로 걸려서
// 도구마다 보일 줄을 짓는다. 값은 도구 문서의 함수로 바꾸고, 문서나 모드가 바뀌면 보이는 칸을
// 맞춘다.
//
// 사용 예:
//   auto layout = SharedPtr<TerrainPanelLayout>::TryMake(allocator, allocator);
//   if (auto attached = layout.Value()->Attach(mode); !attached) { ... }
//   layouts[0] = {.type = TypeIdOf<TerrainToolSettings>(),
//                 .customize = CreateRaw(layout.Value().Get(), &TerrainPanelLayout::Customize)};
//   ...
//   layout->Refresh();   // 모드나 문서가 바뀐 뒤
//   layout->Detach();    // 모드가 끝나기 전
//
// 수명: Inspector 보기보다 오래 산다. 칸의 동작은 이 객체를 약하게 잡으므로 칸이 남아도 된다. UI
// 스레드 전용이다.
class TerrainPanelLayout final : public EnableSharedFromThis<TerrainPanelLayout> {
public:
    using ElementResult = Result<SharedPtr<ui::Element>>;

    explicit TerrainPanelLayout(Allocator& allocator) noexcept;
    ~TerrainPanelLayout();

    TerrainPanelLayout(const TerrainPanelLayout&) = delete;
    TerrainPanelLayout& operator=(const TerrainPanelLayout&) = delete;

    // mode는 Detach까지 켜져 있다. 오류: 할당 실패.
    Result<void> Attach(TerrainEditMode& mode) noexcept;
    // 하던 끌기를 확정하고 모드를 놓는다. 그 뒤 칸을 눌러도 아무 일도 없다.
    void Detach() noexcept;

    // 파일 고르기 단추("...")가 부를 함수다.
    void SetOnBrowse(Delegate<void()>&& browse) noexcept {
        browse_ = Move(browse);
    }

    // 내보낼 파일을 고르는 단추("...")가 부를 함수다.
    void SetOnBrowseExport(Delegate<void()>&& browse) noexcept {
        browseExport_ = Move(browse);
    }

    // 영역 상자로 읽어들일 파일을 고르는 단추("...")가 부를 함수다.
    void SetOnBrowseRegion(Delegate<void()>&& browse) noexcept {
        browseRegion_ = Move(browse);
    }

    // 복사한 영역의 item을 내보낼 파일을 물을 함수다. folder에서 저장 창을 열고 고른 파일로
    // ExportRegion을 부른다. 취소하면 부르지 않는다.
    void SetOnSaveRegion(
        Delegate<void(StringView folder, const TerrainRegionExport::Item& item)>&& save) noexcept {
        saveRegion_ = Move(save);
    }

    // SetOnSaveRegion의 창이 아직 답하지 않았는지 알려 줄 함수다. 그동안 Export를 다시 눌러도
    // 처음부터 묻지 않는다. 남은 창의 답이 다른 것의 파일이 되지 않게 한다.
    void SetIsSavingRegion(Delegate<bool()>&& isSaving) noexcept {
        isSavingRegion_ = Move(isSaving);
    }

    // 파일 창이 고른 path를 가져올 파일로 정한다. 모드를 놓았으면 아무 일도 없다.
    void ChooseFile(StringView path) noexcept {
        if (mode_ != nullptr) {
            ApplyFile(path, true);
        }
    }

    // 파일 창이 고른 path를 영역 상자로 읽어들일 파일로 정한다. 모드를 놓았으면 아무 일도 없다.
    void ChooseRegionFile(StringView path) noexcept {
        if (mode_ != nullptr) {
            mode_->ChooseRegionFile(path);
        }
    }

    // 저장 창이 고른 path를 지금 묻던 것의 파일로 정하고 다음 것을 묻는다. 모두 정했으면 쓴다.
    // 모드를 놓았으면 아무 일도 없다.
    void ExportRegion(StringView path) noexcept;

    // 칠 layer의 파일을 고르는 단추("...")가 부를 함수다. 인자는 칠 layer의 이름이다. Attach한 뒤에
    // 부른다.
    void SetOnBrowseLayer(Delegate<void(StringView)>&& browse) noexcept {
        browseLayer_ = Move(browse);
    }
    // 창이 고른 path를 그 칠 layer의 파일로 정한다. 모드를 놓았으면 아무 일도 없다.
    void ChooseLayerFile(StringView path) noexcept;

    // 저장 창이 고른 path를 내보낼 파일로 정한다. 모드를 놓았으면 아무 일도 없다.
    void ChooseExport(StringView path) noexcept {
        if (mode_ != nullptr) {
            mode_->ChooseExportFile(path);
        }
    }

    // Inspector 배치 함수다. 오류: 작성기의 것. 모드를 놓았으면 줄이 없다.
    Result<void> Customize(editor::InspectorLayoutBuilder& layout) noexcept;

    // 보일 줄이 바뀌었으면 다시 짓기를 부탁하고, 아니면 살아 있는 칸을 지금 값에 맞춘다.
    void Refresh() noexcept;

private:
    // 보이는 줄을 정하는 값이다.
    struct Shape {
        TerrainToolKind tool = TerrainToolKind::Select;
        bool isImporting = false;
        // Import/Export 도구가 내보내는 중이다.
        bool isExporting = false;
        bool isTiled = false;
        // 내보내는 지형에 region이 있다. 파일 하나로 쓸지의 줄이 보인다.
        bool hasRegions = false;
        // region마다 파일을 나눈다. 세로 뒤집기가 보인다.
        bool splitsExport = false;
        // 선택 영역의 줄이 보인다.
        bool showsMask = false;
        // Visibility 도구인데 구멍을 보일 수 없는 component가 있다. 주의 상자가 보인다.
        bool hasHoleless = false;
        TerrainBrushKind brush = TerrainBrushKind::Circle;
        // 칠 제한이 Limit Layer Count인데 지형에 상한이 없다. 안내 상자가 보인다.
        bool lacksLayerLimit = false;
        // Pattern 붓의 그림이 World 자리에 있다.
        bool isWorldPattern = false;
        // Edit Layers 묶음이 보인다.
        bool showsEditLayers = false;
        // New 도구이고 레벨이 월드 스트리밍을 켰다. region 격자의 줄이 보인다.
        bool hasRegionGrid = false;
        // Splines 도구인데 지형에 spline layer가 없다. 만드는 단추가 보인다.
        bool lacksSplineLayer = false;
        // Script Brush 도구인데 brush를 놓을 수 없다. 클래스 칸이 꺼진다. 고른 클래스가 있으면 비울
        // 수 있게 켜 둔다(레벨을 고칠 수 없을 때는 끈다).
        bool blocksScriptBrush = false;

        friend bool operator==(const Shape&, const Shape&) noexcept = default;
    };

    // 화면에 남아 있는 칸 하나다. sync는 element가 살아 있을 때만 불린다.
    struct Cell {
        WeakPtr<ui::Element> element;
        Delegate<void(const TerrainToolSettings&)> sync;
    };

    // 한 줄의 재료다.
    struct Row {
        StringView tag;
        Text name;
        Text toolTip;
        // 값 칸을 만든다. isWhole이면 이름 없이 줄 전체다.
        ElementResult (TerrainPanelLayout::*make)(Allocator&) noexcept = nullptr;
        bool isWhole = false;
        // 이름 칸을 만든다. null이면 name의 글이다.
        ElementResult (TerrainPanelLayout::*makeName)(Allocator&) noexcept = nullptr;
        // 기본값으로 되돌린다. null이면 화살표가 없다.
        void (TerrainPanelLayout::*reset)() noexcept = nullptr;
        bool (*isDefault)(const TerrainToolSettings&) noexcept = nullptr;
    };

    // 정해진 값 가운데 하나를 고르는 크기 설정이다.
    struct SizingChoice {
        Span<const int32> values;
        // 값의 화면 글이다.
        Text (*label)(int32) noexcept;
        // 지금 값이 있는 필드다.
        int32 TerrainToolSettings::* field;
        // 고른 값으로 바꾼다.
        void (TerrainPanelLayout::*apply)(int32) noexcept;
    };

    // 파일의 경로를 치거나 창에서 고르는 칸이다.
    struct PathCell {
        String TerrainToolSettings::* field;
        // 칸에 마지막으로 넣은 경로다. 고치는 중인 글을 덮지 않는다.
        String TerrainPanelLayout::* shown;
        TextLiteral browseTip;
        void (TerrainPanelLayout::*browse)() noexcept;
        // 꺼지면 칸도 꺼지는 설정이다. null이면 늘 켜져 있다.
        bool TerrainToolSettings::* enabledBy = nullptr;
        void (TerrainEditMode::*choose)(StringView) noexcept;
    };

    // 수 칸 둘이 바꾸는 것이다.
    enum class Pair : uint8 {
        Count,
        Resolution
    };

    Shape CurrentShape() const noexcept;
    Optional<TerrainEditNotice> CurrentNotice() const noexcept;
    // 설정을 읽는다. 읽지 못하면 Error 로그를 남기고 call을 부르지 않는다.
    template <typename Call>
    void Read(const Call& call) const noexcept {
        auto borrow = mode_->Settings().Read();
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        if (!settings) {
            LogReadFailure(settings.Error());
            return;
        }

        const TerrainToolSettings& values = *settings.Value();
        call(values);
    }

    static void LogReadFailure(ErrorCode error) noexcept;
    // 칸에 값을 넣지 못했으면 Warning 로그를 남긴다.
    static void LogSync(const Result<void>& shown) noexcept;
    TerrainSizing Sizing() const noexcept;

    // 칸을 만드는 함수다. 모드를 놓은 뒤에 불리면 NotReady다.
    editor::InspectorRowFactory
        MakeFactory(ElementResult (TerrainPanelLayout::*make)(Allocator&) noexcept) noexcept;
    Result<void> HideFields(editor::InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddRow(editor::InspectorLayoutBuilder& layout, StringView category,
                        Row&& row) noexcept;
    editor::InspectorCustomRow MakeRow(Row&& row) noexcept;
    // 설정 필드 하나의 보통 줄이다(값 편집기, 되돌리기, 복사가 그대로 붙는다).
    static Result<void> AddField(editor::InspectorLayoutBuilder& layout, StringView category,
                                 StringView field) noexcept;
    Result<void> AddNewRows(editor::InspectorLayoutBuilder& layout) noexcept;
    // 가져올 파일의 칸과, 그 파일의 크기 후보와 타일의 차례다. New와 Import가 함께 쓴다.
    // 새 지형의 머티리얼과 칠 layer 줄이다(8.10.6절).
    Result<void> AddNewLayerRows(editor::InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddFileRow(editor::InspectorLayoutBuilder& layout, StringView category) noexcept;
    Result<void> AddFileSizeRows(editor::InspectorLayoutBuilder& layout,
                                 StringView category) noexcept;
    Result<void> AddSizeRows(editor::InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddBrushRows(editor::InspectorLayoutBuilder& layout) noexcept;
    // Resize의 줄이다. 값 칸은 "Original"과 "New" 두 칸으로 나뉜다.
    Result<void> AddResizeRows(editor::InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddSplineRows(editor::InspectorLayoutBuilder& layout) noexcept;
    // Import/Export의 줄이다.
    Result<void> AddTransferRows(editor::InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddImportFields(editor::InspectorLayoutBuilder& layout,
                                 StringView category) noexcept;
    Result<void> AddExportFields(editor::InspectorLayoutBuilder& layout,
                                 StringView category) noexcept;
    // Sculpt 탭의 도구들이다. 경사로와 Mirror에는 붓과 영역의 줄이 없다.
    Result<void> AddSculptRows(editor::InspectorLayoutBuilder& layout) noexcept;
    // Target Layers 묶음이다.
    Result<void> AddLayerRows(editor::InspectorLayoutBuilder& layout, StringView category) noexcept;
    // Edit Layers 묶음이다. 보일 때가 아니면 아무 일도 없다. 묶음의 자리는 부른 차례다.
    // 고른 edit layer의 스크립트 brush 목록도 함께 더한다(18.10.2절).
    Result<void> AddEditLayerRows(editor::InspectorLayoutBuilder& layout) noexcept;
    // Script Brush 도구의 클래스 칸이다(18.10.1절).
    Result<void> AddScriptBrushRows(editor::InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddRampRows(editor::InspectorLayoutBuilder& layout, StringView category) noexcept;
    Result<void> AddMirrorRows(editor::InspectorLayoutBuilder& layout,
                               StringView category) noexcept;
    // Copy/Paste의 단추 줄이다. 설정 줄은 다른 도구처럼 테이블에 있다.
    Result<void> AddRegionButtons(editor::InspectorLayoutBuilder& layout,
                                  StringView category) noexcept;
    // 상자의 높이 파일 묶음이다.
    Result<void> AddRegionFiles(editor::InspectorLayoutBuilder& layout,
                                StringView category) noexcept;

    // 만든 칸을 기억하고 지금 값을 넣는다.
    ElementResult Keep(const SharedPtr<ui::Element>& element,
                       Delegate<void(const TerrainToolSettings&)>&& sync) noexcept;
    void SyncCells() noexcept;

    // 모드의 두 상태를 고르는 칸이다. options의 값은 0과 1이고 isOn과 choose가 그 값을 읽고 쓴다.
    ElementResult MakeModeSwitch(Allocator& allocator, Span<const ui::SegmentOption> options,
                                 bool (TerrainEditMode::*isOn)() const noexcept,
                                 void (TerrainEditMode::*choose)(bool) noexcept) noexcept;
    ElementResult MakeSourceSwitch(Allocator& allocator) noexcept;
    ElementResult MakeFileCell(Allocator& allocator) noexcept;
    ElementResult MakeFileSizeCell(Allocator& allocator) noexcept;
    ElementResult MakeScaleCell(Allocator& allocator) noexcept;
    ElementResult MakeSectionSizeCell(Allocator& allocator) noexcept;
    ElementResult MakeSectionCountCell(Allocator& allocator) noexcept;
    ElementResult MakeCountCell(Allocator& allocator) noexcept;
    ElementResult MakeResolutionCell(Allocator& allocator) noexcept;
    ElementResult MakeTotalCell(Allocator& allocator) noexcept;
    ElementResult MakeNewButtons(Allocator& allocator) noexcept;
    // 단추 아래의 알림이다. 알릴 것이 없으면 접힌다. 줄을 다시 짓지 않아야 끄는 칸이 살아남는다.
    ElementResult MakeNotice(Allocator& allocator) noexcept;
    ElementResult MakeSelectedCountCell(Allocator& allocator) noexcept;
    ElementResult MakeClearSelection(Allocator& allocator) noexcept;
    // 줄 너비만큼 늘어나는 단추 하나다. isEnabled는 부를 때마다 지금 켜졌는지를 준다.
    ElementResult MakeWideButton(Allocator& allocator, const Text& text, const Text& toolTip,
                                 void (TerrainPanelLayout::*press)() noexcept,
                                 bool (*isEnabled)(const TerrainEditMode&) noexcept) noexcept;
    ElementResult MakeClearRegion(Allocator& allocator) noexcept;
    ElementResult MakeNoticeBox(Allocator& allocator, ui::NoticeKind kind, Text&& message) noexcept;
    ElementResult MakeHoleNotice(Allocator& allocator) noexcept;
    ElementResult MakeNoLimitNotice(Allocator& allocator) noexcept;
    // 칠할 때의 Flatten 방식 셋이다. 높이만의 방식이 골라져 있으면 Both로 보인다.
    ElementResult MakePaintFlattenCell(Allocator& allocator) noexcept;
    ElementResult MakeBrushKindCell(Allocator& allocator) noexcept;
    ElementResult MakeBrushShapeCell(Allocator& allocator) noexcept;
    ElementResult MakeBrushRadiusCell(Allocator& allocator) noexcept;
    ElementResult MakeFlattenHeightCell(Allocator& allocator) noexcept;
    ElementResult MakeFlattenDropper(Allocator& allocator) noexcept;
    ElementResult MakeTerraceIntervalCell(Allocator& allocator) noexcept;
    ElementResult MakeRampHint(Allocator& allocator) noexcept;
    ElementResult MakeRampButtons(Allocator& allocator) noexcept;
    ElementResult MakeMirrorButtons(Allocator& allocator) noexcept;
    ElementResult MakeRegionCopy(Allocator& allocator) noexcept;
    ElementResult MakeRegionFit(Allocator& allocator) noexcept;
    ElementResult MakeRegionFitHeights(Allocator& allocator) noexcept;
    ElementResult MakeRegionClear(Allocator& allocator) noexcept;
    ElementResult MakeRegionSnapCell(Allocator& allocator) noexcept;
    ElementResult MakeRegionFileCell(Allocator& allocator) noexcept;
    ElementResult MakeRegionFileButtons(Allocator& allocator) noexcept;
    ElementResult MakeResizeHeader(Allocator& allocator) noexcept;
    ElementResult MakeResizeSectionSizeCell(Allocator& allocator) noexcept;
    ElementResult MakeResizeSectionCountCell(Allocator& allocator) noexcept;
    ElementResult MakeResizeGridCell(Allocator& allocator) noexcept;
    ElementResult MakeResizeCountCell(Allocator& allocator) noexcept;
    ElementResult MakeResizeResolutionCell(Allocator& allocator) noexcept;
    ElementResult MakeResizeTotalCell(Allocator& allocator) noexcept;
    ElementResult MakeResizeButtons(Allocator& allocator) noexcept;
    ElementResult MakeSplineSelectAll(Allocator& allocator) noexcept;
    ElementResult MakeSplineRotate(Allocator& allocator) noexcept;
    ElementResult MakeSplineForward(Allocator& allocator) noexcept;
    // 도구 옵션 하나의 체크 상자다.
    ElementResult MakeSplineCheck(Allocator& allocator,
                                  bool TerrainSplineOptions::* option) noexcept;
    ElementResult MakeSplineLayerButton(Allocator& allocator) noexcept;
    ElementResult MakeTransferSwitch(Allocator& allocator) noexcept;
    // Import/Export 도구의 높이 줄이다: 체크 상자와 이름.
    ElementResult MakeHeightmapName(Allocator& allocator) noexcept;
    ElementResult MakeExportFileCell(Allocator& allocator) noexcept;
    ElementResult MakePathCell(Allocator& allocator, const PathCell& cell) noexcept;
    ElementResult MakeTransferButtons(Allocator& allocator) noexcept;
    // 같은 너비의 두 칸이다.
    static ElementResult MakeHalves(Allocator& allocator, ElementResult&& left,
                                    ElementResult&& right) noexcept;
    // 지금 크기와 새 크기의 글이다. text는 크기 하나의 글을 준다. 대상이 없으면 빈 글이다.
    ElementResult MakeResizeTexts(Allocator& allocator,
                                  Text (*text)(const TerrainSizing&) noexcept) noexcept;
    ElementResult MakeResizeText(Allocator& allocator, bool isNext,
                                 Text (*text)(const TerrainSizing&) noexcept) noexcept;
    Result<void> SyncFlattenHeight(const TerrainSculptValues& sculpt,
                                   ui::NumericEntryBox& box) noexcept;
    // cm를 끌거나 치는 칸이다. 큰 값은 m나 km로 보인다.
    Result<SharedPtr<ui::NumericEntryBox>> MakeLengthEntry(Allocator& allocator) noexcept;

    ElementResult MakePairCell(Allocator& allocator, Pair pair) noexcept;
    Result<SharedPtr<ui::NumericEntryBox>> MakePairEntry(Allocator& allocator, Pair pair,
                                                         int32 axis) noexcept;
    static void SyncPairEntry(Pair pair, int32 axis, const TerrainSizing& sizing,
                              ui::NumericEntryBox& box) noexcept;
    // choice는 프로그램이 끝날 때까지 산다.
    ElementResult MakeSizingCombo(Allocator& allocator, const SizingChoice& choice) noexcept;
    Result<SharedPtr<ui::Button>> MakeButton(Allocator& allocator, const Text& text,
                                             const Text& toolTip, bool isPrimary,
                                             void (TerrainPanelLayout::*press)() noexcept) noexcept;
    // 값이 글 하나인 칸이다. text는 부를 때마다 지금 글을 준다.
    ElementResult MakeTextCell(Allocator& allocator,
                               Text (*text)(const TerrainPanelLayout&,
                                            const TerrainToolSettings&) noexcept) noexcept;

    // 값이 다를 때만 넣는다. 같은 값을 넣으면 고치는 중인 글이 지워진다.
    static Result<void> ShowNumber(ui::NumericEntryBox& box, double value) noexcept;
    // 수 칸의 끌기와 확정을 apply(TerrainPanelLayout&, double)에 잇는다. 끌기 하나가 undo 하나다.
    // title은 이 객체보다 오래 산다.
    template <typename Apply>
    void HookNumber(const SharedPtr<ui::NumericEntryBox>& box, StringView title,
                    const Apply& apply) noexcept;

    // 수 칸을 끄는 동안의 undo 하나다. title은 이 객체보다 오래 산다.
    void BeginDrag(const SharedPtr<ui::Element>& cell, StringView title) noexcept;
    // 끌기를 확정한다. 끌던 칸도 정해진 값에 맞춘다.
    void EndDrag() noexcept;
    bool IsDragging() const noexcept {
        return drag_ != nullptr;
    }

    // 지금 줄이 Paint 탭의 도구 것인지다.
    bool IsPaintTab() const noexcept {
        return TerrainToolModeOf(shape_.tool) == TerrainToolMode::Paint;
    }

    void ApplyPair(Pair pair, int32 axis, double value) noexcept;
    void ApplyScale(int32 axis, double value) noexcept;
    void ApplySectionSize(int32 quads) noexcept;
    void ApplySectionCount(int32 count) noexcept;
    void ApplyResizeSectionSize(int32 quads) noexcept;
    void ApplyResizeSectionCount(int32 count) noexcept;
    // Sculpt 값을 change(TerrainSculptValues&)로 바꾼다(undo 하나). 실패는 문서가 로그로 남긴다.
    template <typename Change>
    void ChangeSculpt(StringView title, const Change& change) noexcept;
    // Paint 값을 change(TerrainPaintValues&)로 바꾼다(undo 하나).
    template <typename Change>
    void ChangePaint(StringView title, const Change& change) noexcept;
    // 파일 칸의 글을 가져올 파일로 정한다. isForced가 아니면 설정과 같은 경로는 다시 읽지 않는다.
    void ApplyFile(StringView path, bool isForced) noexcept;
    void ApplyFileSize(usize index) noexcept;
    void SyncFile(const TerrainToolSettings& settings, bool showsError,
                  ui::EditableTextBox& box) noexcept;
    void SyncFileSizes(ui::TextComboBox& combo) noexcept;

    void ResetScale() noexcept;
    void ResetSectionSize() noexcept;
    void ResetSectionCount() noexcept;
    void ResetCount() noexcept;
    void ResetBrushRadius() noexcept;
    void ResetPaintRadius() noexcept;
    void PressFillWorld() noexcept;
    void PressFit() noexcept;
    void PressCreate() noexcept;
    void PressClearSelection() noexcept;
    void PressClearRegion() noexcept;
    void PressResetRamp() noexcept;
    void PressAddRamp() noexcept;
    void PressRecenterMirror() noexcept;
    void PressApplyMirror() noexcept;
    void PressRegionCopy() noexcept;
    void PressRegionFit() noexcept;
    void PressRegionFitHeights() noexcept;
    void PressRegionClear() noexcept;
    void PressBrowseRegion() noexcept;
    void PressRegionImport() noexcept;
    void PressRegionExport() noexcept;
    // 다음 파일을 묻거나, 모두 정했으면 쓴다.
    void ContinueRegionExport() noexcept;
    void PressResize() noexcept;
    void PressSelectSplinePoints() noexcept;
    void PressSelectSplineSegments() noexcept;
    void PressCreateSplineLayer() noexcept;
    void PressBrowseExport() noexcept;
    void PressBrowseLayer(StringView layer) noexcept;
    void PressTransfer() noexcept;

    Allocator& allocator_;
    TerrainEditMode* mode_ = nullptr;
    Delegate<void()> browse_;
    Delegate<void()> browseExport_;
    Delegate<void()> browseRegion_;
    Delegate<void(StringView, const TerrainRegionExport::Item&)> saveRegion_;
    Delegate<bool()> isSavingRegion_;
    TerrainRegionExportSteps regionExport_;
    editor::InspectorRowUi rowUi_;
    editor::InspectorRefreshRequest refresh_;
    // Target Layers 묶음의 목록이다. 모드를 놓으면 null이다.
    SharedPtr<TerrainLayerSection> layers_;
    SharedPtr<TerrainEditLayerSection> editLayers_;
    SharedPtr<TerrainScriptBrushSection> scriptBrushes_;
    // Import/Export 도구의 칠 layer 줄이다. 모드를 놓으면 null이다.
    SharedPtr<TerrainLayerFileRows> fileRows_;
    SharedPtr<TerrainNewLayerRows> newRows_;
    Delegate<void(StringView)> browseLayer_;
    // 마지막으로 "..."을 누른 칠 layer다.
    String browsedLayer_{TerrainAllocator()};
    // 마지막으로 지은 줄의 것이다.
    Shape shape_;
    Array<Cell> cells_{TerrainAllocator()};

    UniquePtr<editor::TransactionScope> drag_;
    // 끄는 칸이다. 끄는 동안 값을 맞추지 않는다(포인터를 따르는 값이 튄다).
    WeakPtr<ui::Element> dragCell_;
    // Flatten 목표 높이 칸의 스포이드다.
    WeakPtr<TerrainHeightDropperButton> dropper_;
    // Add Ramp 단추다.
    WeakPtr<ui::Element> rampButton_;
    // Mirror의 Apply 단추다.
    WeakPtr<ui::Element> mirrorButton_;
    // Create Splines Layer 단추의 줄이다.
    WeakPtr<ui::Element> splineLayerButton_;
    // Import나 Export 단추다.
    WeakPtr<ui::Element> transferButton_;
    // 파일 칸에 마지막으로 넣은 경로다. 고치는 중인 글을 덮지 않는다.
    String shownPath_{TerrainAllocator()};
    // 내보낼 파일 칸의 것이다.
    String shownExportPath_{TerrainAllocator()};
    // 상자로 읽어들일 파일 칸의 것이다.
    String shownRegionPath_{TerrainAllocator()};
};

template <typename Change>
void TerrainPanelLayout::ChangeSculpt(StringView title, const Change& change) noexcept {
    Optional<TerrainSculptValues> values;
    Read([&](const TerrainToolSettings& settings) noexcept { values = settings.sculpt; });
    if (values) {
        change(*values);
        (void)mode_->Settings().SetSculpt(*values, title);
    }
}

template <typename Change>
void TerrainPanelLayout::ChangePaint(StringView title, const Change& change) noexcept {
    Optional<TerrainPaintValues> values;
    Read([&](const TerrainToolSettings& settings) noexcept { values = settings.paint; });
    if (values) {
        change(*values);
        (void)mode_->Settings().SetPaint(*values, title);
    }
}

template <typename Apply>
void TerrainPanelLayout::HookNumber(const SharedPtr<ui::NumericEntryBox>& box, StringView title,
                                    const Apply& apply) noexcept {
    const WeakPtr<TerrainPanelLayout> weak = WeakFromThis();
    const WeakPtr<ui::NumericEntryBox> cell = box;
    box->SetOnDragBegin(Delegate<void()>::CreateLambda([weak, cell, title]() noexcept {
        if (const SharedPtr<TerrainPanelLayout> self = weak.Lock()) {
            self->BeginDrag(cell.Lock(), title);
        }
    }));
    box->SetOnValueChanged(Delegate<void(double)>::CreateLambda([weak,
                                                                 apply](double value) noexcept {
        // 끌지 않을 때의 값은 확정 알림으로 온다.
        if (const SharedPtr<TerrainPanelLayout> self = weak.Lock(); self && self->IsDragging()) {
            apply(*self, value);
        }
    }));
    box->SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [weak, apply](double value, ui::SpinCommitReason) noexcept {
            if (const SharedPtr<TerrainPanelLayout> self = weak.Lock();
                self && self->mode_ != nullptr) {
                apply(*self, value);
                self->SyncCells();
            }
        }));
    box->SetOnDragEnd(Delegate<void(double)>::CreateLambda([weak](double) noexcept {
        if (const SharedPtr<TerrainPanelLayout> self = weak.Lock()) {
            self->EndDrag();
        }
    }));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
