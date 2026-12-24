#include "ShellSelfTestAssetRefresh.h"

#include "ShellAssetEditing.h"
#include "ShellAssetEditors.h"
#include "ShellAssets.h"
#include "ShellCapture.h"
#include "ShellMenuBar.h"
#include "ShellPixelChecks.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Platform/Clock.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 복사할 엔진 메시와 복사본을 둘 폴더다.
constexpr StringView AssetRefreshMeshPath = "/Engine/BasicShapes/Cube";
constexpr StringView AssetRefreshCopyDirectory = "/Game/SelfTest/AssetRefresh";
// 바꿀 자리와 옛·새 머티리얼이다(단색 Unlit 빨강·파랑). 둘 다 엔진 기본 머티리얼의 회색과 달라,
// 바뀌는 동안 기본 머티리얼이 잠깐 보이면 두 색 사이를 벗어난 픽셀로 드러난다.
constexpr StringView AssetRefreshMaterialField = "materialSlots[0].material";
constexpr StringView AssetRefreshBeforeMaterial = "/Engine/Editor/Tests/M_AssetRefreshBefore";
constexpr StringView AssetRefreshAfterMaterial = "/Engine/Editor/Tests/M_AssetRefreshAfter";
constexpr StringView AssetRefreshBeforeFileName = "AssetRefreshBefore.ppm";
constexpr StringView AssetRefreshAfterFileName = "AssetRefreshAfter.ppm";
constexpr StringView AssetRefreshStrayFileName = "AssetRefreshStray.ppm";
// 화면이 멎지 않으면 남기는 마지막 두 화면이다.
constexpr StringView AssetRefreshMovingFileNames[] = {"AssetRefreshMoving0.ppm",
                                                      "AssetRefreshMoving1.ppm"};
// 화면이 멎거나 바뀌기를 기다리는 상한(초)이다. 넘으면 실패다. 셰이더를 처음 컴파일하는 시간을
// 넉넉히 덮는다.
constexpr double AssetRefreshWaitSeconds = 300.0;
// 채널 값이 이만큼 넘게 다르면 다른 픽셀이다(TAA·압축 잔물결을 넘는 값).
constexpr int32 AssetRefreshChannelTolerance = 24;
// 물체가 바뀌었다고 볼 최소 픽셀 수다(큐브가 화면에서 차지하는 넓이보다 훨씬 작고 글 한 줄보다
// 크다).
constexpr uint32 AssetRefreshChangedPixels = 4000;
// 멎은 화면에서도 이어진 두 프레임이 이보다 적게는 다를 수 있다(윤곽선 TAA — 큐브 윤곽선 길이쯤).
constexpr uint32 AssetRefreshOutlinePixels = 1000;
// 멎은 뒤 윤곽선이 계속 떨리는지 재는 프레임 수다(기록만 한다). 옛 색의 잔상(TAA)이 사라지기에
// 넉넉해야 하고, 떨림은 끝의 AssetRefreshRestTailFrames에서 본다.
constexpr usize AssetRefreshRestFrames = 128;
constexpr usize AssetRefreshRestTailFrames = 16;
// 바뀌는 동안의 화면 하나에서 옛 색과 새 색 사이를 벗어나도 되는 픽셀의 몫이다(윤곽선 TAA).
constexpr uint32 AssetRefreshStrayDivisor = 20;
// 검사하려고 남기는 서로 다른 중간 화면 수의 상한이다. 바뀜은 한두 프레임에 끝나므로 이만큼
// 다르게 그려지면 화면이 멎지 않은 것이라 실패다.
constexpr usize AssetRefreshMaxFrames = 16;
constexpr usize AssetRefreshPixelBytes = 4;
constexpr usize AssetRefreshColorChannels = 3;

int32 ChannelDistance(uint8 left, uint8 right) noexcept {
    return left > right ? left - right : right - left;
}

// 두 화면에서 색이 다른 픽셀 수다. 크기가 다르면 모든 픽셀이다.
uint32 ChangedPixels(const ShellImage& left, const ShellImage& right) noexcept {
    return CountChangedPixels(left.View(), right.View(), AssetRefreshChannelTolerance);
}

