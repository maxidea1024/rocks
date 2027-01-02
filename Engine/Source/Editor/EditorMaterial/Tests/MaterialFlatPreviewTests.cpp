#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/Preview/MaterialEditorPreferences.h"
#include "../Private/Preview/MaterialFlatImage.h"
#include "../Private/Preview/MaterialFlatLayout.h"
#include "../Private/Preview/MaterialFlatPreview.h"
#include "../Private/Preview/MaterialFlatToolBar.h"
#include "../Private/Preview/MaterialFlatView.h"
#include "MaterialFlatTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Localization/TextContext.h>
#include <MaterialSchema/MaterialCollectionValues.h>
#include <Object/AssetId.h>
#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/TextLabel.h>

// UI 머티리얼의 평면 미리보기 시험이다(Docs/Design/MaterialEditor 12.6절 ME6e): 배치, 새 판과
// 텍스처를 따라가는 그림, 배경과 경계선, 끌기와 메뉴, 배율 글, 설정.
#if ROCKS_WITH_EDITOR_DATA

namespace material_flat_preview_tests_file {

using namespace rocks;
using namespace rocks::material_flat_test;
using editor::MaterialEditorPreferences;
using editor::MaterialFlatImage;
using editor::MaterialFlatLayout;
using editor::MaterialFlatPreview;
using editor::MaterialFlatProblem;
using editor::MaterialPreviewBackground;

namespace {

constexpr AssetId FlatAsset{Guid{0x4d46, 1}};
constexpr AssetId FlatOther{Guid{0x4d46, 2}};
constexpr AssetId FlatTexture{Guid{0x4d46, 3}};
constexpr Vec2 FlatWindow{400.0f, 300.0f};
constexpr Vec2 FlatCenter{200.0f, 150.0f};

// 평면 화면만 루트에 둔 시험대다.
struct FlatBench {
    explicit FlatBench(bool isRealtime = true) noexcept : fakes(allocator), app(allocator) {
        ok = Make(isRealtime);
    }

    ~FlatBench() {
        app.SetRoot({});
        root.Reset();
        flat.Reset();
    }

    bool Make(bool isRealtime) noexcept {
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!fakes.ok || !shaper || !overlay) {
            return false;
        }

        editor::MaterialFlatServices services = fakes.Services();
        services.isRealtime = isRealtime;
        auto made = MaterialFlatPreview::Create(
            allocator, SharedPtr<ui::TextShaper>(shaper.Value()), preferences, Move(services));
        if (!made) {
            return false;
        }

        flat = made.Value();
        root = overlay.Value();
        app.SetRoot(root);
        return root->TryAddChild(flat->View()).IsOk() && Frame();
    }

    bool Frame(double seconds = 0.0) noexcept {
        flat->Update(seconds);
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(FlatWindow, {}), 1));
    }

    // 그림이 준비된 프레임까지 간다.
    bool ShowImage() noexcept {
        flat->Show(FlatAsset);
        return fakes.materials->Finish(MaterialDomain::UserInterface) && Frame() &&
               flat->Image()->Brush();
    }

    bool Pointer(ui::PointerEventType type, Vec2 position,
                 input::MouseButton button = input::MouseButton::Right,
                 float wheel = 0.0f) noexcept {
        ui::PointerEvent event{type, position};
        event.button = button;
        event.wheel = wheel;
        const Result<bool> routed = app.RoutePointer(event);
        return routed && routed.Value();
    }

    // 지금 화면이 그리는 상자를 list에 담는다.
    bool Paint(ui::PaintList& list) noexcept {
        return flat->View()->OnPaint(list, 0).IsOk();
    }

    SystemAllocator allocator;
    FlatFakes fakes;
    MaterialEditorPreferences preferences;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
    SharedPtr<MaterialFlatPreview> flat;
    bool ok = false;
};

// 상자의 창 자리다.
Box2<float> WindowBoxOf(const ui::PaintBox& box) noexcept {
    auto bounds = box.geometry.WindowBounds();
    CHECK(bounds);
    return bounds ? bounds.Value() : Box2<float>{};
}

} // namespace

