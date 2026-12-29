#pragma once

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/CurveCell.h"
#include "../Private/CurveCellRegistration.h"
#include "../Private/ExternalCurveCell.h"
#include "FakeChildWindows.h"

#include <Core/Math/MathUtility.h>
#include <CurveAssets/CurveAssetsModule.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <CurveAssetsTestFixtures/CurveSourceHolder.generated.h>
#include <CurveAssetsTestFixtures/CurveSourceHolder.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Curves/CurveView.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 곡선 칸 시험들이 함께 쓰는 장면이다(Docs/Design/RocksStrata 29.8절 ST6d23).
namespace rocks::curve_cell_test {

using asset_test::AssetEnv;
using asset_test::FixedId;
using curve_fixture::CurveSourceHolder;
using editor::CurveCell;
using editor::ExternalCurveCell;
using editor::InspectorView;
using editor_session_test::SessionScene;
using editor_set_test::RepresentativeOf;

inline constexpr uint64 HolderId = 8301;
inline constexpr uint64 RampId = 8302;
inline constexpr Vec2 ViewArea{900, 1200};
inline constexpr float ViewScale = 1.0f;
inline constexpr usize Middle = 1;
inline constexpr usize FloatCell = 0;
inline constexpr usize VectorCell = 1;
inline constexpr usize ColorCell = 2;
inline constexpr StringView FloatRow = "CurveSourceHolder/Curves/floatSource";
inline constexpr StringView ColorRow = "CurveSourceHolder/Curves/colorSource";

inline bool Near(double value, double expected, double tolerance = 1e-3) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

// (0, 0) (0.5, middle) (1, 1)로 채운다.
inline bool FillKeys(TangentCurve& curve, float middle) noexcept {
    const TangentCurveKey keys[] = {{.time = 0.0f, .value = 0.0f, .interp = CurveInterp::Linear},
                                    {.time = 0.5f, .value = middle, .interp = CurveInterp::Linear},
                                    {.time = 1.0f, .value = 1.0f, .interp = CurveInterp::Linear}};
    return curve.TrySetKeys(keys).IsOk();
}

// 시험용 곡선 객체 모듈(CurveAssetsTestFixtures)의 타입을 modules에 등록한다. 실패하면 거짓이다.
bool RegisterCurveFixtureTypes(ModuleRegistration& modules) noexcept;

// 곡선 원천 셋을 가진 에셋 하나를 Inspector로 보는 장면이다. 곡선 에셋(Ramp)도 하나 있다.
// 소멸: 화면 → 편집 기반 → 명령 → 문서 표 → 세션.
struct CurveCellScene {
    CurveCellScene(const char* projectTag, const char* engineTag) noexcept
        : allocator(env.allocator), assets(env, projectTag, engineTag), documents(allocator),
          commands(allocator, documents), editors(allocator), app(allocator) {
        ready = env.Ready() && RegisterCurveAssetsTypes(env.modules).IsOk() &&
                RegisterCurveFixtureTypes(env.modules) && assets.Prepare(env, nullptr) &&
                assets.Open(env) &&
                Create("/Game/Holder", GeneratedType<CurveSourceHolder>::Id(), HolderId) &&
                Create("/Game/Ramp", GeneratedType<FloatCurveAsset>::Id(), RampId);
        if (!ready) {
            return;
        }

        holder = RepresentativeOf(Packages(), HolderId);
        ramp = RepresentativeOf(Packages(), RampId);
        auto made =
            UniquePtr<editor::AssetEditing>::TryMake(allocator, allocator, Packages(), documents);
        auto madeShaper =
            SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        auto madeWindows = SharedPtr<FakeChildWindows>::TryMake(allocator, allocator);
        ready = made && madeShaper && madeWindows &&
                app.SetChildWindowService(madeWindows.Value()).IsOk() &&
                made.Value()->Start().IsOk() &&
                editor::RegisterDefaultValueEditors(editors).IsOk() &&
                editor::RegisterCurveCells(editors).IsOk();
        if (!ready) {
            return;
        }

        editing = Move(made.Value());
        shaper = madeShaper.Value();
        windows = madeWindows.Value();
        auto opened = editing->OpenDocument(FixedId(HolderId));
        ready = opened.IsOk();
        document = ready ? opened.Value() : nullptr;
    }