// before에서 after로 바뀌는 픽셀 가운데 frame의 색이 둘 사이를 벗어난 수다. 세 화면은 크기가 같다.
uint32 StrayPixels(const ShellImage& before, const ShellImage& after,
                   const ShellImage& frame) noexcept {
    uint32 stray = 0;
    for (usize at = 0; at + AssetRefreshPixelBytes <= after.rgba.Size();
         at += AssetRefreshPixelBytes) {
        bool changes = false;
        bool outside = false;
        for (usize channel = 0; channel < AssetRefreshColorChannels; ++channel) {
            const uint8 from = before.rgba[at + channel];
            const uint8 to = after.rgba[at + channel];
            const int32 value = frame.rgba[at + channel];
            const int32 low = (from < to ? from : to) - AssetRefreshChannelTolerance;
            const int32 high = (from < to ? to : from) + AssetRefreshChannelTolerance;
            changes = changes || ChannelDistance(from, to) > AssetRefreshChannelTolerance;
            outside = outside || value < low || value > high;
        }

        stray += changes && outside ? 1 : 0;
    }

    return stray;
}

// 기다림의 끝이다(실제 시간 상한 — 끝나는 조건은 화면이 정한다).
class AssetRefreshDeadline {
public:
    bool IsPassed() const noexcept {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start_);
        return elapsed / static_cast<double>(platform::MonotonicTickFrequency()) >
               AssetRefreshWaitSeconds;
    }

private:
    uint64 start_ = platform::MonotonicTicks();
};

// 셸 프레임을 하나만 그리고 찍는다(프레임을 건너뛰면 한 프레임짜리 깜박임을 놓친다).
bool CaptureNextFrame(ui::UiWindowSet& windows, ui::UiWindow& window, ShellImage& image) noexcept {
    if (auto stepped = windows.Step(); !stepped) {
        Log::Error(LogEditorFramework, "The shell frame failed ({Error})",
                   ErrorCodeName(stepped.Error()));
        return false;
    }

    return CaptureShellWindow(windows, window, image);
}

// 이어서 찍은 두 화면이 같고 로드가 남지 않을 때까지 그린 뒤 그 화면을 image에 둔다. 상한을 넘거나
// 찍지 못하면 거짓이다.
bool CaptureSettled(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& window,
                    const ShellSceneRendering& scenes, ShellImage& image) noexcept {
    const AssetRefreshDeadline deadline;
    bool first = true;
    while (!deadline.IsPassed()) {
        ShellImage next(allocator);
        if (!DrawShellFrames(windows) || !CaptureShellWindow(windows, window, next)) {
            return false;
        }

        const bool same = !first && ChangedPixels(image, next) == 0;
        image = Move(next);
        first = false;
        if (same && !scenes.IsContentLoading()) {
            return true;
        }
    }

    return false;
}

// 멎은 뒤에도 윤곽선이 떨리는지 이어진 프레임끼리 다른 픽셀 수로 재어 남긴다. 끝나면 settled는
// 잔상이 사라진 마지막 화면이다.
bool LogRestingChange(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& window,
                      ShellImage& settled) noexcept {
    uint32 highest = 0;
    uint32 tailHighest = 0;
    uint32 changedFrames = 0;
    for (usize i = 0; i < AssetRefreshRestFrames; ++i) {
        ShellImage next(allocator);
        if (!CaptureNextFrame(windows, window, next)) {
            return false;
        }

        const uint32 changed = ChangedPixels(settled, next);
        highest = changed > highest ? changed : highest;
        if (i + AssetRefreshRestTailFrames >= AssetRefreshRestFrames && changed > tailHighest) {
            tailHighest = changed;
        }

        changedFrames += changed != 0 ? 1 : 0;
        settled = Move(next);
    }

    Log::Info(LogEditorFramework,
              "The settled preview changed in {Changed} of {Count} frames (at most {Highest} "
              "pixels, at most {Tail} in the last {TailCount})",
              changedFrames, static_cast<uint64>(AssetRefreshRestFrames), highest, tailHighest,
              static_cast<uint64>(AssetRefreshRestTailFrames));
    return true;
}