// 그림은 가운데에 서고, 단위 크기에 화면 배율과 배율을 곱한 픽셀이다.
TEST(MaterialFlatLayout_CentersTheImage) {
    MaterialFlatLayout layout;
    layout.SetViewport({400, 300}, 1.0f);
    CHECK((layout.ImageSize() == IntVec2{250, 250}));
    CHECK((layout.Origin() == IntVec2{75, 25} && layout.Size() == IntVec2{250, 250}));
    CHECK(layout.IsReset() && !layout.CanPan());

    layout.SetViewport({800, 600}, 2.0f);
    CHECK((layout.Origin() == IntVec2{150, 50} && layout.Size() == IntVec2{500, 500}));
    CHECK((layout.DisplayedSize() == IntVec2{250, 250}));

    layout.SetImageSize({0, 100000});
    CHECK((layout.ImageSize() == IntVec2{1, 4096}));
    CHECK(layout.Size().x == 2 && layout.CanPan());
    layout.SetViewport({-5, 0}, 0.0f);
    CHECK((layout.Viewport() == IntVec2{0, 0}) && layout.Scale() == 2.0f);
}

// 배율은 정수 단계라 되풀이해도 정확히 100%로 돌아오고 0.2와 4에서 멈춘다.
TEST(MaterialFlatLayout_ZoomSteps) {
    MaterialFlatLayout layout;
    layout.SetViewport({400, 300}, 1.0f);
    const Vec2d center{200.0, 150.0};
    for (int32 step = 0; step < 7; ++step) {
        CHECK(layout.ZoomBy(-1, center));
    }

    CHECK(math::Abs(layout.Zoom() - 0.65) < 1.0e-12 && !layout.IsReset());
    CHECK(layout.ZoomBy(7, center));
    CHECK(layout.Zoom() == 1.0 && layout.IsReset());

    CHECK(layout.ZoomBy(1000, center) && layout.Zoom() == 4.0);
    CHECK(!layout.ZoomBy(1, center));
    CHECK(layout.ZoomBy(-1000, center) && math::Abs(layout.Zoom() - 0.2) < 1.0e-12);
    CHECK(!layout.ZoomBy(-1, center));
    layout.SetImageSize({1, 1});
    CHECK((layout.Size() == IntVec2{1, 1}));
}

// 화면보다 큰 그림은 포인터 아래의 자리를 붙잡고 커진다. 작은 축은 가운데에 남는다.
TEST(MaterialFlatLayout_ZoomHoldsTheAnchor) {
    MaterialFlatLayout layout;
    layout.SetViewport({400, 300}, 1.0f);
    layout.SetImageSize({1000, 100});
    const Vec2d anchor{100.0, 40.0};
    const double before = (anchor.x - layout.Origin().x) / layout.Size().x;
    CHECK(layout.ZoomBy(5, anchor));
    const double after = (anchor.x - layout.Origin().x) / layout.Size().x;
    CHECK(math::Abs(before - after) * layout.Size().x <= 1.0);
    // 100 × 1.25 = 125, (300 − 125) / 2 = 87.5를 반올림한다.
    CHECK(layout.Size().y == 125 && layout.Origin().y == 88);
}

// 끌기는 그림의 끝에서 멈춘다. 화면이 넓어지면 밀린 자리도 다시 자른다.
TEST(MaterialFlatLayout_PanStopsAtTheEdges) {
    MaterialFlatLayout layout;
    layout.SetViewport({400, 300}, 1.0f);
    CHECK(!layout.Pan({30.0, 30.0}));
    layout.SetImageSize({600, 100});
    CHECK(layout.CanPan() && layout.Pan({30.0, 30.0}));
    CHECK((layout.Origin() == IntVec2{-70, 100}));
    CHECK(layout.Pan({1000.0, 0.0}) && layout.Origin().x == 0);
    CHECK(!layout.Pan({1.0, 0.0}));
    CHECK(layout.Pan({-5000.0, 0.0}) && layout.Origin().x == -200);
    layout.SetViewport({700, 300}, 1.0f);
    CHECK(layout.Origin().x == 50);
    layout.SetViewport({400, 300}, 1.0f);
    CHECK(layout.Pan({-50.0, 0.0}) && !layout.IsReset());
    layout.Reset();
    CHECK(layout.Origin().x == -100 && layout.IsReset());

    // 경계선이 있으면 경계선이 보일 때까지 민다. 화면에 꼭 맞는 그림도 그만큼 밀린다.
    layout.SetBorder(1);
    CHECK(layout.Pan({1000.0, 0.0}) && layout.Origin().x == 1);
    layout.SetBorder(0);
    CHECK(layout.Origin().x == 0);
    layout.SetImageSize({400, 100});
    CHECK(!layout.CanPan());
    layout.SetBorder(1);
    CHECK(layout.CanPan());
}

