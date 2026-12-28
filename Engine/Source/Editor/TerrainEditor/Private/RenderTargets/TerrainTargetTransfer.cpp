// 지형과 render target 사이의 주고받기(Docs/Design/Terrain 17.7절).
#include "TerrainTargetTransfer.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Commandlets/TerrainCommandReport.h"
#include "../Commandlets/TerrainCommandTarget.h"
#include "../Import/TerrainFileLayer.h"
#include "../Import/TerrainFileTransfer.h"
#include "../Import/TerrainMergeFinish.h"
#include "../Import/TerrainWeightImport.h"
#include "../Mode/TerrainEditBlock.h"
#include "../Mode/TerrainEditText.h"
#include "../Mode/TerrainLayerBlock.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTarget.h"
#include "TerrainTargetImage.h"
#include "TerrainTargetPixels.h"
#include "TerrainTargetStore.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/TextureDimension.h>
#include <Localization/Text.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainImageReader.h>
#include <TerrainTools/World/TerrainImportPlacement.h>
#include <World/World.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>
#include <WorldIntegration/Textures/TerrainTargetFormats.h>

namespace rocks {

namespace {

// 지형 밖의 색이다(UE의 지우기 — LandscapeEdit.cpp).
inline constexpr LinearColor OutsideTerrainColor(0.0f, 0.0f, 0.0f, 1.0f);

constexpr Result<int32> Passed() noexcept {
    return Result<int32>::Success(TerrainCommandReport::Success);
}

bool IsPassed(const Result<int32>& reported) noexcept {
    return reported && reported.Value() == TerrainCommandReport::Success;
}

TerrainFileSize SizeOf(const RenderTargetWriteTarget& target) noexcept {
    return {.width = static_cast<int32>(target.width), .height = static_cast<int32>(target.height)};
}

// 지형과 render target이 함께 덮는 크기다.
TerrainFileSize OverlapOf(const TerrainFileSize& target, const IntRect& extent) noexcept {
    const IntVec2 terrain = extent.Size();
    return {.width = math::Min(target.width, terrain.x),
            .height = math::Min(target.height, terrain.y)};
}

// layerInfo가 tool 지형의 칠 layer(구멍 포함)인지다.
Result<bool> HasPaintLayer(const TerrainToolTarget& tool, const AssetId& layerInfo) noexcept {
    Array<TerrainFileLayer> layers(TerrainAllocator());
    if (auto collected = CollectTerrainFileLayers(tool, layers); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    for (const TerrainFileLayer& layer : layers) {
        if (layer.layerInfo == layerInfo) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

} // namespace

TerrainTargetTransfer::TerrainTargetTransfer(TerrainEditorWorldService& service,
                                             TerrainTargetStore& store,
                                             const CommandletOutput& output) noexcept
    : service_(service), store_(store), output_(output) {
}

TerrainTargetTransfer::~TerrainTargetTransfer() {
    Detach();
}

Result<void> TerrainTargetTransfer::Start(TerrainTargetRequest&& request) noexcept {
    if (IsBusy()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    request_ = Move(request);
    step_ = Step::Requested;
    return Result<void>::Success();
}

void TerrainTargetTransfer::Update(const Scene& scene) noexcept {
    const TerrainCommandReport report(TerrainAllocator(), output_,
                                      TerrainTargetCommandName(request_.operation));
    // 기다릴 것이 없는 단계는 이어서 한다.
    while (IsBusy()) {
        const Step before = step_;
        const Result<int32> reported = Advance(report, scene);
        if (!reported) {
            Log::Error(LogTerrainEditor, "{Command} stopped: {Error}", report.Command(),
                       ErrorCodeName(reported.Error()));
        }

        if (!IsPassed(reported) || step_ == Step::Finished) {
            End();
        } else if (step_ == before) {
            return;
        }
    }
}

void TerrainTargetTransfer::Detach() noexcept {
    if (IsBusy()) {
        const TerrainCommandReport report(TerrainAllocator(), output_,
                                          TerrainTargetCommandName(request_.operation));
        const Result<int32> reported =
            report.Failed("stopped because the editor is closing the project");
        if (!reported) {
            Log::Error(LogTerrainEditor, "{Command} stopped: {Error}", report.Command(),
                       ErrorCodeName(reported.Error()));
        }

        End();
    }

    for (const AssetId& target : held_) {
        store_.Release(target);
    }

    held_.Clear();
}

Result<int32> TerrainTargetTransfer::Advance(const TerrainCommandReport& report,
                                             const Scene& scene) noexcept {
    if (auto checked = CheckScene(report, scene); !IsPassed(checked)) {
        return checked;
    }

    switch (step_) {
    case Step::Requested:
        return Begin(report, scene);
    case Step::Loading:
        return Prepare(report, scene);
    case Step::Reading:
        return Receive(report);
    case Step::Applying:
        return Apply(report, scene);
    case Step::Idle:
    case Step::Finished:
        break;
    }

    return Passed();
}

Result<int32> TerrainTargetTransfer::CheckScene(const TerrainCommandReport& report,
                                                const Scene& scene) const noexcept {
    const bool isOpen = scene.levels != nullptr && scene.levels->IsOpen();
    if (step_ != Step::Requested && (!isOpen || scene.levels->Generation() != generation_)) {
        return report.Failed("the level was closed before it finished");
    }

    if (!isOpen) {
        return report.Failed("no level is open");
    }

    if (scene.isTryout) {
        return report.Failed("it cannot run during Tryout");
    }

    if (IsImport() && scene.levels->IsReadOnly()) {
        return report.Failed("the level is read-only");
    }

    return store_.IsReady()
               ? Passed()
               : report.Failed("render targets need the scene renderer, which is not running; show "
                               "the level in a viewport first");
}

Result<int32> TerrainTargetTransfer::Begin(const TerrainCommandReport& report,
                                           const Scene& scene) noexcept {
    if (scene.assets == nullptr) {
        return report.Failed("no project is open");
    }

    if (auto found = FindTarget(report, *scene.assets); !IsPassed(found)) {
        return found;
    }

    if (auto chosen = ChooseTerrain(report, *scene.levels); !IsPassed(chosen)) {
        return chosen;
    }

    if (auto acquired = store_.Acquire(target_); !acquired) {
        return report.Failed("{} could not be loaded ({})", request_.target.View(),
                             ErrorCodeName(acquired.Error()));
    }

    isAcquired_ = true;
    generation_ = scene.levels->Generation();
    step_ = Step::Loading;
    return Passed();
}

Result<int32> TerrainTargetTransfer::FindTarget(const TerrainCommandReport& report,
                                                editor::EditorAssetSession& assets) noexcept {
    const auto path = ParseLogicalPath(TerrainAllocator(), request_.target.View());
    if (!path) {
        return path.Error() == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(path.Error())
                   : report.Failed("'{}' is not an asset path like /Game/Textures/RT_Height",
                                   request_.target.View());
    }

    const auto entry = assets.Service().FindEntry(path.Value());
    if (!entry) {
        return entry.Error() == ErrorCode::NotFound
                   ? report.Failed("there is no asset at {}", request_.target.View())
                   : report.Failed("{} could not be found ({})", request_.target.View(),
                                   ErrorCodeName(entry.Error()));
    }

    target_ = entry.Value()->id;
    return Passed();
}

Result<int32> TerrainTargetTransfer::ChooseTerrain(const TerrainCommandReport& report,
                                                   editor::EditorLevelSession& levels) noexcept {
    TerrainCommandTarget target(*levels.GetWorld(), service_, levels.Document()->History());
    auto chosen = target.Choose(report, request_.terrain.View(), request_.layer.View());
    if (IsPassed(chosen) && IsWeights()) {
        chosen = target.FindPaintLayer(report, request_.paint.View(), paintLayer_);
    }

    if (!IsPassed(chosen)) {
        return chosen;
    }

    auto named = terrainName_.TryAssign(target.TerrainName());
    if (named) {
        named = layerName_.TryAssign(target.LayerName());
    }

    if (!named) {
        return Result<int32>::Failure(named.Error());
    }

    terrainGuid_ = target.Tool().TerrainGuid();
    layerGuid_ = target.Tool().EditLayer();
    isMerged_ = !IsImport() && request_.layer.IsEmpty();
    IntRect extent;
    return CheckTerrain(report, target.Tool(), extent);
}

Result<int32> TerrainTargetTransfer::Prepare(const TerrainCommandReport& report,
                                             const Scene& scene) noexcept {
    const auto target = store_.Describe(target_);
    if (!target) {
        switch (target.Error()) {
        case ErrorCode::NotReady:
            // 다음 프레임에 다시 본다.
            return Passed();
        case ErrorCode::TypeMismatch:
            return report.Failed("{} is not a render target", request_.target.View());
        default:
            return report.Failed("{} cannot be used ({})", request_.target.View(),
                                 ErrorCodeName(target.Error()));
        }
    }

    if (auto checked = CheckTarget(report, target.Value()); !IsPassed(checked)) {
        return checked;
    }

    TerrainToolTarget tool(*scene.levels->GetWorld(), service_,
                           scene.levels->Document()->History());
    tool.SetTerrain(terrainGuid_);
    tool.SetEditLayer(layerGuid_);
    IntRect extent;
    if (auto checked = CheckTerrain(report, tool, extent); !IsPassed(checked)) {
        return checked;
    }

    if (!IsImport()) {
        if (isMerged_ && scene.levels->Document()->History().IsOpen()) {
            // 붓을 누르고 있거나 값을 끄는 중에는 병합을 끝낼 수 없다. 끝나면 내보낸다.
            return Passed();
        }

        return Export(report, tool, extent, target.Value());
    }

    if (!target.Value().isWritten) {
        return report.Failed("nothing has been written to {} since it was loaded; nothing was "
                             "imported",
                             request_.target.View());
    }

    if (auto checked = CheckWeightSize(report, SizeOf(target.Value()), extent);
        !IsPassed(checked)) {
        return checked;
    }

    const auto number = store_.Read(target_);
    if (!number) {
        return report.Failed("{} could not be read ({})", request_.target.View(),
                             ErrorCodeName(number.Error()));
    }

    readNumber_ = number.Value();
    step_ = Step::Reading;
    return Passed();
}

Result<int32>
TerrainTargetTransfer::CheckTarget(const TerrainCommandReport& report,
                                   const RenderTargetWriteTarget& target) const noexcept {
    if (target.dimension != graphics::TextureDimension::Texture2D || target.slices != 1 ||
        target.depth != 1) {
        return report.Failed("{} is not a single 2D render target", request_.target.View());
    }

    const StringView format(graphics::PixelFormatName(target.format));
    if (IsWeights()) {
        const bool isSupported = IsImport() ? CanImportTerrainWeights(target.format)
                                            : CanExportTerrainWeights(target.format);
        return isSupported ? Passed()
                           : report.Failed("weights cannot be stored in the format {} of {}",
                                           format, request_.target.View());
    }

    if (CanHoldTerrainHeights(target.format, request_.channels)) {
        return Passed();
    }

    return CanHoldTerrainHeights(target.format, TerrainHeightChannels::RedGreen)
               ? report.Failed("heights do not fit into one channel of the format {} of {}; leave "
                               "out --red-only",
                               format, request_.target.View())
               : report.Failed("heights cannot be stored in the format {} of {}; use RGBA8, "
                               "RGBA16Float, RGBA32Float or R32Float",
                               format, request_.target.View());
}

Result<int32> TerrainTargetTransfer::CheckTerrain(const TerrainCommandReport& report,
                                                  const TerrainToolTarget& tool,
                                                  IntRect& extent) const noexcept {
    if (!tool.HasOwner()) {
        return report.Failed("the terrain '{}' is no longer in the level", terrainName_.View());
    }

    if (!isMerged_ && tool.EditLayer() != layerGuid_) {
        return report.Failed("the terrain '{}' no longer has the edit layer '{}'",
                             terrainName_.View(), layerName_.View());
    }

    if (IsImport()) {
        if (const TerrainEditBlock block = TerrainLayerBlock(tool);
            block != TerrainEditBlock::None) {
            return report.FailedText(TerrainEditBlockText(block));
        }
    }

    if (IsWeights()) {
        const auto hasLayer = HasPaintLayer(tool, paintLayer_);
        if (!hasLayer) {
            return Result<int32>::Failure(hasLayer.Error());
        }

        if (!hasLayer.Value()) {
            return report.Failed("the terrain '{}' no longer has the paint layer '{}'",
                                 terrainName_.View(), request_.paint.View());
        }
    }

    const Optional<TerrainBrushSpace> space =
        TerrainBrushSpace::Of(*tool.Subsystem(), tool.TerrainGuid());
    if (!space) {
        return report.Failed("the terrain '{}' has no component", terrainName_.View());
    }

    extent = space->extent;
    return Passed();
}

Result<int32> TerrainTargetTransfer::CheckWeightSize(const TerrainCommandReport& report,
                                                     const TerrainFileSize& target,
                                                     const IntRect& extent) const noexcept {
    const IntVec2 terrain = extent.Size();
    return !IsWeights() || (target.width >= terrain.x && target.height >= terrain.y)
               ? Passed()
               : report.Failed("{} ({} x {}) is smaller than the terrain '{}' ({} x {})",
                               request_.target.View(), target.width, target.height,
                               terrainName_.View(), terrain.x, terrain.y);
}

Result<int32> TerrainTargetTransfer::Export(const TerrainCommandReport& report,
                                            TerrainToolTarget& tool, const IntRect& extent,
                                            const RenderTargetWriteTarget& target) noexcept {
    if (isMerged_ && !FinishTerrainMerge(tool)) {
        return report.Failed("the edit layers of '{}' could not be merged; nothing was exported",
                             terrainName_.View());
    }

    const TerrainFileSize targetSize = SizeOf(target);
    const TerrainFileSize size = OverlapOf(targetSize, extent);
    const IntRect vertices(extent.min, extent.min + IntVec2(size.width, size.height));
    Array<uint8> bytes(TerrainAllocator());
    // 쓴 뒤에는 실패하지 않게 잡을 자리를 먼저 만든다.
    auto written = held_.TryEnsureCapacity(held_.Size() + 1);
    if (written) {
        written = EncodeTerrain(tool, vertices, target, bytes);
    }

    if (written) {
        written = WriteTarget(size, bytes.View());
    }

    if (!written) {
        return report.Failed("'{}' could not be exported to {} ({})", terrainName_.View(),
                             request_.target.View(), ErrorCodeName(written.Error()));
    }

    Hold();
    step_ = Step::Finished;
    const IntVec2 terrain = extent.Size();
    if (size.width < terrain.x || size.height < terrain.y) {
        if (auto printed = report.Line(CommandletStream::Error,
                                       "{} ({} x {}) is smaller than the terrain '{}' ({} x {}); "
                                       "the rest of the terrain was left out",
                                       request_.target.View(), targetSize.width, targetSize.height,
                                       terrainName_.View(), terrain.x, terrain.y);
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }
    }

    if (!IsWeights() && RoundsTerrainHeights(target.format, request_.channels)) {
        if (auto printed = report.Line(CommandletStream::Error,
                                       "the format {} rounds heights above 2048; leave out "
                                       "--red-only or use R32Float to keep them",
                                       StringView(graphics::PixelFormatName(target.format)));
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }
    }

    return report.Done("exported {} x {} vertices of '{}' to {}", size.width, size.height,
                       terrainName_.View(), request_.target.View());
}

Result<void> TerrainTargetTransfer::EncodeTerrain(TerrainToolTarget& tool, const IntRect& vertices,
                                                  const RenderTargetWriteTarget& target,
                                                  Array<uint8>& bytes) const noexcept {
    auto reader =
        TerrainImageReader::Open(tool.GetWorld(), terrainGuid_, isMerged_ ? nullptr : &layerGuid_);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (IsWeights()) {
        TerrainWeightImage weights;
        auto read = reader.Value().ReadWeights(paintLayer_, vertices, weights);
        return read ? EncodeTerrainWeights(weights, target.format, bytes) : Move(read);
    }

    TerrainHeightImage heights;
    auto read = reader.Value().ReadHeights(vertices, heights);
    return read ? EncodeTerrainHeights(heights, target.format, request_.channels, bytes)
                : Move(read);
}

Result<void> TerrainTargetTransfer::WriteTarget(const TerrainFileSize& size,
                                                Span<const uint8> bytes) noexcept {
    auto written = store_.Clear(target_, OutsideTerrainColor);
    if (written) {
        written =
            store_.Upload(target_, size, bytes.Size() / static_cast<usize>(size.height), bytes);
    }

    // 올리지 못했어도 지운 것은 알린다.
    auto finished = store_.Finish(target_);
    return written ? Move(finished) : Move(written);
}

Result<int32> TerrainTargetTransfer::Receive(const TerrainCommandReport& report) noexcept {
    auto read = store_.Take(*readNumber_);
    if (!read) {
        if (read.Error() == ErrorCode::NotReady) {
            return Passed();
        }

        // 끝난 요청이라 취소할 것이 없다.
        readNumber_.Reset();
        return report.Failed("{} could not be read ({})", request_.target.View(),
                             ErrorCodeName(read.Error()));
    }

    readNumber_.Reset();
    read_ = Move(read.Value());
    step_ = Step::Applying;
    return Passed();
}

Result<int32> TerrainTargetTransfer::Apply(const TerrainCommandReport& report,
                                           const Scene& scene) noexcept {
    editor::TransactionHistory& history = scene.levels->Document()->History();
    if (history.IsOpen()) {
        // 붓을 누르고 있거나 값을 끄는 중이다. 끝나면 넣는다.
        return Passed();
    }

    TerrainToolTarget tool(*scene.levels->GetWorld(), service_, history);
    tool.SetTerrain(terrainGuid_);
    tool.SetEditLayer(layerGuid_);
    IntRect extent;
    if (auto checked = CheckTerrain(report, tool, extent); !IsPassed(checked)) {
        return checked;
    }

    step_ = Step::Finished;
    return Import(report, tool, extent);
}

Result<int32> TerrainTargetTransfer::Import(const TerrainCommandReport& report,
                                            TerrainToolTarget& tool,
                                            const IntRect& extent) noexcept {
    const TerrainTargetImage source{.format = read_.format,
                                    .size = {.width = static_cast<int32>(read_.width),
                                             .height = static_cast<int32>(read_.height)},
                                    .bytes = read_.pixels.View()};
    // 읽는 동안 지형이 커졌을 수 있다.
    if (auto checked = CheckWeightSize(report, source.size, extent); !IsPassed(checked)) {
        return checked;
    }

    const TerrainFileSize size = OverlapOf(source.size, extent);
    TerrainHeightImage heights;
    TerrainWeightImage weights;
    const auto reading = IsWeights()
                             ? DecodeTerrainWeights(source, size, weights)
                             : DecodeTerrainHeights(source, size, request_.channels, heights);
    if (!reading) {
        return report.Failed("the values of {} could not be read ({})", request_.target.View(),
                             ErrorCodeName(reading.Error()));
    }

    if (const Optional<IntVec2>& invalid = reading.Value().invalid) {
        return report.Failed("the value at ({}, {}) of {} is not a number; nothing was imported",
                             invalid->x, invalid->y, request_.target.View());
    }

    if (reading.Value().clamped > 0) {
        if (auto printed = report.Line(CommandletStream::Error,
                                       "{} values of {} were out of range and changed to the "
                                       "nearest value",
                                       reading.Value().clamped, request_.target.View());
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }
    }

    const TerrainWeightImport painted[] = {{.layerInfo = paintLayer_, .image = &weights}};
    const TerrainImportPlacement placement{.transform = TerrainImportTransform::Original,
                                           .position = extent.min};
    const auto changed = ApplyTerrainImport(tool, IsWeights() ? nullptr : &heights,
                                            IsWeights() ? Span<const TerrainWeightImport>(painted)
                                                        : Span<const TerrainWeightImport>(),
                                            placement);
    if (!changed) {
        return report.Failed("{} could not be imported ({}); the terrain did not change",
                             request_.target.View(), ErrorCodeName(changed.Error()));
    }

    return changed.Value().IsEmpty()
               ? report.Done("the layer '{}' of '{}' already has the values of {}",
                             layerName_.View(), terrainName_.View(), request_.target.View())
               : report.Done("imported {} x {} vertices from {} into the layer '{}' of '{}'",
                             size.width, size.height, request_.target.View(), layerName_.View(),
                             terrainName_.View());
}

void TerrainTargetTransfer::Hold() noexcept {
    for (const AssetId& held : held_) {
        if (held == target_) {
            // End가 이번 것을 놓는다.
            return;
        }
    }

    // Export가 자리를 만들어 두었다.
    if (held_.TryPushBack(target_)) {
        isAcquired_ = false;
    }
}

void TerrainTargetTransfer::End() noexcept {
    if (readNumber_) {
        store_.Cancel(*readNumber_);
        readNumber_.Reset();
    }

    if (isAcquired_) {
        store_.Release(target_);
        isAcquired_ = false;
    }

    read_ = {};
    request_ = {};
    step_ = Step::Idle;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