// before와 물체의 색이 달라진 첫 화면부터 멎은 화면까지를 frames에 둔다(이어서 같은 화면은 하나만,
// 마지막이 멎은 화면이다). 바뀌지 않거나 멎지 않거나 찍지 못하면 거짓이다.
bool CaptureChange(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& window,
                   const ShellSceneRendering& scenes, const ShellImage& before,
                   Array<ShellImage>& frames) noexcept {
    const AssetRefreshDeadline deadline;
    while (!deadline.IsPassed()) {
        ShellImage next(allocator);
        if (!CaptureNextFrame(windows, window, next)) {
            return false;
        }

        if (frames.IsEmpty()) {
            if (ChangedPixels(before, next) < AssetRefreshChangedPixels) {
                continue;
            }
        } else if (const uint32 changed = ChangedPixels(frames[frames.Size() - 1], next);
                   changed < AssetRefreshOutlinePixels) {
            if (!scenes.IsContentLoading()) {
                frames[frames.Size() - 1] = Move(next);
                return LogRestingChange(allocator, windows, window, frames[frames.Size() - 1]);
            }

            continue;
        }

        if (frames.Size() == AssetRefreshMaxFrames) {
            const ShellImage& last = frames[frames.Size() - 1];
            Log::Error(LogEditorFramework,
                       "The preview kept changing for {Count} frames (the last two differ in "
                       "{Changed} pixels, content loading {Loading})",
                       static_cast<uint64>(frames.Size()), ChangedPixels(last, next),
                       scenes.IsContentLoading());
            // 무엇이 움직였는지 볼 수 있게 두 화면을 남긴다.
            if (!WriteShellCapture(allocator, last, AssetRefreshMovingFileNames[0]) ||
                !WriteShellCapture(allocator, next, AssetRefreshMovingFileNames[1])) {
                Log::Error(LogEditorFramework, "The moving preview frames could not be written");
            }

            return false;
        }

        if (!frames.TryPushBack(Move(next))) {
            return false;
        }
    }

    Log::Error(LogEditorFramework,
               "The preview did not settle in {Seconds} seconds ({Count} changed frames)",
               AssetRefreshWaitSeconds, static_cast<uint64>(frames.Size()));
    return false;
}

// 복사본의 첫 머티리얼 칸을 materialPath의 머티리얼로 바꾸고 창 Save 명령으로 저장한다.
bool ChangeMaterialAndSave(Allocator& allocator, ShellAssets& assets,
                           ShellAssetEditors& assetEditors, AssetId copy,
                           StringView materialPath) noexcept {
    EditorPackageSet& packages = assets.Session().Packages();
    const AssetDocument* document = assetEditors.FindDocument(copy);
    auto path = ParseLogicalPath(allocator, materialPath);
    if (document == nullptr || !path) {
        return false;
    }

    auto material = packages.Open(path.Value());
    if (!material) {
        return false;
    }

    auto mesh = packages.Registry().FindChild(packages.Access(), document->Package(), "");
    auto value = packages.Registry().FindChild(packages.Access(), material.Value(), "");
    PropertyPathBuffer field;
    if (!mesh || !value ||
        !ParsePropertyPath(packages.Registry(), packages.Access(), mesh.Value(),
                           AssetRefreshMaterialField, field)) {
        return false;
    }

    FieldValue reference(allocator);
    reference.kind = ValueKind::ObjectReference;
    reference.reference = value.Value();
    CommandHeader header;
    header.document = document->Id();
    const ObjectHandle targets[] = {mesh.Value()};
    const CommandResult written =
        assetEditors.Editing().Commands().SetProperty(header, targets, field.View(), reference);
    if (written.status != CommandStatus::Success) {
        Log::Error(LogEditorFramework, "The self-test mesh material could not be changed ({Error})",
                   ErrorCodeName(written.error));
        return false;
    }

    const ShellMenuBar* bar = assetEditors.FindMenuBar(copy);
    const ui::CommandList* save =
        bar != nullptr ? bar->FillContext().FindCommands(AssetEditorSaveCommand) : nullptr;
    const bool saved = save != nullptr && save->Execute(AssetEditorSaveCommand);
    const EditorPackageInfo* package = packages.Find(copy);
    return saved && package != nullptr && !package->dirty;
}