// 판마다 브러시를 한 번 만든다. 새 판을 기다리거나 새 판이 실패해도 앞 그림이 남는다.
TEST(MaterialFlatImage_FollowsVersions) {
    SystemAllocator allocator;
    FlatFakes fakes(allocator);
    REQUIRE(fakes.ok);
    {
        MaterialFlatImage image(allocator, fakes.materials, fakes.textures, fakes.renderer);
        CHECK(!image.Update() && !image.IsPreparing());
        image.Show(FlatAsset);
        CHECK(!image.Update() && image.IsPreparing() && image.IsWaiting());
        CHECK(fakes.materials->held == 1 && fakes.materials->last == FlatAsset);

        REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface));
        CHECK(image.Update() && image.Brush() && !image.IsWaiting());
        const auto* first = image.Brush().Get();
        CHECK(!image.Update() && image.Brush().Get() == first);

        // 다음 판을 기다린다.
        fakes.materials->reading.state = MaterialFlatState::Waiting;
        CHECK(!image.Update() && image.Brush().Get() == first);
        // 새 판을 만들지 못했다.
        fakes.materials->reading.state = MaterialFlatState::Ready;
        fakes.materials->reading.isRefreshFailed = true;
        CHECK(!image.Update() && image.IsOld() && image.Brush().Get() == first);

        REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface));
        CHECK(image.Update() && image.Brush() && !image.IsOld());
        CHECK(fakes.renderer.LiveMaterials() == 1);

        // 다른 에셋으로 바꾸면 앞 그림을 놓는다.
        image.Show(FlatOther);
        CHECK(!image.Brush() && fakes.materials->held == 0);
        CHECK(image.Update() && fakes.materials->last == FlatOther);
    }

    CHECK(fakes.IsClean());
}

// 실패한 머티리얼은 문제이고, 고치면 같은 판 번호로도 돌아온다. 잡지 못한 에셋도 문제다.
TEST(MaterialFlatImage_ShowsFailures) {
    SystemAllocator allocator;
    FlatFakes fakes(allocator);
    REQUIRE(fakes.ok);
    MaterialFlatImage image(allocator, fakes.materials, fakes.textures, fakes.renderer);
    // 장면 연결이 아직 없으면 다음 프레임에 다시 잡는다.
    fakes.materials->refusal = ErrorCode::NotReady;
    image.Show(FlatAsset);
    CHECK(!image.Update() && image.IsPreparing());
    fakes.materials->refusal = ErrorCode::None;
    REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface));
    CHECK(image.Update() && image.Brush());

    fakes.materials->reading.state = MaterialFlatState::Failed;
    CHECK(image.Update() && !image.Brush());
    CHECK(image.Problem() == MaterialFlatProblem::Material && !image.IsWaiting());
    CHECK(!image.Update());
    // 고친 판을 준비하는 동안에는 문제가 아니라 준비 중이다.
    fakes.materials->reading.state = MaterialFlatState::Waiting;
    CHECK(image.Update() && image.Problem() == MaterialFlatProblem::None && image.IsPreparing());
    CHECK(!image.Update());
    fakes.materials->reading.state = MaterialFlatState::Ready;
    CHECK(image.Update() && image.Brush() && image.Problem() == MaterialFlatProblem::None);

    fakes.materials->refusal = ErrorCode::NotFound;
    image.Show(FlatOther);
    CHECK(image.Update() && image.Problem() == MaterialFlatProblem::Material);
    fakes.materials->refusal = ErrorCode::None;
    CHECK(!image.Update());
    image.Show({});
    CHECK(image.Problem() == MaterialFlatProblem::None && fakes.materials->held == 0);
}

