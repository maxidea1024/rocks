#include "ShellSelfTestCurves.h"

#include "ShellAssetEditors.h"
#include "ShellAssets.h"
#include "ShellCapture.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <ToolElements/Curves/CurveView.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Application/Application.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

constexpr StringView CurveAssetType = "AttenuationSettings";
constexpr StringView CurveAssetPath = "/Game/SelfTest/CurveCell/AT_CurveCell";
constexpr StringView CurveModelField = "model";
constexpr StringView CurveField = "customDistanceCurve";
constexpr StringView CurveCellFileName = "CurveValueCell.ppm";
constexpr StringView CurveWindowFileName = "CurveValueWindow.ppm";
// SoundDistanceModel::Custom이다. 셸은 오디오 모듈을 모른다.
constexpr int64 CustomDistanceModel = 5;

// 넣는 키의 시간과 값이다.
struct CurveSample {
    double time = 0;
    double value = 0;
};

constexpr CurveSample CurveSamples[] = {{0.0, 1.0}, {0.4, 0.3}, {1.0, 0.0}};

// root 아래에서 처음 만나는 T다(자기부터 깊이 우선). 없으면 null이다.
template <class T>
T* FindCurveElement(ui::Element* root) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* self = ui::ElementCast<T>(root)) {
        return self;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* found = FindCurveElement<T>(root->ChildAt(index))) {
            return found;
        }
    }

    return nullptr;
}

// key와 그 아래에서 필드 이름이 field인 첫 줄이다(깊이 우선). 없으면 0이다.
uint64 FindCurveRow(ui::PropertyGridSource& source, uint64 key, StringView field) noexcept {
    ui::PropertyGridItem item;
    if (source.Describe(key, item) && item.internalName == field) {
        return key;
    }

    for (uint32 index = 0; index < source.ChildCount(key); ++index) {
        if (const uint64 found = FindCurveRow(source, source.ChildKey(key, index), field)) {
            return found;
        }
    }

    return 0;
}

// 감쇠 함수를 사용자 곡선으로 바꾼다. 그래야 곡선 행이 보인다.
Result<void> UseCustomCurve(Allocator& allocator, const AssetCreateInitArgs& args) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    const ObjectAccessContext access = args.packages.Access();
    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(registry, access, args.object, CurveModelField, path);
        !parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    // 열거형의 타입은 읽은 값에서 얻는다.
    FieldValue value(allocator);
    if (auto read = PathRead(registry, access, args.object, path.View(), value); !read) {
        return Result<void>::Failure(read.Error());
    }

    value.signedInteger = CustomDistanceModel;
    auto written = PathWrite(registry, access, args.object, path.View(), value);
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

} // namespace

bool RunCurveCellSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                          AssetKindRegistry& kinds, ShellAssetEditors& assetEditors) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Curve cell self-test check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const auto capture = [&](ui::UiWindow& window, StringView fileName) noexcept {
        ShellImage image(allocator);
        return CaptureShellWindow(windows, window, image) &&
               WriteShellCapture(allocator, image, fileName);
    };

    EditorAssetSession& session = assets.Session();
    auto lease = assets.Types().AcquireByToolName(
        Span<const char>(CurveAssetType.Data(), CurveAssetType.ByteCount()));
    const TypeId type = lease ? lease.Value().Schema().id : TypeId{};
    AssetOperationReport report(allocator);
    const bool made = static_cast<bool>(
        session.CreateAsset(CurveAssetPath, type,
                            AssetCreateInitializer::CreateLambda(
                                [&allocator](const AssetCreateInitArgs& args) noexcept {
                                    return UseCustomCurve(allocator, args);
                                }),
                            report));
    if (!expect(made, "an attenuation asset with a custom curve is created") ||
        !expect(kinds.Open(type, report.id).IsOk() && DrawShellFrames(windows),
                "the attenuation asset opens")) {
        return false;
    }

    // 창을 닫을 때 저장을 묻지 않게 한다. 어느 길로 끝나도 부른다.
    const auto close = [&]() noexcept {
        (void)session.Packages().SetDirty(report.id, false);
        expect(assetEditors.Close(report.id).IsOk() && DrawShellFrames(windows),
               "the attenuation window closes");
        if (session.Packages().Find(report.id) != nullptr) {
            (void)session.Packages().SetDirty(report.id, false);
        }
    };

    ui::UiWindow* const window = assetEditors.FindWindow(report.id);
    auto* grid = FindCurveElement<ui::PropertyGrid>(assetEditors.FindContent(report.id));
    uint64 row = 0;
    for (uint32 index = 0; grid != nullptr && row == 0 && index < grid->Source().RootCount();
         ++index) {
        row = FindCurveRow(grid->Source(), grid->Source().RootKey(index), CurveField);
    }

    // 강조 표시는 화면에 남기지 않는다.
    const bool shown = row != 0 && grid->HighlightItem(row) && DrawShellFrames(windows) &&
                       grid->HighlightItem(0) && DrawShellFrames(windows);
    auto* view = shown ? FindCurveElement<ui::CurveView>(grid->RowElement(row)) : nullptr;
    if (!expect(window != nullptr && view != nullptr && view->CurveCount() == 1,
                "the custom curve row shows its curve")) {
        close();
        return false;
    }

    bool added = true;
    for (const CurveSample& sample : CurveSamples) {
        view->SetCurrentTime(sample.time);
        added = added && view->AddKeysAtCurrentTime() && view->SetSelectedValue(sample.value) &&
                DrawShellFrames(windows);
        // 편집 뒤 디테일이 행을 다시 만들 수 있다.
        view = FindCurveElement<ui::CurveView>(grid->RowElement(row));
        added = added && view != nullptr;
        if (!added) {
            break;
        }
    }

    if (!expect(added && view->SelectAll() &&
                    view->Selection().KeyCount() == sizeof(CurveSamples) / sizeof(CurveSample),
                "keys are added to the curve in the details")) {
        close();
        return false;
    }

    view->ClearSelection();
    view->FitAll();
    expect(DrawShellFrames(windows) && capture(*window, CurveCellFileName),
           "the curve cell is captured");

    // 곡선을 두 번 누르면 떨어진 창이 열린다.
    Array<ui::UiWindow*> before(allocator);
    Array<ui::UiWindow*> after(allocator);
    auto bounds = view->GetGeometry().WindowBounds();
    bool pressed = bounds && windows.CollectWindows(before);
    constexpr ui::PointerEventType Steps[] = {ui::PointerEventType::Down, ui::PointerEventType::Up,
                                              ui::PointerEventType::Down, ui::PointerEventType::Up};
    for (usize step = 0; pressed && step < sizeof(Steps) / sizeof(Steps[0]); ++step) {
        ui::PointerEvent event{.type = Steps[step], .position = bounds.Value().Center()};
        event.clickCount = step < 2 ? 1 : 2;
        pressed = static_cast<bool>(window->App().RoutePointer(event));
    }

    ui::UiWindow* opened = nullptr;
    if (pressed && DrawShellFrames(windows) && windows.CollectWindows(after)) {
        for (ui::UiWindow* candidate : after) {
            opened = before.Contains(candidate) ? opened : candidate;
        }
    }

    expect(opened != nullptr && capture(*opened, CurveWindowFileName),
           "a double click opens the curve in its own window");
    close();
    after.Clear();
    expect(windows.CollectWindows(after).IsOk() && after.Size() + 1 == before.Size(),
           "the curve window closes with the asset window");
    return passed;
}

} // namespace rocks::editor