    ~CurveCellScene() {
        Close();
        editing.Reset();
    }

    // 화면을 닫는다. 화면이 가리키는 것을 시험이 지역 변수로 가졌으면 그것보다 먼저 부른다.
    void Close() noexcept {
        app.SetRoot({});
        host.Reset();
        view.Reset();
    }

    EditorPackageSet& Packages() noexcept {
        return assets.session.Packages();
    }

    bool Create(StringView text, TypeId type, uint64 id) noexcept {
        auto path = ParseLogicalPath(allocator, text);
        return path && Packages().Create(path.Value(), type, FixedId(id)).IsOk();
    }

    // 저장한다. 에셋 편집기를 여는 길은 저장된 에셋의 색인에서 찾는다.
    bool Save(uint64 id) noexcept {
        auto scope = assets.session.BeginWrite();
        return scope &&
               Packages().Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{}).IsOk();
    }

    // 문서를 거치지 않고 객체를 고친다(열기 전의 준비와 다른 문서의 편집).
    template <class T, class Fill>
    bool Edit(ObjectHandle object, const Fill& fill) noexcept {
        auto writable = Packages().Registry().ResolveForWrite<T>(Packages().Access(), object);
        auto value = writable ? writable.Value().Get() : Result<T*>::Failure(writable.Error());
        return value && fill(*value.Value());
    }

    bool SetMiddle(float middle) noexcept {
        return Edit<CurveSourceHolder>(holder, [middle](CurveSourceHolder& value) noexcept {
            return FillKeys(value.floatSource.curve, middle);
        });
    }

    bool SetRamp(float middle) noexcept {
        return Edit<FloatCurveAsset>(ramp, [middle](FloatCurveAsset& value) noexcept {
            return FillKeys(value.MutableChannel(0), middle);
        });
    }