// 도메인을 막 바꿔 아직 다른 도메인인 판은 기다린다. 그 판에서 더 나아가지 못하면 문제다.
TEST(MaterialFlatImage_WaitsForTheDomain) {
    SystemAllocator allocator;
    FlatFakes fakes(allocator);
    REQUIRE(fakes.ok);
    MaterialFlatImage image(allocator, fakes.materials, fakes.textures, fakes.renderer);
    image.Show(FlatAsset);
    REQUIRE(fakes.materials->Finish(MaterialDomain::Surface));
    CHECK(!image.Update() && image.IsPreparing());
    fakes.materials->reading.isRefreshFailed = true;
    CHECK(image.Update() && image.Problem() == MaterialFlatProblem::Material);
    REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface));
    CHECK(image.Update() && image.Brush());
}

// 텍스처가 준비되어야 그리고, 텍스처가 새 판이 되면 브러시를 다시 만든다. 읽지 못하면 까닭이다.
TEST(MaterialFlatImage_FollowsTextures) {
    SystemAllocator allocator;
    FlatFakes fakes(allocator);
    REQUIRE(fakes.ok);
    {
        MaterialFlatImage image(allocator, fakes.materials, fakes.textures, fakes.renderer);
        image.Show(FlatAsset);
        const AssetId used[] = {FlatTexture, {}};
        REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface, used));
        CHECK(!image.Update() && image.IsWaiting() && fakes.textures->held == 1);
        fakes.textures->Finish(1);
        CHECK(image.Update() && image.Brush());
        image.ReleaseRetired();
        CHECK(fakes.renderer.LiveTextures() == 1);

        fakes.textures->Finish(2);
        const auto* first = image.Brush().Get();
        CHECK(image.Update() && image.Brush() && image.Brush().Get() != first);
        image.ReleaseRetired();
        CHECK(fakes.renderer.LiveTextures() == 1);

        // 보이던 텍스처를 더는 그릴 수 없으면 앞 그림을 치운다. 돌아오면 다시 그린다.
        fakes.textures->reading = {.state = MaterialNodeTextureState::Failed};
        CHECK(image.Update() && !image.Brush());
        CHECK(image.Problem() == MaterialFlatProblem::Texture);
        image.ReleaseRetired();
        CHECK(fakes.renderer.LiveTextures() == 0 && !image.Update());
        fakes.textures->Finish(2);
        CHECK(image.Update() && image.Brush() && image.Problem() == MaterialFlatProblem::None);
        image.ReleaseRetired();
        CHECK(fakes.renderer.LiveTextures() == 1);

        // 텍스처를 읽지 않는 판으로 바뀌면 놓는다.
        REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface));
        CHECK(image.Update() && image.Brush());
        image.ReleaseRetired();
        CHECK(fakes.renderer.LiveTextures() == 0 && fakes.textures->held == 0);

        fakes.textures->reading.state = MaterialNodeTextureState::Failed;
        REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface, used));
        CHECK(image.Update() && image.Problem() == MaterialFlatProblem::Texture);
        CHECK(!image.Update());
        fakes.textures->Finish(3);
        CHECK(image.Update() && image.Brush() && image.Problem() == MaterialFlatProblem::None);

        REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface, used));
        fakes.materials->textureErrors[0] = ErrorCode::NotFound;
        CHECK(image.Update() && image.Problem() == MaterialFlatProblem::Texture);
    }

    CHECK(fakes.IsClean());
}

