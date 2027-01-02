#include "ScreenCanvasSample.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Font/EngineFontAssets.h>
#include <ScreenCanvas/ScreenCanvas.h>
#include <ScreenCanvas/ScreenCanvasSubsystem.h>
#include <ScreenCanvas/ScreenHitEvent.h>
#include <World/Actor.generated.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace sandbox {

using namespace rocks;

namespace ScreenCanvasSample_cpp {

namespace {

constexpr LogCategory LogScreenCanvasSample{"Sandbox.ScreenCanvas"};
constexpr LinearColor Yellow{1.0f, 0.8f, 0.1f, 1.0f};
constexpr LinearColor Green{0.1f, 0.9f, 0.3f, 1.0f};
constexpr LinearColor Panel{0.0f, 0.0f, 0.0f, 0.6f};
constexpr float Margin = 24.0f;
constexpr double DegreesPerSecond = 45.0;

constexpr Vec2 SignSize{240.0f, 96.0f};
constexpr LinearColor SignColor{0.05f, 0.1f, 0.3f, 1.0f};

Box2<float> RectAt(Vec2 position, Vec2 size) noexcept {
    return Box2<float>(position, position + size);
}

// 바탕 위의 팻말이다. 화면과 render target에 같은 함수로 그린다.
void DrawSign(ScreenCanvas& canvas, int64 seconds) noexcept {
    canvas.DrawBox(RectAt(Vec2(4, 4), SignSize - Vec2(8, 8)), LinearColor::White(), 2.0f);
    const ScreenVertex corner[] = {{.position = {8, 88}, .color = {1, 0, 0, 1}},
                                   {.position = {8, 40}, .color = {0, 1, 0, 1}},
                                   {.position = {56, 88}, .color = {0, 0, 1, 1}}};
    canvas.FillTriangles(corner);
    canvas.FillPolygon(Vec2(200, 56), Vec2(24, 24), 48, {0.1f, 0.9f, 0.3f, 0.5f});
    SystemAllocator allocator;
    if (auto words = TryFormat(allocator, "Gate {}", seconds); words) {
        canvas.DrawText(words.Value().View(), SignSize * 0.5f,
                        {.scale = 2.0f, .centerX = true, .centerY = true, .shadow = true});
    }
}

} // namespace

} // namespace ScreenCanvasSample_cpp

ScreenCanvasSample::ScreenCanvasSample(Allocator& allocator) noexcept : Actor(allocator) {
    PrimaryTick().tick = true;
}

void ScreenCanvasSample::Follow(const Vec3d& center, double halfSize) noexcept {
    center_ = center;
    halfSize_ = halfSize;
}

