// 지형 편집 모드의 설정 문서(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainNewSizing.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/PropertyPath.h>
#include <Platform/PlatformMath.h>
#include <TerrainEditor/Tools/TerrainLayerFileValues.h>
#include <TerrainEditor/Tools/TerrainNewLayerChange.h>
#include <TerrainEditor/Tools/TerrainNewLayerValues.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>

namespace rocks {

namespace {

// 도구 Registry의 문맥 ID다(다른 Registry와 겹치지 않는 고정 값 — "TERRTOOL").
constexpr ContextId TerrainToolContext{0x54455252544f4f4c, 1};

constexpr StringView TerrainToolBrushTitle("Change Brush Size");
constexpr StringView TerrainToolPlacementTitle("Change New Terrain Placement");
constexpr StringView TerrainToolImportTitle("Change Heightmap File");
constexpr StringView TerrainToolExportTitle("Change Heightmap Export File");
constexpr StringView TerrainToolUsesHeightmapTitle("Select Heightmap File");
constexpr StringView TerrainToolRegionFileTitle("Change Gizmo Heightmap File");
constexpr StringView TerrainToolFolderTitle("Set Target Layer Asset File Path");
constexpr StringView TerrainToolUnusedTitle("Change Layer Visibility");
constexpr StringView TerrainToolScaleTitle("Change Terrain Scale");
constexpr StringView TerrainToolFillTitle("Terrain Fill World");
constexpr usize TerrainToolMaxFields = 5;
constexpr int32 TerrainToolScaleAxes = 3;

bool IsSameSizing(const TerrainSizing& left, const TerrainSizing& right) noexcept {
    return left.subsectionSizeQuads == right.subsectionSizeQuads &&
           left.numSubsections == right.numSubsections &&
           left.componentCountX == right.componentCountX &&
           left.componentCountY == right.componentCountY;
}

void StoreSizing(const TerrainSizing& sizing, TerrainToolSettings& settings) noexcept {
    settings.quadsPerSection = sizing.subsectionSizeQuads;
    settings.sectionsPerComponent = sizing.numSubsections;
    settings.componentCount = IntVec2(sizing.componentCountX, sizing.componentCountY);
}

bool IsFinitePoint(const Vec2d& value) noexcept {
    return platform::PlatformMath::IsFinite(value.x) && platform::PlatformMath::IsFinite(value.y);
}

bool IsFiniteVector(const Vec3d& value) noexcept {
    return platform::PlatformMath::IsFinite(value.x) && platform::PlatformMath::IsFinite(value.y) &&
           platform::PlatformMath::IsFinite(value.z);
}

bool IsRegionBox(const TerrainRegionBox& box) noexcept {
    return IsFiniteVector(box.location) && IsFiniteVector(box.size) &&
           platform::PlatformMath::IsFinite(box.yaw) && box.size.z > 0.0;
}

bool IsRegionFit(const TerrainRegionHeightFit& heights) noexcept {
    return platform::PlatformMath::IsFinite(heights.base) &&
           platform::PlatformMath::IsFinite(heights.scale) && heights.scale != 0.0;
}

// 아래 둘은 바뀌었는지를 돌려준다.
bool StoreRegionBox(const TerrainRegionBox& box, TerrainToolSettings& settings) noexcept {
    const bool isChanged = !(settings.regionLocation == box.location) ||
                           settings.regionRotation != box.yaw || !(settings.regionSize == box.size);
    settings.regionLocation = box.location;
    settings.regionRotation = box.yaw;
    settings.regionSize = box.size;
    return isChanged;
}

bool StoreRegionHeights(const TerrainRegionHeightFit& heights,
                        TerrainToolSettings& settings) noexcept {
    const bool isChanged =
        settings.regionHeightBase != heights.base || settings.regionHeightScale != heights.scale;
    settings.regionHeightBase = heights.base;
    settings.regionHeightScale = heights.scale;
    return isChanged;
}

bool StoreResizeSections(int32 quads, int32 sections, TerrainToolSettings& settings) noexcept {
    const bool isChanged =
        settings.resizeQuadsPerSection != quads || settings.resizeSectionsPerComponent != sections;
    settings.resizeQuadsPerSection = quads;
    settings.resizeSectionsPerComponent = sections;
    return isChanged;
}

// 아래 둘은 바뀌었는지를 돌려준다.
bool StoreResizeGrid(int32 gridSize, TerrainToolSettings& settings) noexcept {
    const bool isChanged = settings.resizeGridSize != gridSize;
    settings.resizeGridSize = gridSize;
    return isChanged;
}

bool StoreImportPosition(const IntVec2& position, TerrainToolSettings& settings) noexcept {
    constexpr int32 Max = TerrainToolSettings::MaxImportOffset;
    const IntVec2 kept(math::Clamp(position.x, -Max, Max), math::Clamp(position.y, -Max, Max));
    const bool isChanged = !(settings.importPosition == kept);
    settings.importPosition = kept;
    return isChanged;
}

Result<void> StoreLayerFile(StringView layer, const TerrainLayerFileValues& values,
                            TerrainLayerFileSettings& out) noexcept {
    out.isSelected = values.isSelected;
    auto copied = out.layerName.TryAssign(layer);
    if (copied) {
        copied = out.importFile.TryAssign(values.importFile);
    }

    return copied ? out.exportFile.TryAssign(values.exportFile) : Move(copied);
}

// now에서 layer의 값만 values로 바꾼 목록을 out에 담는다. 차례는 그대로이고 새 것은 끝이다.
Result<void> CopyLayerFiles(const Array<TerrainLayerFileSettings>& now, StringView layer,
                            const TerrainLayerFileValues& values, Allocator& allocator,
                            Array<TerrainLayerFileSettings>& out) noexcept {
    const auto add = [&](StringView name, const TerrainLayerFileValues& kept) noexcept {
        TerrainLayerFileSettings copy(allocator);
        auto added = StoreLayerFile(name, kept, copy);
        return added ? out.TryPushBack(Move(copy)) : Move(added);
    };
    bool isAdded = values.IsDefault();
    for (const TerrainLayerFileSettings& file : now) {
        const bool isChanged = EqualsIgnoringAsciiCase(file.layerName.View(), layer);
        if (isChanged && isAdded) {
            continue;
        }

        isAdded = isAdded || isChanged;
        if (auto added =
                add(file.layerName.View(), isChanged ? values : TerrainLayerFileValues::Of(&file));
            !added) {
            return added;
        }
    }

    return isAdded ? Result<void>::Success() : add(layer, values);
}

Result<void> StoreNewLayer(StringView layer, const TerrainNewLayerValues& values,
                           TerrainNewLayerSettings& out) noexcept {
    out.layerInfo.asset = values.layerInfo;
    auto copied = out.layerName.TryAssign(layer);
    return copied ? out.file.TryAssign(values.file) : Move(copied);
}

// changes가 layer에 정한 값이다. 여럿이면 마지막 것이고, 없으면 null이다.
const TerrainNewLayerValues* FindNewLayerChange(Span<const TerrainNewLayerChange> changes,
                                                StringView layer) noexcept {
    for (usize index = changes.Size(); index > 0; --index) {
        if (EqualsIgnoringAsciiCase(changes[index - 1].layer, layer)) {
            return &changes[index - 1].values;
        }
    }

    return nullptr;
}

// now에 changes를 넣은 목록을 out에 담는다. 차례는 그대로이고 새 것은 끝이다. 결과는 달라진 것이
// 있는지다.
Result<bool> CopyNewLayers(const TerrainToolSettings& now,
                           Span<const TerrainNewLayerChange> changes, Allocator& allocator,
                           Array<TerrainNewLayerSettings>& out) noexcept {
    bool isChanged = false;
    Result<void> copied = Result<void>::Success();
    const auto add = [&](StringView name, const TerrainNewLayerValues& values) noexcept {
        TerrainNewLayerSettings layer(allocator);
        copied = StoreNewLayer(name, values, layer);
        if (copied) {
            copied = out.TryPushBack(Move(layer));
        }
    };
    for (const TerrainNewLayerSettings& kept : now.newLayers) {
        const TerrainNewLayerValues before = TerrainNewLayerValues::Of(&kept);
        const TerrainNewLayerValues* wanted = FindNewLayerChange(changes, kept.layerName.View());
        const TerrainNewLayerValues& values = wanted != nullptr ? *wanted : before;
        isChanged = isChanged || !(values == before);
        if (copied && !values.IsDefault()) {
            add(kept.layerName.View(), values);
        }
    }

    for (const TerrainNewLayerChange& change : changes) {
        const bool isLast = FindNewLayerChange(changes, change.layer) == &change.values;
        if (copied && isLast && !change.values.IsDefault() &&
            now.FindNewLayer(change.layer) == nullptr) {
            add(change.layer, change.values);
            isChanged = true;
        }
    }

    return copied ? Result<bool>::Success(isChanged) : Result<bool>::Failure(copied.Error());
}

bool AreValidSections(int32 quads, int32 sections) noexcept {
    return TerrainSizing::IsValidSubsectionSizeQuads(quads) &&
           TerrainSizing::IsValidNumSubsections(sections);
}

} // namespace

// Registry 하나와 설정 객체 하나를 다루는 편집 문서다.
class TerrainToolDocument::SettingsDocument final : public editor::EditDocument {
public:
    SettingsDocument(Allocator& allocator, ObjectRegistry& objects, ObjectHandle settings) noexcept
        : EditDocument(allocator, editing_), editing_(allocator, objects, objects.OwnerAccess()),
          settings_(settings) {
    }