// UI 렌더러가 그리지 못하는 머티리얼은 까닭을 알리고 텍스처를 잡지 않는다.
TEST(MaterialFlatImage_ExplainsLimits) {
    SystemAllocator allocator;
    FlatFakes fakes(allocator);
    REQUIRE(fakes.ok);
    MaterialFlatImage image(allocator, fakes.materials, fakes.textures, fakes.renderer);
    image.Show(FlatAsset);
    auto added = fakes.materials->artifacts.TryEmplaceBack(allocator);
    REQUIRE(added && added.Value()->collections.TryPushBack(0u));
    const AssetId used[] = {FlatTexture};
    REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface, used));
    CHECK(image.Update() && image.Problem() == MaterialFlatProblem::ParameterCollection);
    CHECK(!image.Update() && fakes.textures->held == 0);
    // 같은 판이 다시 와도 까닭을 다시 알린다.
    fakes.materials->reading.state = MaterialFlatState::Waiting;
    CHECK(image.Update() && image.IsPreparing());
    fakes.materials->reading.state = MaterialFlatState::Ready;
    CHECK(image.Update() && image.Problem() == MaterialFlatProblem::ParameterCollection);

    // 배치가 맞는 값이 있으면 막지 않고, 다르면 까닭을 알린다. 텍스처를 기다리는 동안에도 앞 판의
    // 까닭은 남지 않는다.
    material::MaterialCollectionValues collection;
    collection.collection = FlatTexture;
    REQUIRE(fakes.materials->artifacts[0].collectionLayouts.TryPushBack(ContentHash{}));
    fakes.materials->desc.parameterCollectionCount = 1;
    fakes.materials->desc.parameterCollections =
        Span<const material::MaterialCollectionValues>(&collection, 1);
    REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface, used));
    CHECK(image.Update() && image.Problem() == MaterialFlatProblem::None && image.IsPreparing());
    CHECK(!image.Update());
    collection.layout.bytes[0] = 1;
    REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface, used));
    CHECK(image.Update() && image.Problem() == MaterialFlatProblem::ParameterCollection);
    fakes.materials->desc.parameterCollectionCount = 0;
    fakes.materials->desc.parameterCollections = {};

    fakes.materials->artifacts.Clear();
    auto cube = fakes.materials->artifacts.TryEmplaceBack(allocator);
    REQUIRE(cube);
    auto slot = cube.Value()->textures.TryEmplaceBack();
    REQUIRE(slot);
    slot.Value()->kind = material::MaterialTextureKind::TextureCube;
    REQUIRE(fakes.materials->Finish(MaterialDomain::UserInterface, used));
    CHECK(image.Update() && image.Problem() == MaterialFlatProblem::TextureKind);
}

// 단색 배경은 그림과 같은 자리이고 경계선은 그 바깥 1픽셀이다. 그림이 없으면 검은 바탕뿐이다.
TEST(MaterialFlatView_BackgroundAndBorder) {
    FlatBench bench;
    REQUIRE(bench.ok);
    ui::PaintList empty(bench.allocator);
    REQUIRE(bench.Paint(empty));
    CHECK(empty.Boxes().Size() == 1);

    REQUIRE(bench.ShowImage());
    ui::PaintList solid(bench.allocator);
    REQUIRE(bench.Paint(solid));
    REQUIRE(solid.Boxes().Size() == 3);
    for (usize index = 1; index < 3; ++index) {
        const Box2<float> box = WindowBoxOf(solid.Boxes()[index]);
        CHECK((box.min == Vec2{75.0f, 25.0f} && box.max == Vec2{325.0f, 275.0f}));
    }

    bench.flat->ShowBorder(true);
    ui::PaintList bordered(bench.allocator);
    REQUIRE(bench.Paint(bordered));
    REQUIRE(bordered.Boxes().Size() == 7);
    const Box2<float> top = WindowBoxOf(bordered.Boxes()[1]);
    CHECK((top.min == Vec2{74.0f, 24.0f} && top.max == Vec2{326.0f, 25.0f}));
    const Box2<float> right = WindowBoxOf(bordered.Boxes()[4]);
    CHECK((right.min == Vec2{325.0f, 25.0f} && right.max == Vec2{326.0f, 275.0f}));
}

