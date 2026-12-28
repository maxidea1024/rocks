#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainEditor/Tools/TerrainLayerFileSet.h>
#include <TerrainEditor/Tools/TerrainNewPlacement.h>
#include <TerrainEditor/Tools/TerrainRegionSnap.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Brush/TerrainBrushImageValues.h>
#include <TerrainTools/Region/TerrainRegionBox.h>
#include <TerrainTools/Region/TerrainRegionHeightFit.h>
#include <TerrainTools/World/TerrainPaintValues.h>
#include <TerrainTools/World/TerrainSculptValues.h>

namespace rocks {

class NamePool;
class TypeRegistry;
struct TerrainLayerFileValues;
struct TerrainNewLayerChange;

// 지형 편집 모드의 설정 문서다(Docs/Design/Terrain 7.9.4절). 자기 Registry에 TerrainToolSettings
// 하나를 두고 편집 명령과 undo를 준다. 패널의 Inspector는 Document()·Commands()·Settings()를 받고,
// 도구는 Read로 읽고 Set 함수로 바꾼다. 어느 길로 바꾸든 이 문서의 undo에 남고 문서의 revision이
// 오른다. 레벨 문서와 따로라 레벨은 고쳐지지 않는다.
//
// 사용 예:
//   TerrainToolDocument document(allocator);
//   auto started = document.Start(types, names, TerrainToolDocument::Fill::CreateLambda(
//       [](TerrainToolSettings& settings) noexcept { settings.brushComponentSize = 2; }));
//   if (started) {
//       editor::TransactionScope drag(document.History(), "Change Terrain Tool Settings");
//       (void)document.SetPlacement(placement);   // 끌기 동안 여러 번
//   }
//
// 수명: types와 names는 이 문서보다 오래 산다. 소유 스레드(편집기 UI 스레드) 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainToolDocument final {
public:
    // 처음 값을 넣는 함수다. 기록이 시작되기 전에 한 번 불린다.
    using Fill = Delegate<void(TerrainToolSettings&)>;

    explicit TerrainToolDocument(Allocator& allocator) noexcept;
    ~TerrainToolDocument();

    TerrainToolDocument(const TerrainToolDocument&) = delete;
    TerrainToolDocument& operator=(const TerrainToolDocument&) = delete;

    // 설정 객체와 문서를 만들고 기록을 시작한다. 한 번만 부르고, 아래 함수는 모두 성공한 뒤에
    // 부른다. fill이 묶여 있지 않으면 기본값이다. 오류: 이미 시작했으면 AlreadyExists,
    // TerrainToolSettings가 types에 없거나 객체와 문서를 만들지 못하면 그 오류다. 시작하지 않은
    // 상태로 돌아가고 Error 로그를 남긴다.
    Result<void> Start(TypeRegistry& types, NamePool* names, const Fill& fill) noexcept;

    editor::EditDocument& Document() const noexcept;
    editor::EditCommands& Commands() noexcept {
        return *commands_;
    }
    editor::TransactionHistory& History() const noexcept;
    // TerrainToolSettings의 handle이다(문서와 함께 산다).
    ObjectHandle Settings() const noexcept {
        return settings_.Handle();
    }

    // 지금 값이다. 돌려준 Borrow를 쥔 채 값을 바꾸지 않는다.
    Result<Borrow<TerrainToolSettings>> Read() const noexcept;

