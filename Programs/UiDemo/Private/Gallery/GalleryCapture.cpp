#include "GalleryCapture.h"

#include "../DemoCapture.h"
#include "GalleryMaterials.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextContext.h>
#include <UiCore/ManualClock.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextKeyViewer.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui::gallery {

namespace {

// 키 보기 견본 영역의 가운데를 구하는 비율이다.
constexpr float KeyViewSampleHalf = 0.5f;
constexpr StringView CaptureDirectory = "Saved/UiDemo";
// RGBA 한 화소의 byte 수와 PPM이 쓰는 RGB byte 수다.
constexpr usize CaptureRgbaBytes = 4;
constexpr usize RgbBytes = 3;
// 캡처 바탕색이다(내용이 덮지 않는 틈 — 이전 직접 읽기 경로와 같은 색).
constexpr LinearColor GalleryCaptureClear{0.025f, 0.03f, 0.04f, 1};
// 캡처 한 장마다 올리는 수동 시계 간격(초)이다(60 Hz 한 프레임 — 20.3절 결정성).
constexpr double CaptureFrameSeconds = 1.0 / 60.0;

// 지금 앞에 있는 탭을 그려 RGBA를 읽는다.
Result<void> Render(Allocator& allocator, UiRenderer& renderer, UiTextureId target,
                    Application& app, const SharedPtr<Element>& root, VectorImageAtlas& icons,
                    FontText& font, uint32 width, uint32 height, uint64 frame,
                    GalleryMaterials* materials, Array<uint8>& rgba) noexcept {
    // 창 묶음 없이 그리므로 글꼴 언어를 여기서 기본 공급자의 언어로 맞춘다(Docs/Design/
    // Localization 9.3절 LZ3f1 — UiWindowSet::SyncFontCulture와 같은 규칙).
    if (TextContextProvider* provider = DefaultTextContextProvider()) {
        const uint64 generation = font.ShapingGeneration();
        if (auto set = font.SetCulture(provider->Acquire().Culture()); !set) {
            return set;
        }

        if (font.ShapingGeneration() != generation) {
            app.InvalidateTextShaping();
        }
    }

    const Vec2 size(static_cast<float>(width), static_cast<float>(height));
    if (auto arranged = app.PrepareLayout(Geometry::Root(size, {}), 1); !arranged) {
        return arranged;
    }

    // 배치가 얻은 에셋 lease를 끝까지 읽고 다시 배치한다(Ready가 되면 크기가 바뀐다 — 41.16절
    // 10항).
    if (materials != nullptr) {
        if (auto settled = materials->SettleAssets(); !settled) {
            return settled;
        }

        if (auto arranged = app.PrepareLayout(Geometry::Root(size, {}), 1); !arranged) {
            return arranged;
        }
    }

    // 탭마다 새 표면 기록기로 그린다(이전 경로처럼 보관 표면을 매번 처음부터 채운다).
    SurfaceRecorder surfaces(allocator, renderer);
    surfaces.SetVectorImages(&icons);
    UiDrawBuffer buffer(allocator);
    auto prepared = surfaces.Record(root, frame, width, height, buffer);
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    auto cache = app.UpdateArrangedPaintCache();
    if (!cache) {
        return Result<void>::Failure(cache.Error());
    }

    DrawBatch batch(allocator);
    if (auto updated = batch.Update(*cache.Value()); !updated) {
        return Result<void>::Failure(updated.Error());
    }

    if (auto uploaded = icons.Upload(); !uploaded) {
        return uploaded;
    }

    // 거리장 생성을 끝내고 올린다(명시 gate — Docs/Design/UiToolkit 49.2절 UO1b4).
    if (auto uploaded = font.FinishPendingDistanceFields(); !uploaded) {
        return uploaded;
    }

    auto read =
        DrawAndCapture(renderer, buffer, target, width, height, GalleryCaptureClear, batch, rgba);
    (void)icons.AdvanceFrame();
    return read;
}

// RGBA를 PPM(P6, RGB 행을 위에서 아래로)으로 쓴다.
Result<void> WritePpm(Allocator& allocator, StringView name, Span<const uint8> rgba, uint32 width,
                      uint32 height) noexcept {
    StringBuilder<> header(allocator);
    if (auto formatted = header.TryAppendFormat("P6\n{} {}\n255\n", width, height); !formatted) {
        return formatted;
    }

    const StringView prefix = header.View();
    Array<uint8> ppm(allocator);
    if (auto allocated =
            ppm.TryResize(prefix.ByteCount() + static_cast<usize>(width) * height * RgbBytes);
        !allocated) {
        return allocated;
    }

    usize out = 0;
    for (char byte : prefix) {
        ppm[out++] = static_cast<uint8>(byte);
    }

    for (usize i = 0; i + CaptureRgbaBytes <= rgba.Size(); i += CaptureRgbaBytes) {
        ppm[out++] = rgba[i];
        ppm[out++] = rgba[i + 1];
        ppm[out++] = rgba[i + 2];
    }

    auto saved = WriteFileAtomically(platform::PhysicalFileSystem(), allocator, CaptureDirectory,
                                     name, ppm.View());
    return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
}

} // namespace