// 바둑판은 그림을 빈틈없이 덮는다. 작은 칸은 텍스처를 이어 붙여 상자 수가 칸 수를 따라가지 않고,
// 큰 칸은 색이 번갈아 나온다. 화면 밖의 칸은 그리지 않는다.
TEST(MaterialFlatView_Checkerboard) {
    FlatBench bench;
    REQUIRE(bench.ok && bench.ShowImage());
    bench.flat->SetBackground(MaterialPreviewBackground::Checkerboard);
    CHECK(bench.fakes.renderer.LiveTextures() == 1);
    const auto measure = [&bench](usize& boxes) noexcept {
        ui::PaintList list(bench.allocator);
        CHECK(bench.Paint(list));
        // 첫 상자는 검은 바탕, 마지막은 그림이다.
        boxes = list.Boxes().Size() - 2;
        float area = 0.0f;
        for (usize index = 1; index + 1 < list.Boxes().Size(); ++index) {
            const Box2<float> box = WindowBoxOf(list.Boxes()[index]);
            CHECK(box.min.x >= 0.0f && box.max.x <= FlatWindow.x);
            area += (box.max.x - box.min.x) * (box.max.y - box.min.y);
        }

        return area;
    };

    usize boxes = 0;
    CHECK(measure(boxes) == 250.0f * 250.0f);
    CHECK(boxes == 1);
    // 배율을 올려도 화면을 덮는 만큼이다(칸은 배율을 따르지 않는다).
    bench.flat->SetImageSize({4096, 4096});
    CHECK(measure(boxes) == FlatWindow.x * FlatWindow.y);
    CHECK(boxes <= 9);

    // 칸 하나가 큰 바둑판은 상자다. 텍스처는 놓는다.
    bench.flat->SetImageSize({400, 300});
    editor::MaterialFlatLook look = bench.flat->Look();
    look.checkerSize = 400;
    bench.flat->View()->SetLook(look);
    CHECK(bench.fakes.renderer.LiveTextures() == 0);
    ui::PaintList large(bench.allocator);
    REQUIRE(bench.Paint(large));
    REQUIRE(large.Boxes().Size() == 6);
    const LinearColor one = LinearColor::FromSRGB(look.checkerColors.one);
    const LinearColor two = LinearColor::FromSRGB(look.checkerColors.two);
    CHECK(large.Boxes()[1].color == one && large.Boxes()[2].color == two);
    CHECK(large.Boxes()[3].color == two && large.Boxes()[4].color == one);
    bench.flat->SetBackground(MaterialPreviewBackground::SolidColor);
}

// 오른쪽 단추로 문턱을 넘게 끌면 그림이 따라오고 메뉴는 열리지 않는다. 그대로 떼면 메뉴다.
TEST(MaterialFlatView_DragsOrOpensTheMenu) {
    FlatBench bench;
    REQUIRE(bench.ok && bench.ShowImage());
    bench.flat->SetImageSize({1000, 100});
    REQUIRE(bench.Frame());
    const IntVec2 start = bench.flat->Layout().Origin();
    editor::MaterialFlatView& view = *bench.flat->View();

    CHECK(bench.Pointer(ui::PointerEventType::Down, FlatCenter));
    CHECK(bench.Pointer(ui::PointerEventType::Move, FlatCenter + Vec2{3.0f, 0.0f}));
    CHECK((bench.flat->Layout().Origin() == start));
    CHECK(bench.Pointer(ui::PointerEventType::Move, FlatCenter + Vec2{40.0f, 20.0f}));
    CHECK((bench.flat->Layout().Origin() == IntVec2{start.x + 40, start.y}));
    CHECK(view.QueryMouseCursor(FlatCenter) == input::MouseCursor::Move);
    // 다른 단추를 떼어도 끌기는 이어진다.
    CHECK(bench.Pointer(ui::PointerEventType::Up, FlatCenter, input::MouseButton::Left));
    CHECK(bench.Pointer(ui::PointerEventType::Up, FlatCenter + Vec2{40.0f, 20.0f}));
    CHECK(view.ContextMenu()->MenuContent() == nullptr);
    CHECK(view.QueryMouseCursor(FlatCenter) == input::MouseCursor::Arrow);

    CHECK(bench.Pointer(ui::PointerEventType::Down, FlatCenter, input::MouseButton::Middle));
    CHECK(bench.Pointer(ui::PointerEventType::Up, FlatCenter, input::MouseButton::Middle));
    CHECK(view.ContextMenu()->MenuContent() == nullptr);

    CHECK(bench.Pointer(ui::PointerEventType::Down, FlatCenter));
    CHECK(bench.Pointer(ui::PointerEventType::Up, FlatCenter));
    ui::Element* menu = view.ContextMenu()->MenuContent();
    REQUIRE(menu != nullptr);
    usize rows = 0;
    for (usize index = 0; index < menu->ChildCount(); ++index) {
        rows += ui::ElementCast<ui::MenuRow>(menu->ChildAt(index)) != nullptr ? 1 : 0;
    }

    // 100% 배율, 배경, 경계선이다. 설정은 오른쪽 클릭 메뉴에 없다.
    CHECK(rows == 3);
    view.ContextMenu()->Close();

    // 그림이 화면에 다 들어가면 멀리 움직여 떼어도 메뉴다.
    bench.flat->SetImageSize({100, 100});
    REQUIRE(bench.Frame());
    CHECK(bench.Pointer(ui::PointerEventType::Down, FlatCenter));
    CHECK(bench.Pointer(ui::PointerEventType::Move, FlatCenter + Vec2{40.0f, 20.0f}));
    CHECK(view.QueryMouseCursor(FlatCenter) == input::MouseCursor::Arrow);
    CHECK(bench.Pointer(ui::PointerEventType::Up, FlatCenter + Vec2{40.0f, 20.0f}));
    CHECK(view.ContextMenu()->MenuContent() != nullptr);
}