Result<void> ScreenCanvasSample::OnAwake() noexcept {
    using namespace ScreenCanvasSample_cpp;
    auto* canvases = GetWorld().GetSubsystem<ScreenCanvasSubsystem>();
    if (canvases == nullptr) {
        Log::Error(LogScreenCanvasSample, "The world has no screen canvas subsystem");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    const AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    if (manager != nullptr) {
        // 기본 맵은 쿠킹 없이도 돈다. 없으면 그림만 뺀다.
        const auto found = manager->FindByPath("/Game/Textures/T_MaterialChecker");
        texture_ = found ? found.Value() : AssetId{};
    }

    if (auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>(); scene != nullptr) {
        RenderTargetTextureDesc desc;
        desc.sizeX = static_cast<uint32>(SignSize.x);
        desc.sizeY = static_cast<uint32>(SignSize.y);
        if (auto made = scene->RenderTargets().Create(desc); made) {
            sign_ = made.Value();
        }
    }

    return canvases->AddSource(*this);
}

void ScreenCanvasSample::OnTick(const TickContext& context) noexcept {
    seconds_ += context.deltaSeconds;
    UpdateSign();
}

void ScreenCanvasSample::UpdateSign() noexcept {
    using namespace ScreenCanvasSample_cpp;
    const int64 now = static_cast<int64>(seconds_);
    if (sign_.IsNull() || now == signSeconds_) {
        return;
    }

    signSeconds_ = now;
    auto* const scene = GetWorld().GetSubsystem<RenderSceneSubsystem>();
    auto* const canvases = GetWorld().GetSubsystem<ScreenCanvasSubsystem>();
    Result<void> cleared = scene->RenderTargets().Clear(sign_, SignColor);
    const Result<uint64> drawn = canvases->DrawToRenderTarget(
        sign_, [now](ScreenCanvas& canvas) noexcept { DrawSign(canvas, now); });
    if (!cleared || !drawn) {
        Log::Error(LogScreenCanvasSample, "The sign could not be drawn: {Error}",
                   ErrorCodeName(cleared ? drawn.Error() : cleared.Error()));
        (void)scene->RenderTargets().Release(sign_);
        sign_ = {};
    }
}

void ScreenCanvasSample::OnDestroy(EndPlayReason) noexcept {
    if (auto* canvases = GetWorld().GetSubsystem<ScreenCanvasSubsystem>(); canvases != nullptr) {
        // OnAwake가 실패했으면 목록에 없다.
        (void)canvases->RemoveSource(*this);
    }

    auto* const scene = GetWorld().GetSubsystem<RenderSceneSubsystem>();
    if (scene != nullptr && !sign_.IsNull()) {
        (void)scene->RenderTargets().Release(sign_);
        sign_ = {};
    }
}

void ScreenCanvasSample::DrawScreen(ScreenCanvas& canvas) noexcept {
    DrawTracking(canvas);
    DrawWords(canvas);
    DrawShapes(canvas);
    DrawBlends(canvas);
    DrawButton(canvas);
    DrawSigns(canvas);
    DrawImages(canvas);
}

void ScreenCanvasSample::DrawSigns(ScreenCanvas& canvas) const noexcept {
    using namespace ScreenCanvasSample_cpp;
    if (sign_.IsNull()) {
        return;
    }

    // 왼쪽은 바로 그린 것, 오른쪽은 render target이다. 색과 글자가 같아 보여야 한다.
    const Vec2 corner(canvas.Size().x * 0.5f - SignSize.x - 8.0f, Margin);
    canvas.DrawTexture(sign_, RectAt(corner + Vec2(SignSize.x + 16.0f, 0), SignSize));
    const auto moved = canvas.Transform({1, 0, 0, 1, corner.x, corner.y});
    canvas.FillRect(RectAt({}, SignSize), SignColor);
    DrawSign(canvas, signSeconds_);
}

void ScreenCanvasSample::DrawTracking(ScreenCanvas& canvas) const noexcept {
    using namespace ScreenCanvasSample_cpp;
    const Vec2 middle = canvas.Size() * 0.5f;
    canvas.DrawLine(middle - Vec2(12, 0), middle + Vec2(12, 0), LinearColor::White(), 2.0f);
    canvas.DrawLine(middle - Vec2(0, 12), middle + Vec2(0, 12), LinearColor::White(), 2.0f);

    // 상자의 모서리 열둘이 그려진 물체의 모서리와 겹쳐야 한다.
    constexpr uint32 CornerCount = 8;
    ScreenPoint corners[CornerCount];
    for (uint32 index = 0; index < CornerCount; ++index) {
        corners[index] = canvas.Project(center_ + Vec3d((index & 1) != 0 ? halfSize_ : -halfSize_,
                                                        (index & 2) != 0 ? halfSize_ : -halfSize_,
                                                        (index & 4) != 0 ? halfSize_ : -halfSize_));
    }

    for (uint32 index = 0; index < CornerCount; ++index) {
        for (uint32 axis = 1; axis < CornerCount; axis <<= 1) {
            if ((index & axis) == 0 && corners[index].inFront && corners[index | axis].inFront) {
                canvas.DrawLine(corners[index].position, corners[index | axis].position, Yellow);
            }
        }
    }

    const ScreenPoint top = canvas.Project(center_ + Vec3d(0.0, 0.0, halfSize_));
    if (top.inFront) {
        canvas.DrawText("Target", top.position - Vec2(0.0f, 30.0f),
                        {.scale = 1.5f, .color = Yellow, .centerX = true, .shadow = true});
    }
}

void ScreenCanvasSample::DrawWords(ScreenCanvas& canvas) const noexcept {
    using namespace ScreenCanvasSample_cpp;
    // 잰 크기에 꼭 맞는 판이다.
    SystemAllocator allocator;
    auto formatted = TryFormat(allocator, "Seconds {}", static_cast<int64>(seconds_));
    if (!formatted) {
        return;
    }

    const String& words = formatted.Value();

    const ScreenTextOptions large{.scale = 2.0f, .color = Green};
    const Vec2 place(Margin, Margin);
    const Vec2 size = canvas.MeasureText(words.View(), large);
    canvas.FillRect(RectAt(place, size), Panel);
    canvas.DrawBox(RectAt(place, size), Green);
    canvas.DrawText(words.View(), place, large);

    ScreenTextOptions outlined{.scale = 2.0f};
    outlined.font.outline.size = 2.0f;
    outlined.font.outline.color = ui::ColorRef::Specified({0.8f, 0.0f, 0.0f, 1.0f});
    canvas.DrawText("Outline", Vec2(Margin, Margin + 50.0f), outlined);

    constexpr float WrapWidth = 180.0f;
    const ScreenTextOptions wrapped{.wrapWidth = WrapWidth};
    constexpr StringView Long = "Long words wrap at the width of this box and stay inside it.";
    const Vec2 below(Margin, Margin + 100.0f);
    canvas.DrawBox(RectAt(below, Vec2(WrapWidth, canvas.MeasureText(Long, wrapped).y)),
                   LinearColor::White(), 1.0f, 4.0f);
    canvas.DrawText(Long, below, wrapped);

    // 거리장으로 미리 구운 글꼴이다. 크게 그려도 가장자리가 또렷해야 한다.
    ScreenTextOptions baked{.scale = 3.0f, .color = Yellow, .shadow = true};
    baked.font.font = {EngineTextFontId.value};
    baked.font.outline.size = 2.0f;
    canvas.DrawText("Prebaked", Vec2(Margin, Margin + 190.0f), baked);
}

void ScreenCanvasSample::DrawShapes(ScreenCanvas& canvas) const noexcept {
    using namespace ScreenCanvasSample_cpp;
    const Vec2 corner(Margin, canvas.Size().y - Margin - 80.0f);
    canvas.FillPolygon(corner + Vec2(40, 40), Vec2(40, 40), 48, Green);
    const Vec2 triangle[] = {corner + Vec2(100, 80), corner + Vec2(140, 0), corner + Vec2(180, 80)};
    canvas.FillTriangles(Span<const Vec2>(triangle), Yellow);
    // 반투명한 테두리의 모서리가 진해지지 않아야 한다.
    canvas.DrawBox(RectAt(corner + Vec2(205, 5), Vec2(70, 70)), {1.0f, 1.0f, 1.0f, 0.4f}, 10.0f);
    canvas.DrawBrush(ui::Brush::RoundedBox(Panel, 16.0f, LinearColor::White(), 2.0f),
                     RectAt(corner + Vec2(300, 0), Vec2(80, 80)));

    // 가운데를 축으로 도는 사각형을 반만 남긴다.
    const Vec2 middle = corner + Vec2(440, 40);
    const float angle = math::DegreesToRadians(static_cast<float>(seconds_ * DegreesPerSecond));
    const float sine = math::Sin(angle);
    const float cosine = math::Cos(angle);
    const auto clip = canvas.Clip(RectAt(middle - Vec2(40, 40), Vec2(80, 40)));
    const auto turn = canvas.Transform({cosine, -sine, sine, cosine, middle.x, middle.y});
    canvas.FillRect(RectAt(Vec2(-28, -28), Vec2(56, 56)), Yellow);
}

void ScreenCanvasSample::DrawBlends(ScreenCanvas& canvas) const noexcept {
    using namespace ScreenCanvasSample_cpp;
    constexpr float Side = 48.0f;
    const Vec2 corner = canvas.Size() - Vec2(Margin + Side * ui::PaintBlendCount, Margin + Side);
    // 꼭짓점의 색이 안에서 고르게 섞여야 한다.
    const ScreenVertex gradient[] = {{.position = corner - Vec2(0, 20), .color = {1, 0, 0, 1}},
                                     {.position = corner + Vec2(60, -100), .color = {0, 1, 0, 1}},
                                     {.position = corner + Vec2(120, -20), .color = {0, 0, 1, 1}}};
    canvas.FillTriangles(gradient);

    // 위는 밝고 아래는 어두운 띠 위에 반투명한 초록을 섞는 방법마다 한 칸씩 칠한다: Translucent,
    // Opaque, Additive, Modulate, AlphaComposite, AlphaHoldout. 단색이면 둘째와 다섯째는 첫째와
    // 같고, 마지막은 어두워지기만 한다.
    const Vec2 strip(Side * ui::PaintBlendCount, Side * 0.5f);
    canvas.FillRect(RectAt(corner, strip), {0.8f, 0.6f, 0.4f, 1.0f});
    canvas.FillRect(RectAt(corner + Vec2(0, strip.y), strip), {0.1f, 0.1f, 0.2f, 1.0f});
    const LinearColor tint{Green.r, Green.g, Green.b, 0.6f};
    for (uint32 index = 0; index < ui::PaintBlendCount; ++index) {
        const Vec2 min = corner + Vec2(static_cast<float>(index) * Side + 6.0f, 6.0f);
        const Vec2 max = min + Vec2(Side - 12.0f, Side - 12.0f);
        const ScreenVertex cell[] = {{min, tint}, {{max.x, min.y}, tint}, {max, tint}, {min, tint},
                                     {max, tint}, {{min.x, max.y}, tint}};
        canvas.FillTriangles(cell, static_cast<ui::PaintBlend>(index));
    }
}

void ScreenCanvasSample::DrawImages(ScreenCanvas& canvas) const noexcept {
    using namespace ScreenCanvasSample_cpp;
    if (texture_.IsNull()) {
        return;
    }

    constexpr float Side = 96.0f;
    const Vec2 corner(canvas.Size().x - Margin - Side, Margin);
    canvas.DrawTexture(texture_, RectAt(corner, Vec2(Side, Side)));
    canvas.DrawTexture(texture_, RectAt(corner + Vec2(0, 140), Vec2(Side, Side)),
                       {.color = Green, .rotation = 45.0f});
}

void ScreenCanvasSample::DrawButton(ScreenCanvas& canvas) const noexcept {
    using namespace ScreenCanvasSample_cpp;
    // 가리키면 밝아지고 누르는 동안 초록이다. 커서가 보일 때나 손가락으로 누른다.
    const Box2<float> button = RectAt(
        Vec2(canvas.Size().x * 0.5f - 90.0f, canvas.Size().y - Margin - 40.0f), Vec2(180, 40));
    const float shade = pointing_ > 0 ? 0.4f : 0.1f;
    canvas.FillRect(button, pressing_ > 0 ? Green : LinearColor{shade, shade, shade, 0.9f});
    canvas.DrawBox(button, LinearColor::White());
    SystemAllocator allocator;
    if (auto words = TryFormat(allocator, "Clicks: {}", clicks_); words) {
        canvas.DrawText(words.Value().View(), (button.min + button.max) * 0.5f,
                        {.centerX = true, .centerY = true});
    }

    canvas.AddHitArea("Count", button);
}

void ScreenCanvasSample::OnHitArea(const ScreenHitEvent& event) noexcept {
    switch (event.kind) {
    case ScreenHitEventKind::Pressed:
        ++pressing_;
        break;
    case ScreenHitEventKind::Released:
        --pressing_;
        clicks_ += event.inside && !event.cancelled ? 1 : 0;
        break;
    case ScreenHitEventKind::Entered:
        ++pointing_;
        break;
    case ScreenHitEventKind::Left:
        --pointing_;
        break;
    }
}

Result<void> SpawnScreenCanvasSample(World& world, const Vec3d& center, double halfSize) noexcept {
    auto actor = world.SpawnActor<ScreenCanvasSample>();
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    return world.With<ScreenCanvasSample>(actor.Value(), [&](ScreenCanvasSample& sample) noexcept {
        sample.Follow(center, halfSize);
        return Result<void>::Success();
    });
}

} // namespace sandbox
