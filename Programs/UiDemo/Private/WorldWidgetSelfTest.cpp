#include "DemoCapture.h"
#include "SurfaceSelfTest.h"

#include <Core/ScopeExit.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetPresenter.h>

namespace rocks::ui {

namespace {

// 시험 위젯의 크기(화소)와 RGBA byte 수다.
constexpr uint32 WidgetPixels = 8;
constexpr usize RgbaBytes = 4;

// 초록으로 칠한 화소인지다(왕복 오차를 뺀다).
bool IsOpaqueGreen(const uint8* pixel) noexcept {
    return pixel[0] < 10 && pixel[1] > 245 && pixel[2] < 10 && pixel[3] > 245;
}

} // namespace

int VerifyWorldWidgetSurface(Allocator& allocator, UiRenderer& renderer) noexcept {
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    if (!RegisterUiWorldTypes(registration)) {
        return 141;
    }

    WorldDesc options;
    options.name = "WorldUi";
    options.context = {0x575549, 1};
    World world(allocator, types, options);
    if (!world.Initialize()) {
        return 142;
    }

    ROCKS_ON_SCOPE_EXIT {
        (void)world.Shutdown();
    };
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return 143;
    }

    auto component = world.AddComponent<WorldWidgetComponent>(actor.Value());
    if (!component) {
        return 144;
    }

    auto& objects = world.Objects();
    const auto access = world.Access();
    ObjectAccessScope scope(access);
    auto user = objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    if (!user) {
        return 145;
    }

    auto ui = objects.ResolveForWrite<UserWidget>(access, user.Value().Handle());
    if (!ui || !ui.Value().Get().Value()->Initialize(objects)) {
        return 146;
    }

    auto tree = objects.ResolveForWrite<WidgetTree>(access, ui.Value().Get().Value()->Tree());
    if (!tree) {
        return 147;
    }

    auto content = tree.Value().Get().Value()->ConstructWidget(
        objects, GeneratedType<BorderWidget>::Id(), "Content");
    if (!content || !tree.Value().Get().Value()->SetRoot(objects, content.Value().Handle())) {
        return 148;
    }

    auto border = objects.ResolveForWrite<BorderWidget>(access, content.Value().Handle());
    auto borrowed = objects.ResolveForWrite<WorldWidgetComponent>(access, component.Value());
    if (!border || !borrowed || !border.Value().Get().Value()->SetTint({0, 1, 0, 1})) {
        return 149;
    }

    auto& widget = *borrowed.Value().Get().Value();
    if (!widget.SetDrawSize({WidgetPixels, WidgetPixels}) ||
        !widget.SetWidget(user.Value().Handle())) {
        return 150;
    }

    // 위젯 트리를 보관 렌더 타깃에 그리는 pass를 쌓고(게임 lane) 빈 오프스크린 대상과 함께 그린다.
    // 두 번째 Prepare는 바뀐 것이 없어 pass를 쌓지 않는다.
    WorldWidgetPresenter presenter(allocator, renderer);
    UiDrawBuffer buffer(allocator);
    auto initial = presenter.Prepare(widget, 0, {}, buffer);
    const usize pending = buffer.PendingPassCount();
    auto idle = presenter.Prepare(widget, 1, {}, buffer);
    if (!initial || !initial.Value() || !idle || idle.Value() || pending == 0 ||
        buffer.PendingPassCount() != pending) {
        return 151;
    }

    auto flush = renderer.CreateRenderTarget(1, 1, UiTextureSampling::Image);
    if (!flush) {
        return 152;
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(flush.Value());
    };
    DrawBatch empty(allocator);
    Array<uint8> ignored(allocator);
    if (!DrawAndCapture(renderer, buffer, flush.Value(), 1, 1, {0, 0, 0, 1}, empty, ignored)) {
        return 152;
    }

    // 보관 타깃이 위젯 크기이고 모두 초록이다.
    Array<uint8> pixels(allocator);
    if (!CaptureTarget(renderer, presenter.Resource(), pixels) ||
        pixels.Size() != usize{WidgetPixels} * WidgetPixels * RgbaBytes) {
        return 153;
    }

    for (usize at = 0; at < pixels.Size(); at += RgbaBytes) {
        if (!IsOpaqueGreen(&pixels[at])) {
            return 153;
        }
    }

    return 0;
}

} // namespace rocks::ui