// 휠 한 칸이 배율 한 단계이고 조각난 휠은 모은다. 한계에서도 배율 글이 또렷해졌다가 흐려진다.
TEST(MaterialFlatView_WheelZooms) {
    FlatBench bench;
    REQUIRE(bench.ok && bench.ShowImage());
    const auto wheel = [&bench](float amount) noexcept {
        return bench.Pointer(ui::PointerEventType::Wheel, FlatCenter, input::MouseButton::Left,
                             amount);
    };
    CHECK(bench.flat->ZoomTextOpacity() == 0.5f);
    CHECK(wheel(0.5f) && bench.flat->Layout().IsReset());
    CHECK(wheel(0.5f) && math::Abs(bench.flat->Layout().Zoom() - 1.05) < 1.0e-9);
    CHECK(bench.flat->ZoomTextOpacity() == 1.0f && bench.flat->NeedsFrames());
    bench.flat->Update(0.25);
    CHECK(bench.flat->ZoomTextOpacity() == 1.0f);
    bench.flat->Update(0.35);
    CHECK(bench.flat->ZoomTextOpacity() < 1.0f && bench.flat->ZoomTextOpacity() > 0.5f);
    bench.flat->Update(1.0);
    CHECK(bench.flat->ZoomTextOpacity() == 0.5f);

    CHECK(wheel(1000.0f) && bench.flat->Layout().Zoom() == 4.0);
    bench.flat->Update(2.0);
    CHECK(wheel(1.0f) && bench.flat->ZoomTextOpacity() == 1.0f);
    bench.flat->ZoomToActual();
    CHECK(bench.flat->Layout().IsReset());
}

// 툴바의 칸은 그림 크기를 바꾸고 다른 곳에서 바꾼 크기를 따라간다. 배율 글은 지금 배율이다.
TEST(MaterialFlatToolBar_ShowsSizeAndZoom) {
    FlatBench bench;
    REQUIRE(bench.ok && bench.ShowImage());
    const SharedPtr<ui::SpinBox> width = bench.flat->ToolBar().SizeBox(0);
    const SharedPtr<ui::SpinBox> height = bench.flat->ToolBar().SizeBox(1);
    REQUIRE(bench.flat->ToolBar().Root() && width && height);
    CHECK(width->Value() == 250.0 && height->Value() == 250.0);
    bench.flat->SetImageSize({64, 9000});
    bench.flat->Update(0.0);
    CHECK(width->Value() == 64.0 && height->Value() == 4096.0);

    CHECK(bench.flat->View()->Layout().IsReset());
    SourceTextContextProvider source;
    const auto shownZoom = [&]() noexcept {
        auto text = ResolveText(bench.flat->ToolBar().ZoomLabel()->BoundText(), source.Acquire());
        return text && text.Value().value.View() == "Zoom: 100%";
    };
    CHECK(shownZoom());
    CHECK(bench.Pointer(ui::PointerEventType::Wheel, FlatCenter, input::MouseButton::Left, 4.0f));
    bench.flat->Update(0.0);
    CHECK(!shownZoom() && bench.flat->ToolBar().ZoomLabel()->GetRenderOpacity() == 1.0f);
}