// 바뀌는 동안의 화면이 모두 before와 after의 색 사이인지다. 크기가 다른 화면이 있으면 거짓이다.
bool CheckTransition(Allocator& allocator, const ShellImage& before, const ShellImage& after,
                     Span<const ShellImage> frames) noexcept {
    const uint32 difference = ChangedPixels(before, after);
    for (const ShellImage& frame : frames) {
        if (before.rgba.Size() != after.rgba.Size() || frame.rgba.Size() != after.rgba.Size()) {
            Log::Error(LogEditorFramework, "The preview window changed its size during the check");
            return false;
        }

        const uint32 stray = StrayPixels(before, after, frame);
        if (stray > difference / AssetRefreshStrayDivisor) {
            Log::Error(LogEditorFramework,
                       "{Stray} of {Changed} changing pixels have another color (frame {Index} of "
                       "{Count})",
                       stray, difference, static_cast<uint64>(&frame - frames.Data()),
                       static_cast<uint64>(frames.Size()));
            // 어떤 색이 끼었는지 볼 수 있게 그 화면을 남긴다.
            if (!WriteShellCapture(allocator, frame, AssetRefreshStrayFileName)) {
                Log::Error(LogEditorFramework, "The stray preview frame could not be written");
            }

            return false;
        }
    }

    return true;
}

} // namespace

bool RunAssetRefreshSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                             AssetKindRegistry& kinds, ShellAssetEditors& assetEditors,
                             const ShellExtensions& extensions,
                             const ShellSceneRendering& scenes) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Asset refresh self-test check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };

    AssetOperationReport report(allocator);
    auto made = assets.Session().Copy(AssetRefreshMeshPath, AssetRefreshCopyDirectory, report);
    if (!expect(made && !report.id.IsNull(), "the engine cube copies into /Game")) {
        return false;
    }

    const AssetId copy = report.id;
    auto entry = assets.Session().Service().Index().FindById(copy);
    if (!expect(entry.IsOk(), "the cube copy is in the asset index")) {
        return false;
    }

    const TypeId type = entry.Value()->type;
    const bool opened = kinds.Open(type, copy).IsOk() && DrawShellFrames(windows);
    ui::UiWindow* window = assetEditors.FindWindow(copy);
    ui::Element* content = assetEditors.FindContent(copy);
    if (!expect(opened && window != nullptr && content != nullptr,
                "the cube copy opens in the static mesh editor")) {
        return false;
    }

    // 편집기 모듈의 검사가 메시가 처음 보일 때까지 기다린다. 그 검사의 캡처 파일은 엔진 큐브 검사의
    // 것이라 덮어쓰지 않는다.
    const PanelSelfCheckContext context{
        .capture = PanelSelfCheckCapture::CreateLambda([](StringView) noexcept { return true; }),
        .drawFrames = PanelSelfCheckDrawFrames::CreateLambda(
            [&windows]() noexcept { return DrawShellFrames(windows); })};
    ShellImage initial(allocator);
    if (expect(extensions.RunAssetEditorSelfCheck(type, *content, context) &&
                   CaptureSettled(allocator, windows, *window, scenes, initial),
               "the preview shows the cube copy")) {
        // 옛 색부터 저장해 둔다(엔진 기본 머티리얼 → 옛 색).
        Array<ShellImage> toBefore(allocator);
        Array<ShellImage> toAfter(allocator);
        const bool prepared =
            expect(ChangeMaterialAndSave(allocator, assets, assetEditors, copy,
                                         AssetRefreshBeforeMaterial),
                   "the cube copy takes the first test material and saves") &&
            expect(CaptureChange(allocator, windows, *window, scenes, initial, toBefore),
                   "saving the first test material updates the preview without reopening it");
        const bool changed =
            prepared &&
            expect(ChangeMaterialAndSave(allocator, assets, assetEditors, copy,
                                         AssetRefreshAfterMaterial),
                   "the cube copy takes the second test material and saves") &&
            expect(CaptureChange(allocator, windows, *window, scenes, toBefore[toBefore.Size() - 1],
                                 toAfter),
                   "saving the second test material updates the preview without reopening it");
        if (changed) {
            const ShellImage& before = toBefore[toBefore.Size() - 1];
            const ShellImage& after = toAfter[toAfter.Size() - 1];
            expect(WriteShellCapture(allocator, before, AssetRefreshBeforeFileName) &&
                       WriteShellCapture(allocator, after, AssetRefreshAfterFileName),
                   "the preview captures are written");
            expect(CheckTransition(allocator, before, after, toAfter.View()),
                   "the preview shows only the old or the new material while it updates");
        }
    }

    expect(assetEditors.Close(copy).IsOk() && DrawShellFrames(windows) &&
               assetEditors.FindWindow(copy) == nullptr,
           "the cube copy window closes");
    return passed;
}

} // namespace rocks::editor