    // 붓 한 변의 칸 수를 바꾼다. 허용 범위로 자른다. 같으면 기록이 없다. 오류: 편집 명령의 거부와
    // 실패(Warning).
    Result<void> SetBrushComponentSize(int32 size) noexcept;
    // Sculpt 도구들의 값을 한 번에 바꾼다(undo 하나). 허용 범위로 자른다. 같으면 기록이 없다.
    // title은 undo 메뉴에 보이는 이름이다. 오류: 유한하지 않은 값은 InvalidArgument(바꾸지 않는다),
    // 편집 명령의 거부와 실패(Warning).
    //
    // 사용 예:
    //   TerrainSculptValues values = settings.sculpt;
    //   values.brushRadius = 1000.0f;
    //   (void)document.SetSculpt(values, "Change Brush Size");
    Result<void> SetSculpt(const TerrainSculptValues& values, StringView title) noexcept;
    // Paint 도구들의 값을 한 번에 바꾼다(undo 하나). 규칙과 오류는 SetSculpt와 같다.
    Result<void> SetPaint(const TerrainPaintValues& values, StringView title) noexcept;
    // Alpha와 Pattern 붓이 그림을 놓는 값을 한 번에 바꾼다(undo 하나). 규칙과 오류는 SetSculpt와
    // 같다.
    Result<void> SetBrushImage(const TerrainBrushImageValues& values, StringView title) noexcept;
    // Mirror 선이 지나는 자리(정점 좌표)를 바꾼다(undo 하나). 같으면 기록이 없다. title은 undo
    // 메뉴에 보이는 이름이다. 오류: 유한하지 않은 값은 InvalidArgument(바꾸지 않는다), 편집 명령의
    // 거부와 실패(Warning).
    Result<void> SetMirrorPoint(const Vec2d& point, StringView title) noexcept;
    // Mirror 선의 자리를 undo에 남기지 않고 바꾼다. 문서의 revision은 오른다. 사용자가 고른 값이
    // 아니라 편집 모드가 지형에 맞추어 놓는 처음 값에만 쓴다. 같으면 아무 일도 없다. 오류: 유한하지
    // 않은 값은 InvalidArgument, 이 문서의 끌기나 undo가 진행 중이면 Busy(둘 다 바꾸지 않는다).
    Result<void> PlaceMirrorPoint(const Vec2d& point) noexcept;
    // 영역 상자를 바꾼다(undo 하나). 같으면 기록이 없다. title은 undo 메뉴에 보이는 이름이다. 오류:
    // 유한하지 않은 값과 0 이하인 높이는 InvalidArgument(바꾸지 않는다), 편집 명령의 거부와
    // 실패(Warning).
    Result<void> SetRegionBox(const TerrainRegionBox& box, StringView title) noexcept;
    // 복사본의 높이를 상자에 맞추는 값을 바꾼다. 규칙과 오류는 SetRegionBox와 같다(0 scale도
    // InvalidArgument).
    Result<void> SetRegionHeights(const TerrainRegionHeightFit& heights, StringView title) noexcept;
    // 상자를 맞추는 간격을 바꾼다(undo 하나). box가 null이 아니면 그 간격에 맞춘 상자도 함께
    // 바뀐다. 규칙과 오류는 SetRegionBox와 같다.
    Result<void> SetRegionSnap(TerrainRegionSnap snap, const TerrainRegionBox* box,
                               StringView title) noexcept;
    // 영역 상자와 높이 맞춤을 undo에 남기지 않고 바꾼다. 편집 모드가 지형이나 새 복사본에 맞추어
    // 놓는 값에만 쓴다. 빈 상자(크기 0)는 놓지 않음이다. 규칙과 오류는 PlaceMirrorPoint와 같다.
    Result<void> PlaceRegion(const TerrainRegionBox& box,
                             const TerrainRegionHeightFit& heights) noexcept;
    // Resize 도구가 만들 section의 크기와 수를 바꾼다(undo 하나). 같으면 기록이 없다. title은 undo
    // 메뉴에 보이는 이름이다. 오류: TerrainSizing이 허용하지 않는 값은 InvalidArgument(바꾸지
    // 않는다), 편집 명령의 거부와 실패(Warning).
    Result<void> SetResizeSections(int32 quads, int32 sections, StringView title) noexcept;
    // Resize 도구가 만들 region 격자의 크기를 바꾼다(undo 하나, TerrainRegionGrid). 규칙과 오류는
    // SetResizeSections와 같다. 0–256 밖은 InvalidArgument다.
    Result<void> SetResizeGrid(int32 gridSize, StringView title) noexcept;
    // Resize 도구의 새 값을 undo에 남기지 않고 바꾼다. 편집 모드가 지금 지형의 값으로 되돌릴 때만
    // 쓴다. 규칙과 오류는 PlaceMirrorPoint와 같다.
    Result<void> PlaceResize(int32 quads, int32 sections, int32 gridSize) noexcept;
    // Script Brush 도구의 brush 클래스를 undo에 남기지 않고 바꾼다. 편집 모드가 brush를 놓은 뒤
    // 비울 때 쓴다. 규칙과 오류는 PlaceMirrorPoint와 같다.
    Result<void> PlaceScriptBrush(ClassRef<TerrainBrush> brush) noexcept;
    // 새 지형의 자리와 component 수를 한 번에 바꾼다(undo 하나). component 수는 지금 section 크기의
    // 상한으로 자른다. 오류: 유한하지 않은 값이나 0 scale은 InvalidArgument(바꾸지 않는다), 편집
    // 명령의 거부와 실패(Warning).
    Result<void> SetPlacement(const TerrainNewPlacement& placement) noexcept;
    // 새 지형의 scale 한 축(0–2)을 바꾼다. X와 Y는 함께 바뀌고, 0은 앞 값의 부호를 지킨 ±1이
    // 된다(UE SetScale). 오류: 유한하지 않은 값은 InvalidArgument, 편집 명령의 거부와
    // 실패(Warning).
    Result<void> SetScaleAxis(int32 axis, double value) noexcept;
    // 새 지형의 크기를 한 번에 바꾼다(undo 하나). component 수는 상한으로 자른다. 같으면 기록이
    // 없다. title은 undo 메뉴에 보이는 이름이다. 오류: 유효하지 않은 section 크기는
    // InvalidArgument, 편집 명령의 거부와 실패(Warning).
    //
    // 사용 예:
    //   TerrainSizing sizing = settings.Sizing();
    //   sizing.numSubsections = 2;
    //   (void)document.SetSizing(sizing, "Change Sections Per Component");
    Result<void> SetSizing(const TerrainSizing& sizing, StringView title) noexcept;
    // 새 지형을 원점에 두고 월드를 덮는 크기로 바꾼다(undo 하나, 상한까지). 오류: 편집 명령의
    // 거부와 실패(Warning).
    Result<void> FillWorld() noexcept;
    // 가져올 높이 파일과 그에 맞는 새 지형 크기를 한 번에 바꾼다(undo 하나). sizing이 null이면
    // 크기는 그대로다. 같으면 기록이 없다. 오류: 허용 범위 밖 sizing은 InvalidArgument, 편집 명령의
    // 거부와 실패(Warning), 할당 실패 OutOfMemory.
    Result<void> SetImport(StringView file, bool flipY, const TerrainSizing* sizing) noexcept;
    // 가져올 파일을 놓는 자리(지형의 최소 모서리에서 센 정점 수)를 바꾼다(undo 하나).
    // TerrainToolSettings::MaxImportOffset으로 자른다. 같으면 기록이 없다. title은 undo 메뉴에
    // 보이는 이름이다. 오류: 편집 명령의 거부와 실패(Warning).
    Result<void> SetImportPosition(const IntVec2& position, StringView title) noexcept;
    // 같은 값을 undo에 남기지 않고 바꾼다. 편집 모드가 지형의 모서리로 되돌릴 때만 쓴다. 오류:
    // 이 문서의 끌기나 undo가 진행 중이면 Busy(바꾸지 않는다).
    Result<void> PlaceImportPosition(const IntVec2& position) noexcept;
    // 높이를 내보낼 파일을 바꾼다(undo 하나). 같으면 기록이 없다. 오류: 편집 명령의 거부와
    // 실패(Warning), 할당 실패 OutOfMemory.
    Result<void> SetExportFile(StringView file) noexcept;
    // Import/Export 도구가 높이를 가져오거나 내보낼지를 바꾼다(undo 하나). 같으면 기록이 없다.
    // 오류: 편집 명령의 거부와 실패(Warning).
    Result<void> SetUsesHeightmapFile(bool uses) noexcept;
    // set에서 칠 layer 하나의 파일 설정을 바꾼다(undo 하나). 기본값이면 목록에서 뺀다. 같으면
    // 기록이 없다. values의 글은 지금 설정의 것이어도 된다. title은 undo 메뉴에 보이는 이름이다.
    // 오류: 빈 이름은 InvalidArgument, 편집 명령의 거부와 실패(Warning), 할당 실패 OutOfMemory.
    Result<void> SetLayerFile(StringView layer, const TerrainLayerFileValues& values,
                              StringView title,
                              TerrainLayerFileSet set = TerrainLayerFileSet::Transfer) noexcept;
    // New 도구의 칠 layer들의 값을 한 번에 바꾼다(undo 하나). 규칙은 SetLayerFile과 같다. 같은
    // layer가 둘이면 뒤의 것이 남는다.
    Result<void> SetNewLayers(Span<const TerrainNewLayerChange> changes, StringView title) noexcept;
    // 영역 상자로 읽어들일 높이 파일을 바꾼다. 규칙과 오류는 SetExportFile과 같다.
    Result<void> SetRegionFile(StringView file) noexcept;
    // 새 layer info를 두는 폴더(8.10.4절)와 그것을 쓸지를 한 번에 바꾼다(undo 하나). 같으면 기록이
    // 없다. 오류: 편집 명령의 거부와 실패(Warning), 할당 실패 OutOfMemory.
    Result<void> SetLayerInfoFolder(bool isUsed, StringView folder) noexcept;
    // 칠하지 않은 layer도 목록에 보일지를 바꾼다(undo 하나). 같으면 기록이 없다. 오류: 편집 명령의
    // 거부와 실패(Warning).
    Result<void> SetShowsUnusedLayers(bool shows) noexcept;

private:
    class SettingsDocument;

    // 경로 하나를 담는 필드 field(이름은 name)를 바꾼다.
    Result<void> SetPath(StringView file, String TerrainToolSettings::* field, StringView name,
                         StringView title) noexcept;

    // apply가 바꾸는 값을 undo에 남기지 않는다. apply는 바뀌었는지를 돌려준다.
    Result<void> Place(const Delegate<bool(TerrainToolSettings&)>& apply) noexcept;

    Result<void> Make(TypeRegistry& types, NamePool* names, const Fill& fill) noexcept;
    void Stop() noexcept;
    // names 필드들을 apply로 한 번에 바꾼다. apply는 바뀌었는지를 돌려준다.
    Result<void> Change(Span<const StringView> names, StringView title,
                        const Delegate<bool(TerrainToolSettings&)>& apply) noexcept;

    Allocator& allocator_;
    // 아래 순서로 만들고 거꾸로 부순다.
    UniquePtr<ObjectRegistry> objects_;
    RootRef<TerrainToolSettings> settings_;
    UniquePtr<SettingsDocument> document_;
    UniquePtr<editor::EditDocuments> documents_;
    UniquePtr<editor::EditCommands> commands_;
    uint64 requests_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