// 창을 연 뒤에는 색과 바둑판만 설정을 따라간다. 메뉴에서 고른 배경과 경계선은 다음 창의 처음
// 값이고, 툴바에서 바꾼 크기는 그 창에만 남는다.
TEST(MaterialFlatPreview_FollowsSettings) {
    FlatBench bench;
    REQUIRE(bench.ok);
    bench.flat->SetBackground(MaterialPreviewBackground::Checkerboard);
    bench.flat->ShowBorder(true);
    bench.flat->SetImageSize({64, 32});
    const editor::MaterialEditorSettings& saved = bench.preferences.Values();
    CHECK(saved.flatBackground == MaterialPreviewBackground::Checkerboard);
    CHECK(saved.flatShowsBorder && saved.flatPreviewWidth == 250);

    // 다른 창이 설정을 바꿨다.
    REQUIRE(bench.preferences.SetFlatBackground(MaterialPreviewBackground::SolidColor));
    REQUIRE(bench.preferences.SetFlatBorder(false));
    bench.flat->Update(0.0);
    CHECK(bench.flat->Look().background == MaterialPreviewBackground::Checkerboard);
    CHECK(bench.flat->Look().showsBorder);
    CHECK(bench.flat->Look().backgroundColor == saved.flatBackgroundColor);
    CHECK(bench.flat->Look().checkerColors.one == saved.flatCheckerColorOne);
    CHECK(bench.flat->Look().checkerSize == saved.flatCheckerSize);

    bench.flat->Release();
    bench.flat->Release();
    bench.flat->SetBackground(MaterialPreviewBackground::Checkerboard);
    CHECK(saved.flatBackground == MaterialPreviewBackground::SolidColor);
    CHECK(bench.flat->Image() == nullptr && !bench.flat->NeedsFrames());
    CHECK(bench.fakes.renderer.LiveTextures() == 0);
}

// 그림이 화면에 보이는 동안만 다음 프레임을 바란다. 놓은 뒤에는 남는 것이 없다.
TEST(MaterialFlatPreview_DrawsOnlyWhileShown) {
    FlatBench bench;
    REQUIRE(bench.ok);
    CHECK(!bench.flat->NeedsFrames());
    REQUIRE(bench.ShowImage());
    CHECK(bench.flat->NeedsFrames() && bench.Frame() && bench.flat->NeedsFrames());
    // 탭이 가려지면 그리지 않는다.
    bench.app.SetRoot({});
    bench.flat->Update(0.0);
    CHECK(!bench.flat->NeedsFrames());
    bench.flat->Show({});
    CHECK(bench.fakes.materials->held == 0 && bench.fakes.renderer.LiveMaterials() == 0);

    // 원격 화면이면 그림이 준비된 뒤 이어 그리지 않는다.
    FlatBench remote(false);
    REQUIRE(remote.ok && remote.ShowImage());
    CHECK(!remote.flat->NeedsFrames() && remote.Frame() && !remote.flat->NeedsFrames());
}

// 그릴 서비스가 하나라도 없으면 만들지 않는다.
TEST(MaterialFlatPreview_NeedsServices) {
    SystemAllocator allocator;
    FlatFakes fakes(allocator);
    MaterialEditorPreferences preferences;
    auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(fakes.ok && shaper);
    const SharedPtr<ui::TextShaper> text(shaper.Value());
    editor::MaterialFlatServices services = fakes.Services();
    services.renderer = nullptr;
    CHECK(MaterialFlatPreview::Create(allocator, text, preferences, Move(services)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(MaterialFlatPreview::Create(allocator, {}, preferences, fakes.Services()).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace material_flat_preview_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