Result<void> CaptureGallery(Allocator& allocator, UiRenderer& renderer,
                            const SharedPtr<DockManager>& area, VectorImageAtlas& icons,
                            FontText& font, Span<const StringView> tabs, uint32 width,
                            uint32 height, const SharedPtr<StyleRegistry>& styles,
                            GalleryMaterials* materials) noexcept {
    auto target = renderer.CreateRenderTarget(width, height, UiTextureSampling::Image);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    // 애니메이션이 실행마다 같은 위상에서 찍히도록 수동 시계를 쓴다(Docs/Design/UiToolkit 20.3절).
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    // 실제 창처럼 Overlay(팝업 호스트)로 감싼다 — 오류 팝업이 찍힌다(22.6절).
    auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
    if (!host) {
        return Result<void>::Failure(host.Error());
    }

    if (auto added = host.Value()->TryAddChild(area); !added) {
        return added;
    }

    if (styles) {
        app.SetStyleRegistry(styles);
    }

    UiAssetResolver* assets = materials != nullptr ? materials->AssetResolver() : nullptr;
    if (auto attached = app.SetAssetResolver(assets); !attached) {
        return attached;
    }

    // 캡처 앱이 먼저 사라지지만 해석기 계약대로 명시로 뗀다.
    ROCKS_ON_SCOPE_EXIT {
        (void)app.SetAssetResolver(nullptr);
    };
    app.SetRoot(host.Value());
    app.SetVectorImageResolver(&icons);
    uint64 frame = 0;
    Array<uint8> rgba(allocator);
    StringBuilder<> name(allocator);
    for (StringView tab : tabs) {
        if (auto activated = area->ActivateTab(tab); !activated) {
            return activated;
        }

        clock.Advance(CaptureFrameSeconds);
        app.BeginFrame();
        auto rendered =
            Render(allocator, renderer, target.Value(), app, host.Value(), icons, font, width,
                   height, frame++, assets != nullptr ? materials : nullptr, rgba);
        if (!rendered) {
            return rendered;
        }

        name.Clear();
        if (auto formatted = name.TryAppendFormat("Gallery-{}.ppm", tab); !formatted) {
            return formatted;
        }

        if (auto written = WritePpm(allocator, name.View(), rgba.View(), width, height); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> CaptureNotifications(Allocator& allocator, UiRenderer& renderer,
                                  const SharedPtr<DockManager>& area, VectorImageAtlas& icons,
                                  FontText& font, StringView tab,
                                  const SharedPtr<NotificationList>& notifications,
                                  Delegate<void()>&& show, uint32 width, uint32 height) noexcept {
    auto target = renderer.CreateRenderTarget(width, height, UiTextureSampling::Image);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
    if (!host || !notifications) {
        return Result<void>::Failure(!host ? host.Error() : ErrorCode::InvalidArgument);
    }

    auto added = host.Value()->TryAddSlot(area, 0);
    if (added) {
        added = host.Value()->TryAddSlot(notifications, 1);
    }

    if (!added) {
        return added;
    }

    app.SetRoot(host.Value());
    app.SetVectorImageResolver(&icons);
    app.SetNotificationList(notifications);
    if (auto activated = area->ActivateTab(tab); !activated) {
        return activated;
    }

    const Geometry viewport =
        Geometry::Root(Vec2(static_cast<float>(width), static_cast<float>(height)), {});
    app.BeginFrame();
    if (auto arranged = app.PrepareLayout(viewport, 1); !arranged) {
        return arranged;
    }

    // 알림을 띄우고 나타남이 끝날 때까지 돌린다(그리기 없이 배치·타이머만).
    show.ExecuteIfBound();
    for (double done = 0; done < NotificationCaptureSeconds; done += CaptureFrameSeconds) {
        clock.Advance(CaptureFrameSeconds);
        app.BeginFrame();
        if (auto arranged = app.PrepareLayout(viewport, 1); !arranged) {
            return arranged;
        }
    }

    Array<uint8> rgba(allocator);
    auto rendered = Render(allocator, renderer, target.Value(), app, host.Value(), icons, font,
                           width, height, 0, nullptr, rgba);
    app.SetRoot({});
    if (!rendered) {
        return rendered;
    }

    return WritePpm(allocator, "Gallery-Notifications.ppm", rgba.View(), width, height);
}

Result<void> CaptureElement(Allocator& allocator, UiRenderer& renderer,
                            const SharedPtr<Element>& element, VectorImageAtlas& icons,
                            FontText& font, StringView name) noexcept {
    if (!element) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    app.SetRoot(element);
    app.SetVectorImageResolver(&icons);
    ROCKS_ON_SCOPE_EXIT {
        app.SetRoot({});
    };
    const Vec2 extent(ElementCaptureMeasureExtent, ElementCaptureMeasureExtent);
    app.BeginFrame();
    if (auto arranged = app.PrepareLayout(Geometry::Root(extent, {}), 1); !arranged) {
        return arranged;
    }

    const Vec2 desired = element->GetDesiredSize();
    if (!(desired.x > 0) || !(desired.y > 0) || desired.x > extent.x || desired.y > extent.y) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto width = static_cast<uint32>(math::Ceil(desired.x));
    const auto height = static_cast<uint32>(math::Ceil(desired.y));
    auto target = renderer.CreateRenderTarget(width, height, UiTextureSampling::Image);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    clock.Advance(CaptureFrameSeconds);
    app.BeginFrame();
    Array<uint8> rgba(allocator);
    auto rendered = Render(allocator, renderer, target.Value(), app, element, icons, font, width,
                           height, 0, nullptr, rgba);
    if (!rendered) {
        return rendered;
    }

    return WritePpm(allocator, name, rgba.View(), width, height);
}

TextLabel* FindKeyViewSample(Element& root, Vec2 viewport) noexcept {
    if (root.GetVisibility() == Visibility::Collapsed ||
        root.GetVisibility() == Visibility::Hidden) {
        return nullptr;
    }

    if (auto* label = ElementCast<TextLabel>(&root); label && label->IsTextBound()) {
        TextPersistentView view;
        auto bounds = label->GetGeometry().WindowBounds();
        if (label->BoundText().TryGetPersistentForm(view) && !view.key.IsEmpty() && bounds) {
            const Vec2 center = (bounds.Value().min + bounds.Value().max) * KeyViewSampleHalf;
            if (center.x > 0 && center.y > 0 && center.x < viewport.x && center.y < viewport.y) {
                return label;
            }
        }
    }

    for (const auto& child : root.ActiveChildren()) {
        if (auto* found = FindKeyViewSample(*child, viewport)) {
            return found;
        }
    }

    return nullptr;
}

Result<TextLabel*> ShowKeyViewSample(Application& app, DockManager& area,
                                     Span<const StringView> tabs, Vec2 viewport) noexcept {
    for (const StringView tab : tabs) {
        if (auto activated = area.ActivateTab(tab); !activated) {
            return Result<TextLabel*>::Failure(activated.Error());
        }

        if (auto painted = app.UpdatePaintCache(Geometry::Root(viewport, {}), 1); !painted) {
            return Result<TextLabel*>::Failure(painted.Error());
        }

        if (Element* root = app.GetRoot().Get()) {
            if (TextLabel* sample = FindKeyViewSample(*root, viewport)) {
                return Result<TextLabel*>::Success(sample);
            }
        }
    }

    return Result<TextLabel*>::Failure(ErrorCode::NotFound);
}

bool PressTextKeyViewer(Application& app, Vec2 point) noexcept {
    const bool moved = static_cast<bool>(app.RoutePointer({PointerEventType::Move, point}));
    (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl));
    (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt));
    auto pressed = app.RouteKey(0, input::InputEvent::KeyDown(input::Key::K));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::K));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl));
    return moved && pressed && pressed.Value();
}