    // Inspector를 연다. objects가 비면 holder 하나다.
    bool Open(Span<const ObjectHandle> objects = {}, bool writes = true,
              bool withAssets = true) noexcept {
        Close();
        auto made = SharedPtr<InspectorView>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper), ui::Platform{});
        if (!made) {
            return false;
        }

        view = made.Value();
        if (withAssets) {
            view->SetAssetContext({.assets = &assets.session});
        }

        if (!view->Initialize({.editors = &editors})) {
            return false;
        }

        targets[0] = holder;
        shown = {.document = document,
                 .commands = writes ? &commands : nullptr,
                 .objects = objects.IsEmpty() ? Span<const ObjectHandle>(targets) : objects};
        if (!view->SetTargets(shown)) {
            return false;
        }

        // 셸처럼 부모 아래에 둔다. 부모가 없으면 Inspector가 다시 읽기를 다음 프레임으로 미루지
        // 못하고, 메뉴와 색 고르기가 붙을 층도 없다.
        auto layer = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!layer || !layer.Value()->TryAddChild(view)) {
            return false;
        }

        host = layer.Value();
        app.SetRoot(host);
        return Step() && Step();
    }

    // 셸 프레임 하나다. 화면의 타이머도 돈다.
    bool Step() noexcept {
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(ViewArea, {}), ViewScale).IsOk();
    }

    // 화면 위의 at번째 곡선 칸이다(행 차례).
    CurveCell* Cell(usize at) noexcept {
        usize left = at;
        return Find<CurveCell>(view.Get(), left);
    }

    // 화면 위의 at번째 External Curve 칸이다.
    ExternalCurveCell* External(usize at) noexcept {
        usize left = at;
        return Find<ExternalCurveCell>(view.Get(), left);
    }

    template <class T>
    static T* Find(ui::Element* element, usize& left) noexcept {
        if (element == nullptr) {
            return nullptr;
        }

        if (auto* cell = ui::ElementCast<T>(element)) {
            return left-- == 0 ? cell : nullptr;
        }

        for (usize child = 0; child < element->ChildCount(); ++child) {
            if (T* cell = Find<T>(element->ChildAt(child), left)) {
                return cell;
            }
        }

        return nullptr;
    }

    const CurveSourceHolder& Stored(ObjectHandle object) noexcept {
        auto borrowed =
            Packages().Registry().Resolve<CurveSourceHolder>(Packages().Access(), object);
        CHECK(borrowed.IsOk());
        return *borrowed.Value().Get().Value();
    }

    Span<const TangentCurveKey> Keys() noexcept {
        return Stored(holder).floatSource.curve.Keys();
    }

    static Vec2 At(const CurveCell& cell, double time, double value) noexcept {
        return At(*cell.View(), time, value);
    }

    static Vec2 At(const ui::CurveView& curves, double time, double value) noexcept {
        return curves.GetGeometry().render.Apply(curves.Space().ToPixel(time, value));
    }

    bool Send(ui::PointerEventType type, Vec2 at,
              input::MouseButton button = input::MouseButton::Left, uint8 clicks = 1) noexcept {
        ui::PointerEvent event{type, at};
        event.button = button;
        event.clickCount = clicks;
        return app.RoutePointer(event).IsOk() && Step();
    }

    // at을 왼쪽 단추로 두 번 누른다.
    bool DoubleClick(Vec2 at) noexcept {
        return Send(ui::PointerEventType::Down, at) && Send(ui::PointerEventType::Up, at) &&
               Send(ui::PointerEventType::Down, at, input::MouseButton::Left, 2) &&
               Send(ui::PointerEventType::Up, at) && Step();
    }

    // 떨어진 창에 보낸다. 두 창의 프레임이 함께 간다.
    bool SendToWindow(ui::PointerEventType type, Vec2 at) noexcept {
        ui::PointerEvent event{type, at};
        event.button = input::MouseButton::Left;
        return windows->app.RoutePointer(event).IsOk() && windows->Step() && Step();
    }

    bool StepBoth() noexcept {
        return windows->Step() && Step() && windows->Step();
    }

    // 열린 창의 곡선 화면이다. 닫혀 있으면 null이다.
    editor::CurvePane* WindowPane() noexcept {
        usize left = 0;
        return Find<editor::CurvePane>(windows->content.Get(), left);
    }

    bool Press(input::Key key) noexcept {
        return app.RouteKey(0, input::InputEvent::KeyDown(key)).IsOk() &&
               app.RouteKey(0, input::InputEvent::KeyUp(key)).IsOk() && Step();
    }

    editor::CommandHeader Header() noexcept {
        return {.document = document->Id()};
    }

    bool Undo() noexcept {
        return commands.Undo(Header()).IsSuccess() && Step() && Step();
    }

    bool Redo() noexcept {
        return commands.Redo(Header()).IsSuccess() && Step() && Step();
    }

    usize Undos() noexcept {
        return document->History().UndoCount();
    }

    // 원천 행 row를 펼쳐 External Curve 행을 화면에 둔다.
    bool Expand(StringView row) noexcept {
        return view->Grid()->SetExpanded(view->FindField(row).Key(), true).IsOk() && Step() &&
               Step();
    }

    // 화면의 element 가운데를 누른다.
    bool Click(const ui::Element& element) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        const Vec2 at = geometry.render.Apply(geometry.size * 0.5f);
        return Send(ui::PointerEventType::Move, at) && Send(ui::PointerEventType::Down, at) &&
               Send(ui::PointerEventType::Up, at) && Step();
    }

    // row 원천의 외부 곡선 참조다. 비었거나 읽지 못하면 null이다.
    ObjectHandle ExternalOf(StringView row) noexcept {
        auto reference = view->FindField(row).Child("asset").ReadReference();
        return reference ? reference.Value().object : ObjectHandle{};
    }

    bool SetExternal(ObjectHandle asset) noexcept {
        auto set = view->FindField(FloatRow).Child("asset").SetReference(asset);
        return set && set.Value().IsSuccess() && Step() && Step();
    }

    AssetEnv env;
    Allocator& allocator;
    SessionScene assets;
    editor::EditDocuments documents;
    editor::EditCommands commands;
    editor::InspectorValueEditors editors;
    ui::Application app;
    UniquePtr<editor::AssetEditing> editing;
    SharedPtr<editor::test::GraphViewTestShaper> shaper;
    SharedPtr<FakeChildWindows> windows;
    SharedPtr<InspectorView> view;
    SharedPtr<ui::Overlay> host;
    editor::AssetDocument* document = nullptr;
    editor::InspectorTargets shown{};
    ObjectHandle targets[1];
    ObjectHandle holder;
    ObjectHandle ramp;
    bool ready = false;
};

} // namespace rocks::curve_cell_test