    ~SettingsDocument() override {
        Stop();
    }

    Result<void> Start() noexcept override {
        if (!editing_.IsStarted()) {
            if (auto started = editing_.Start(); !started) {
                return started;
            }
        }

        return EditDocument::Start();
    }

    bool Contains(ObjectHandle object) const noexcept override {
        return object == settings_;
    }

    EditScope TargetScope(ObjectHandle object) const noexcept override {
        (void)object;
        return EditScope::Archetype;
    }

private:
    editor::RegistryEditing editing_;
    ObjectHandle settings_;
};

TerrainToolDocument::TerrainToolDocument(Allocator& allocator) noexcept : allocator_(allocator) {
}

TerrainToolDocument::~TerrainToolDocument() {
    Stop();
}

Result<void> TerrainToolDocument::Start(TypeRegistry& types, NamePool* names,
                                        const Fill& fill) noexcept {
    if (objects_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto made = Make(types, names, fill);
    if (!made) {
        Log::Error(LogTerrainEditor, "The terrain tool settings could not be made: {Error}",
                   ErrorCodeName(made.Error()));
        Stop();
    }

    return made;
}

Result<void> TerrainToolDocument::Make(TypeRegistry& types, NamePool* names,
                                       const Fill& fill) noexcept {
    RegistryOptions options;
    options.names = names;
    auto objects = UniquePtr<ObjectRegistry>::TryMake(allocator_, allocator_, types,
                                                      TerrainToolContext, options);
    if (!objects) {
        return Result<void>::Failure(objects.Error());
    }

    objects_ = Move(objects.Value());
    const ObjectAccessContext access = objects_->OwnerAccess();
    auto settings =
        objects_->NewObject<TerrainToolSettings>(access, TypeIdOf<TerrainToolSettings>());
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    settings_ = Move(settings.Value());
    if (fill.IsBound()) {
        auto borrow = objects_->ResolveForWrite<TerrainToolSettings>(access, settings_.Handle());
        if (!borrow) {
            return Result<void>::Failure(borrow.Error());
        }

        auto target = borrow.Value().Get();
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        fill.Execute(*target.Value());
    }

    auto document =
        UniquePtr<SettingsDocument>::TryMake(allocator_, allocator_, *objects_, settings_.Handle());
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    document_ = Move(document.Value());
    if (auto started = document_->Start(); !started) {
        return started;
    }

    auto documents = UniquePtr<editor::EditDocuments>::TryMake(allocator_, allocator_);
    if (!documents) {
        return Result<void>::Failure(documents.Error());
    }

    documents_ = Move(documents.Value());
    if (auto registered = documents_->Register(*document_); !registered) {
        return Result<void>::Failure(registered.Error());
    }

    auto commands = UniquePtr<editor::EditCommands>::TryMake(allocator_, allocator_, *documents_);
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    return Result<void>::Success();
}

void TerrainToolDocument::Stop() noexcept {
    // 명령(열린 끌기를 되돌린다), 문서 등록, 문서, 설정 객체, Registry 순이다.
    commands_.Reset();
    if (documents_ != nullptr && document_ != nullptr) {
        documents_->Unregister(*document_);
    }

    documents_.Reset();
    document_.Reset();
    settings_.Reset();
    if (objects_ == nullptr) {
        return;
    }

    if (auto shut = objects_->Shutdown(objects_->OwnerAccess()); !shut) {
        Log::Error(LogTerrainEditor, "The terrain tool settings did not shut down: {Error}",
                   ErrorCodeName(shut.Error()));
    }

    objects_.Reset();
}

editor::EditDocument& TerrainToolDocument::Document() const noexcept {
    return *document_;
}

editor::TransactionHistory& TerrainToolDocument::History() const noexcept {
    return document_->History();
}

Result<Borrow<TerrainToolSettings>> TerrainToolDocument::Read() const noexcept {
    return objects_->Resolve<TerrainToolSettings>(objects_->OwnerAccess(), settings_.Handle());
}

Result<void> TerrainToolDocument::SetBrushComponentSize(int32 size) noexcept {
    const int32 clamped = math::Clamp(size, TerrainToolSettings::MinBrushComponentSize,
                                      TerrainToolSettings::MaxBrushComponentSize);
    const StringView names[] = {"brushComponentSize"};
    return Change(names, TerrainToolBrushTitle,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [clamped](TerrainToolSettings& settings) noexcept {
                          const bool isChanged = settings.brushComponentSize != clamped;
                          settings.brushComponentSize = clamped;
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::SetSculpt(const TerrainSculptValues& values,
                                            StringView title) noexcept {
    const TerrainSculptValues wanted = values.Clamped();
    if (!wanted.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView names[] = {"sculpt"};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&wanted](TerrainToolSettings& settings) noexcept {
                          const bool isChanged = !(settings.sculpt == wanted);
                          settings.sculpt = wanted;
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::SetPaint(const TerrainPaintValues& values,
                                           StringView title) noexcept {
    const TerrainPaintValues wanted = values.Clamped();
    if (!wanted.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView names[] = {"paint"};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&wanted](TerrainToolSettings& settings) noexcept {
                          const bool isChanged = !(settings.paint == wanted);
                          settings.paint = wanted;
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::SetBrushImage(const TerrainBrushImageValues& values,
                                                StringView title) noexcept {
    const TerrainBrushImageValues wanted = values.Clamped();
    if (!wanted.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView names[] = {"brushImage"};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&wanted](TerrainToolSettings& settings) noexcept {
                          const bool isChanged = !(settings.brushImage == wanted);
                          settings.brushImage = wanted;
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::SetMirrorPoint(const Vec2d& point, StringView title) noexcept {
    if (!IsFinitePoint(point)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView names[] = {"mirrorPoint"};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&point](TerrainToolSettings& settings) noexcept {
                          const bool isChanged = !(settings.mirrorPoint == point);
                          settings.mirrorPoint = point;
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::PlaceMirrorPoint(const Vec2d& point) noexcept {
    if (!IsFinitePoint(point)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Place(Delegate<bool(TerrainToolSettings&)>::CreateLambda(
        [&point](TerrainToolSettings& settings) noexcept {
            const bool isChanged = !(settings.mirrorPoint == point);
            settings.mirrorPoint = point;
            return isChanged;
        }));
}

Result<void> TerrainToolDocument::SetRegionBox(const TerrainRegionBox& box,
                                               StringView title) noexcept {
    if (!IsRegionBox(box)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView names[] = {"regionLocation", "regionRotation", "regionSize"};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&box](TerrainToolSettings& settings) noexcept {
                          return StoreRegionBox(box, settings);
                      }));
}

Result<void> TerrainToolDocument::SetRegionHeights(const TerrainRegionHeightFit& heights,
                                                   StringView title) noexcept {
    if (!IsRegionFit(heights)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView names[] = {"regionHeightBase", "regionHeightScale"};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&heights](TerrainToolSettings& settings) noexcept {
                          return StoreRegionHeights(heights, settings);
                      }));
}

Result<void> TerrainToolDocument::SetRegionSnap(TerrainRegionSnap snap, const TerrainRegionBox* box,
                                                StringView title) noexcept {
    if (box != nullptr && !IsRegionBox(*box)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView names[] = {"region", "regionLocation", "regionRotation", "regionSize"};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [snap, box](TerrainToolSettings& settings) noexcept {
                          const bool isMoved = box != nullptr && StoreRegionBox(*box, settings);
                          const bool isChanged = settings.region.snap != snap;
                          settings.region.snap = snap;
                          return isMoved || isChanged;
                      }));
}

Result<void> TerrainToolDocument::PlaceRegion(const TerrainRegionBox& box,
                                              const TerrainRegionHeightFit& heights) noexcept {
    // 빈 상자는 놓지 않음이다.
    if (!(box.size == Vec3d::Zero() ? IsFiniteVector(box.location) : IsRegionBox(box)) ||
        !IsRegionFit(heights)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Place(Delegate<bool(TerrainToolSettings&)>::CreateLambda(
        [&box, &heights](TerrainToolSettings& settings) noexcept {
            const bool isMoved = StoreRegionBox(box, settings);
            return StoreRegionHeights(heights, settings) || isMoved;
        }));
}

Result<void> TerrainToolDocument::SetResizeSections(int32 quads, int32 sections,
                                                    StringView title) noexcept {
    if (!AreValidSections(quads, sections)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView names[] = {"resizeQuadsPerSection", "resizeSectionsPerComponent"};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [quads, sections](TerrainToolSettings& settings) noexcept {
                          return StoreResizeSections(quads, sections, settings);
                      }));
}

Result<void> TerrainToolDocument::SetResizeGrid(int32 gridSize, StringView title) noexcept {
    if (!TerrainRegionGrid::IsValidSize(gridSize)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView names[] = {"resizeGridSize"};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [gridSize](TerrainToolSettings& settings) noexcept {
                          return StoreResizeGrid(gridSize, settings);
                      }));
}

Result<void> TerrainToolDocument::PlaceResize(int32 quads, int32 sections,
                                              int32 gridSize) noexcept {
    if (!AreValidSections(quads, sections) || !TerrainRegionGrid::IsValidSize(gridSize)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Place(Delegate<bool(TerrainToolSettings&)>::CreateLambda(
        [quads, sections, gridSize](TerrainToolSettings& settings) noexcept {
            const bool isChanged = StoreResizeSections(quads, sections, settings);
            return StoreResizeGrid(gridSize, settings) || isChanged;
        }));
}

Result<void> TerrainToolDocument::PlaceScriptBrush(ClassRef<TerrainBrush> brush) noexcept {
    return Place(Delegate<bool(TerrainToolSettings&)>::CreateLambda(
        [brush](TerrainToolSettings& settings) noexcept {
            const bool isChanged = !(settings.scriptBrush.Id() == brush.Id());
            settings.scriptBrush = brush;
            return isChanged;
        }));
}

Result<void>
TerrainToolDocument::Place(const Delegate<bool(TerrainToolSettings&)>& apply) noexcept {
    // 빌린 것을 먼저 놓고 구간을 닫는다. 닫을 때 가는 알림이 설정을 읽는다.
    auto unrecorded = History().BeginUnrecorded();
    if (!unrecorded) {
        return Result<void>::Failure(unrecorded.Error());
    }

    const ObjectAccessContext access = objects_->OwnerAccess();
    auto borrow = objects_->ResolveForWrite<TerrainToolSettings>(access, settings_.Handle());
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto settings = borrow.Value().Get();
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    if (apply.Execute(*settings.Value())) {
        History().NoteUnrecorded();
    }

    return Result<void>::Success();
}

Result<void> TerrainToolDocument::SetPlacement(const TerrainNewPlacement& placement) noexcept {
    const Vec3d& scale = placement.scale;
    if (!IsFiniteVector(placement.location) || !IsFiniteVector(scale) ||
        !platform::PlatformMath::IsFinite(placement.rotation) || scale.x == 0.0 || scale.y == 0.0 ||
        scale.z == 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView names[] = {"componentCount", "location", "rotation", "scale"};
    return Change(names, TerrainToolPlacementTitle,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&placement](TerrainToolSettings& settings) noexcept {
                          const int32 quads = settings.Sizing().ComponentSizeQuads();
                          const int32 most =
                              TerrainSizing::MaxComponentCount(quads < 1 ? 1 : quads);
                          const IntVec2 count(math::Clamp(placement.componentCount.x, 1, most),
                                              math::Clamp(placement.componentCount.y, 1, most));
                          const bool isChanged = !(settings.componentCount == count) ||
                                                 !(settings.location == placement.location) ||
                                                 settings.rotation != placement.rotation ||
                                                 !(settings.scale == placement.scale);
                          settings.componentCount = count;
                          settings.location = placement.location;
                          settings.rotation = placement.rotation;
                          settings.scale = placement.scale;
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::SetScaleAxis(int32 axis, double value) noexcept {
    if (axis < 0 || axis >= TerrainToolScaleAxes || !platform::PlatformMath::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView names[] = {"scale"};
    return Change(names, TerrainToolScaleTitle,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [axis, value](TerrainToolSettings& settings) noexcept {
                          const Vec3d scale =
                              TerrainNewSizing::WithScaleAxis(settings.scale, axis, value);
                          const bool isChanged = !(settings.scale == scale);
                          settings.scale = scale;
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::SetSizing(const TerrainSizing& sizing,
                                            StringView title) noexcept {
    if (!TerrainSizing::IsValidSubsectionSizeQuads(sizing.subsectionSizeQuads) ||
        !TerrainSizing::IsValidNumSubsections(sizing.numSubsections)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainSizing wanted = TerrainNewSizing::Clamped(sizing);
    const StringView names[] = {"quadsPerSection", "sectionsPerComponent", "componentCount"};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&wanted](TerrainToolSettings& settings) noexcept {
                          const bool isChanged = !IsSameSizing(settings.Sizing(), wanted);
                          StoreSizing(wanted, settings);
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::FillWorld() noexcept {
    const StringView names[] = {"componentCount", "location"};
    return Change(names, TerrainToolFillTitle,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [](TerrainToolSettings& settings) noexcept {
                          const TerrainSizing now = settings.Sizing();
                          const TerrainSizing filled =
                              TerrainNewSizing::FillWorld(now, settings.scale);
                          const bool isChanged =
                              !IsSameSizing(now, filled) || !(settings.location == Vec3d::Zero());
                          StoreSizing(filled, settings);
                          settings.location = Vec3d::Zero();
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::SetImport(StringView file, bool flipY,
                                            const TerrainSizing* sizing) noexcept {
    if (sizing != nullptr) {
        if (auto valid = sizing->Validate(); !valid) {
            return valid;
        }
    }

    String path(allocator_);
    if (auto copied = path.TryAssign(file); !copied) {
        return copied;
    }

    const StringView names[] = {"heightmapFile", "flipYAxis", "quadsPerSection",
                                "sectionsPerComponent", "componentCount"};
    return Change(names, TerrainToolImportTitle,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&path, flipY, sizing](TerrainToolSettings& settings) noexcept {
                          const TerrainSizing now = settings.Sizing();
                          const TerrainSizing& wanted = sizing != nullptr ? *sizing : now;
                          const bool isChanged = !(settings.heightmapFile.View() == path.View()) ||
                                                 settings.flipYAxis != flipY ||
                                                 !IsSameSizing(now, wanted);
                          settings.heightmapFile = Move(path);
                          settings.flipYAxis = flipY;
                          StoreSizing(wanted, settings);
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::SetImportPosition(const IntVec2& position,
                                                    StringView title) noexcept {
    const StringView names[] = {"importPosition"};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&position](TerrainToolSettings& settings) noexcept {
                          return StoreImportPosition(position, settings);
                      }));
}

Result<void> TerrainToolDocument::PlaceImportPosition(const IntVec2& position) noexcept {
    return Place(Delegate<bool(TerrainToolSettings&)>::CreateLambda(
        [&position](TerrainToolSettings& settings) noexcept {
            return StoreImportPosition(position, settings);
        }));
}

Result<void> TerrainToolDocument::SetExportFile(StringView file) noexcept {
    return SetPath(file, &TerrainToolSettings::heightmapExportFile, "heightmapExportFile",
                   TerrainToolExportTitle);
}

Result<void> TerrainToolDocument::SetUsesHeightmapFile(bool uses) noexcept {
    const StringView names[] = {"usesHeightmapFile"};
    return Change(names, TerrainToolUsesHeightmapTitle,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [uses](TerrainToolSettings& settings) noexcept {
                          const bool isChanged = settings.usesHeightmapFile != uses;
                          settings.usesHeightmapFile = uses;
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::SetLayerFile(StringView layer,
                                               const TerrainLayerFileValues& values,
                                               StringView title, TerrainLayerFileSet set) noexcept {
    if (layer.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // values와 layer는 바뀔 필드의 것일 수 있다. 새 목록을 먼저 만든다.
    Array<TerrainLayerFileSettings> files(allocator_);
    {
        auto borrow = Read();
        if (!borrow) {
            return Result<void>::Failure(borrow.Error());
        }

        auto settings = borrow.Value().Get();
        if (!settings) {
            return Result<void>::Failure(settings.Error());
        }

        if (TerrainLayerFileValues::Of(settings.Value()->FindLayerFile(layer, set)) == values) {
            return Result<void>::Success();
        }

        if (auto copied =
                CopyLayerFiles(settings.Value()->LayerFiles(set), layer, values, allocator_, files);
            !copied) {
            return copied;
        }
    }

    const bool isRegion = set == TerrainLayerFileSet::Region;
    const StringView names[] = {isRegion ? StringView("regionLayerFiles")
                                         : StringView("layerFiles")};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&files, isRegion](TerrainToolSettings& settings) noexcept {
                          (isRegion ? settings.regionLayerFiles : settings.layerFiles) =
                              Move(files);
                          return true;
                      }));
}

Result<void> TerrainToolDocument::SetNewLayers(Span<const TerrainNewLayerChange> changes,
                                               StringView title) noexcept {
    for (const TerrainNewLayerChange& change : changes) {
        if (change.layer.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // changes의 글은 바뀔 필드의 것일 수 있다. 새 목록을 먼저 만든다.
    Array<TerrainNewLayerSettings> layers(allocator_);
    {
        auto borrow = Read();
        if (!borrow) {
            return Result<void>::Failure(borrow.Error());
        }

        auto settings = borrow.Value().Get();
        if (!settings) {
            return Result<void>::Failure(settings.Error());
        }

        const auto changed = CopyNewLayers(*settings.Value(), changes, allocator_, layers);
        if (!changed || !changed.Value()) {
            return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
        }
    }

    const StringView names[] = {"newLayers"};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&layers](TerrainToolSettings& settings) noexcept {
                          settings.newLayers = Move(layers);
                          return true;
                      }));
}

Result<void> TerrainToolDocument::SetRegionFile(StringView file) noexcept {
    return SetPath(file, &TerrainToolSettings::regionHeightmapFile, "regionHeightmapFile",
                   TerrainToolRegionFileTitle);
}

Result<void> TerrainToolDocument::SetLayerInfoFolder(bool isUsed, StringView folder) noexcept {
    // folder는 바뀔 필드의 것일 수 있다.
    String path(allocator_);
    if (auto copied = path.TryAssign(folder); !copied) {
        return copied;
    }

    const StringView names[] = {"usesLayerInfoFolder", "layerInfoFolder"};
    return Change(names, TerrainToolFolderTitle,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&path, isUsed](TerrainToolSettings& settings) noexcept {
                          const bool isChanged = settings.usesLayerInfoFolder != isUsed ||
                                                 !(settings.layerInfoFolder.View() == path.View());
                          settings.usesLayerInfoFolder = isUsed;
                          settings.layerInfoFolder = Move(path);
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::SetShowsUnusedLayers(bool shows) noexcept {
    const StringView names[] = {"showsUnusedLayers"};
    return Change(names, TerrainToolUnusedTitle,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [shows](TerrainToolSettings& settings) noexcept {
                          const bool isChanged = settings.showsUnusedLayers != shows;
                          settings.showsUnusedLayers = shows;
                          return isChanged;
                      }));
}

Result<void> TerrainToolDocument::SetPath(StringView file, String TerrainToolSettings::* field,
                                          StringView name, StringView title) noexcept {
    // file은 바뀔 필드의 것일 수 있다.
    String path(allocator_);
    if (auto copied = path.TryAssign(file); !copied) {
        return copied;
    }

    const StringView names[] = {name};
    return Change(names, title,
                  Delegate<bool(TerrainToolSettings&)>::CreateLambda(
                      [&path, field](TerrainToolSettings& settings) noexcept {
                          const bool isChanged = !((settings.*field).View() == path.View());
                          settings.*field = Move(path);
                          return isChanged;
                      }));
}

Result<void>
TerrainToolDocument::Change(Span<const StringView> names, StringView title,
                            const Delegate<bool(TerrainToolSettings&)>& apply) noexcept {
    const ObjectAccessContext access = objects_->OwnerAccess();
    const ObjectHandle target = settings_.Handle();
    Guid fields[TerrainToolMaxFields];
    ROCKS_ASSERT(names.Size() <= TerrainToolMaxFields);
    for (usize index = 0; index < names.Size(); ++index) {
        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(*objects_, access, target, names[index], path);
            !parsed) {
            Log::Error(LogTerrainEditor, "The terrain tool setting {Field} was not found: {Error}",
                       names[index], ErrorCodeName(parsed.Error()));
            return Result<void>::Failure(parsed.Error());
        }

        fields[index] = path.View().steps[0].fieldId;
    }

    const auto write = Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
        [this, &access, &apply](ObjectHandle object, uint32) noexcept -> Result<bool> {
            auto borrow = objects_->ResolveForWrite<TerrainToolSettings>(access, object);
            if (!borrow) {
                return Result<bool>::Failure(borrow.Error());
            }

            auto settings = borrow.Value().Get();
            if (!settings) {
                return Result<bool>::Failure(settings.Error());
            }

            return Result<bool>::Success(apply.Execute(*settings.Value()));
        });
    editor::CommandHeader header;
    header.requestId = ++requests_;
    header.document = document_->Id();
    const editor::CommandResult result =
        commands_->EditFields(header, Span<const ObjectHandle>(&target, 1),
                              Span<const Guid>(fields, names.Size()), write, title);
    if (result.IsSuccess()) {
        return Result<void>::Success();
    }

    const ErrorCode error =
        result.error == ErrorCode::None ? ErrorCode::InvalidArgument : result.error;
    Log::Warning(LogTerrainEditor,
                 "The terrain tool settings change \"{Title}\" did not apply: {Status} ({Issue}, "
                 "{Error})",
                 title, editor::CommandStatusName(result.status),
                 editor::CommandIssueName(result.issue), ErrorCodeName(error));
    return Result<void>::Failure(error);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