Result<void> CaptureTextKeyViewer(Allocator& allocator, UiRenderer& renderer,
                                  const SharedPtr<DockManager>& area, VectorImageAtlas& icons,
                                  FontText& font, Span<const StringView> tabs,
                                  const SharedPtr<TextShaper>& shaper, uint32 width,
                                  uint32 height) noexcept {
    auto target = renderer.CreateRenderTarget(width, height, UiTextureSampling::Image);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
    if (!host) {
        return Result<void>::Failure(host.Error());
    }

    if (auto added = host.Value()->TryAddSlot(area, 0); !added) {
        return added;
    }

    app.SetRoot(host.Value());
    app.SetVectorImageResolver(&icons);
    ROCKS_ON_SCOPE_EXIT {
        app.SetRoot({});
    };
    const Vec2 size(static_cast<float>(width), static_cast<float>(height));
    const Geometry viewport = Geometry::Root(size, {});
    app.BeginFrame();
    auto sample = ShowKeyViewSample(app, *area, tabs, size);
    if (!sample) {
        return Result<void>::Failure(sample.Error());
    }

    auto viewer = TextKeyViewer::Attach(app, allocator, shaper);
    if (!viewer) {
        return Result<void>::Failure(viewer.Error());
    }

    auto bounds = sample.Value()->GetGeometry().WindowBounds();
    if (!bounds ||
        !PressTextKeyViewer(app, (bounds.Value().min + bounds.Value().max) * KeyViewSampleHalf) ||
        !app.IsToolTipOpen(0)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 툴팁 층을 배치하고 그린다(지연 없이 열리지만 테마의 나타남 페이드는 따른다 — 첫 프레임은
    // 투명이고 1초 뒤 프레임이 불투명하다).
    clock.Advance(CaptureFrameSeconds);
    app.BeginFrame();
    if (auto arranged = app.PrepareLayout(viewport, 1); !arranged) {
        return arranged;
    }

    clock.Advance(1.0);
    app.BeginFrame();
    if (auto arranged = app.PrepareLayout(viewport, 1); !arranged) {
        return arranged;
    }

    Array<uint8> rgba(allocator);
    auto rendered = Render(allocator, renderer, target.Value(), app, app.GetRoot(), icons, font,
                           width, height, 0, nullptr, rgba);
    if (!rendered) {
        return rendered;
    }

    return WritePpm(allocator, "Gallery-TextKeyViewer.ppm", rgba.View(), width, height);
}

} // namespace rocks::ui::gallery
