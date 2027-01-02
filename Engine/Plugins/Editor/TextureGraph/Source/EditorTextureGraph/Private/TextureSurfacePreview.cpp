#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureSurfacePreview.h"

#include "EditorTextureGraphLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <TextureGraphTools/TextureOutputEncode.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 표면에 입히는 그림의 한 변이다.
constexpr uint32 SurfaceMapTexels = 512;
// 그림의 긴 변이다. 끄는 동안은 한 프레임에 그릴 수 있게 작다.
constexpr uint32 SurfacePictureTexels = 640;
constexpr uint32 SurfaceDragTexels = 320;
constexpr uint32 SurfaceSamples = 2;
constexpr float SurfaceRowGap = 6.0f;

constexpr TextLiteral SphereText = Loc("TextureGraph.Editor.Surface.Sphere", "Sphere");
constexpr TextLiteral CubeText = Loc("TextureGraph.Editor.Surface.Cube", "Cube");
constexpr TextLiteral CylinderText = Loc("TextureGraph.Editor.Surface.Cylinder", "Cylinder");
constexpr TextLiteral PlaneText = Loc("TextureGraph.Editor.Surface.Plane", "Plane");

} // namespace

TextureSurfacePreview::TextureSurfacePreview(Allocator& allocator) noexcept
    : allocator_(allocator), maps_(allocator), picture_(allocator), pixels_(allocator) {
}

TextureSurfacePreview::~TextureSurfacePreview() noexcept {
    Stop();
}

Result<void> TextureSurfacePreview::MakeShapeRow(SharedPtr<ui::Element>& out) noexcept {
    auto shapes = SharedPtr<ui::SegmentedControl>::TryMake(allocator_, allocator_, args_.shaper);
    if (!shapes) {
        return Result<void>::Failure(shapes.Error());
    }

    const ui::SegmentOption options[] = {
        {.value = static_cast<uint64>(TextureSurfaceShape::Sphere), .text = Text(SphereText)},
        {.value = static_cast<uint64>(TextureSurfaceShape::Cube), .text = Text(CubeText)},
        {.value = static_cast<uint64>(TextureSurfaceShape::Cylinder), .text = Text(CylinderText)},
        {.value = static_cast<uint64>(TextureSurfaceShape::Plane), .text = Text(PlaneText)}};
    if (auto ready = shapes.Value()->Initialize({.options = options}); !ready) {
        return ready;
    }

    // 줄과 그림은 한 상자에 있어 함께 사라진다. 그래도 약하게 잡는다.
    shapes.Value()->SetOnValueChanged(ui::SegmentedControl::ValueHandler::CreateLambda(
        [weak = WeakPtr<TextureSurfaceCanvas>(canvas_)](uint64 value) noexcept {
            if (const SharedPtr<TextureSurfaceCanvas> canvas = weak.Lock()) {
                canvas->SetShape(static_cast<TextureSurfaceShape>(value));
            }
        }));
    out = SharedPtr<ui::Element>(shapes.Value());
    return Result<void>::Success();
}

Result<void> TextureSurfacePreview::Start(const Args& args) noexcept {
    args_ = args;
    auto canvas = SharedPtr<TextureSurfaceCanvas>::TryMake(allocator_, allocator_);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!canvas || !column) {
        return Result<void>::Failure(!canvas ? canvas.Error() : column.Error());
    }

    canvas_ = Move(canvas.Value());
    SharedPtr<ui::Element> shapes;
    if (auto made = MakeShapeRow(shapes); !made) {
        return made;
    }

    if (auto added =
            column.Value()->TryAddSlot(shapes, {.before = SurfaceRowGap, .after = SurfaceRowGap});
        !added) {
        return added;
    }

    if (auto added = column.Value()->TryAddSlot(canvas_, ui::Fill(1)); !added) {
        return added;
    }

    canvas_->SetOnViewChanged(
        Delegate<void()>::CreateLambda([this]() noexcept { isDirty_ = true; }));
    panel_ = SharedPtr<ui::Element>(column.Value());
    return Result<void>::Success();
}

void TextureSurfacePreview::ReleaseTexture() noexcept {
    if (canvas_) {
        canvas_->Show(ui::NoUiTexture);
    }

    if (args_.renderer != nullptr && texture_ != ui::NoUiTexture) {
        args_.renderer->ReleaseTexture(texture_);
    }

    texture_ = ui::NoUiTexture;
}

void TextureSurfacePreview::Stop() noexcept {
    for (Map& map : maps_) {
        map.job.Cancel(args_.gpu);
    }

    maps_.Clear();
    ReleaseTexture();
    if (canvas_) {
        canvas_->SetOnViewChanged({});
    }

    canvas_.Reset();
    panel_.Reset();
    isTabShown_ = {};
    args_ = {};
}

bool TextureSurfacePreview::IsShown() const noexcept {
    return canvas_ && canvas_->FindUiHostServices() != nullptr &&
           (!isTabShown_.IsBound() || isTabShown_.Execute());
}

bool TextureSurfacePreview::NeedsMaps(uint64 stamp) const noexcept {
    return seen_ != stamp && IsShown();
}

bool TextureSurfacePreview::NeedsFrames(uint64 stamp) const noexcept {
    if (!IsShown()) {
        return false;
    }

    for (const Map& map : maps_) {
        if (map.job.IsWorking()) {
            return true;
        }
    }

    return seen_ != stamp || NeedsDraw();
}

bool TextureSurfacePreview::NeedsDraw() const noexcept {
    if (!IsShown()) {
        return false;
    }

    const Vec2 area = canvas_->GetGeometry().size;
    return area.x >= 1.0f && area.y >= 1.0f && (isDirty_ || !(area == drawnArea_));
}

void TextureSurfacePreview::ForgetSignatures() noexcept {
    for (Map& map : maps_) {
        map.hasSignature = false;
    }
}

TextureSurfacePreview::Map* TextureSurfacePreview::FindMap(Guid node) noexcept {
    for (Map& map : maps_) {
        if (map.node == node) {
            return &map;
        }
    }

    return nullptr;
}

Result<void>
TextureSurfacePreview::UpdateMaps(uint64 stamp, texturegraph::TextureGraphEvaluator& evaluator,
                                  Span<const texturegraph::TextureGraphOutput> outputs) noexcept {
    seen_ = stamp;
    auto sources = FindTextureSurfaceSources(allocator_, outputs);
    if (!sources) {
        return Result<void>::Failure(sources.Error());
    }

    for (usize slot = 0; slot < TextureSurfaceSlotCount; ++slot) {
        const TextureSurfaceSource& source = sources.Value().slots[slot];
        const Guid node = source.IsSet() ? outputs[source.output].node : Guid{};
        isDirty_ = isDirty_ || node != slotNodes_[slot] || source.channel != slotChannels_[slot];
        slotNodes_[slot] = node;
        slotChannels_[slot] = source.channel;
    }

    // 자리에서 빠진 출력은 놓는다.
    for (usize at = maps_.Size(); at > 0; --at) {
        bool isUsed = false;
        for (const Guid node : slotNodes_) {
            isUsed = isUsed || node == maps_[at - 1].node;
        }

        if (!isUsed) {
            maps_[at - 1].job.Cancel(args_.gpu);
            (void)maps_.TryRemoveAt(at - 1);
        }
    }

    for (const Guid node : slotNodes_) {
        if (node == Guid{}) {
            continue;
        }

        Map* map = FindMap(node);
        if (map == nullptr) {
            auto added = maps_.TryEmplaceBack(allocator_);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            map = added.Value();
            map->node = node;
        }

        // 계산하지 못하는 까닭은 큰 그림과 노드 표지가 보인다.
        texturegraph::TextureGraphProblem problem;
        uint64 signature = 0;
        if (!evaluator.Sign(node, signature, problem) ||
            (map->hasSignature && map->signature == signature)) {
            continue;
        }

        const Result<void> started =
            map->job.Start(node, SurfaceMapTexels, SurfaceMapTexels, evaluator, args_.gpu,
                           allocator_, map->image, problem);
        map->hasSignature = started.IsOk();
        map->signature = signature;
        isDirty_ = isDirty_ || !map->job.IsWorking();
    }

    return Result<void>::Success();
}

void TextureSurfacePreview::Collect() noexcept {
    for (Map& map : maps_) {
        if (!map.job.IsWorking()) {
            continue;
        }

        auto done = map.job.Poll(*args_.gpu, map.image);
        if (!done) {
            // 다음 UpdateMaps가 CPU로 다시 계산한다.
            map.hasSignature = false;
            seen_ = 0;
        }

        isDirty_ = isDirty_ || (done && done.Value());
    }
}

void TextureSurfacePreview::Draw() noexcept {
    if (!NeedsDraw()) {
        return;
    }

    const Vec2 area = canvas_->GetGeometry().size;
    isDirty_ = false;
    drawnArea_ = area;
    const bool isDragging = canvas_->IsDragging();
    const uint32 longest = isDragging ? SurfaceDragTexels : SurfacePictureTexels;
    const float scale = static_cast<float>(longest) / math::Max(area.x, area.y);
    const uint32 width = math::Max(static_cast<uint32>(area.x * scale), 1u);
    const uint32 height = math::Max(static_cast<uint32>(area.y * scale), 1u);
    if (auto drawn = DrawAt(width, height, isDragging ? 1 : SurfaceSamples); !drawn) {
        Log::Warning(LogEditorTextureGraph, "The 3D texture preview could not be drawn ({Error})",
                     ErrorCodeName(drawn.Error()));
    }
}

Result<void> TextureSurfacePreview::DrawAt(uint32 width, uint32 height, uint32 samples) noexcept {
    ++draws_;
    TextureSurfaceMaps maps;
    for (usize slot = 0; slot < TextureSurfaceSlotCount; ++slot) {
        const Map* map = slotNodes_[slot] != Guid{} ? FindMap(slotNodes_[slot]) : nullptr;
        maps.slots[slot] = {.image = map != nullptr ? &map->image : nullptr,
                            .channel = slotChannels_[slot]};
    }

    TextureSurfaceView view = canvas_->View();
    view.samples = samples;
    if (auto drawn =
            DrawTextureSurface(allocator_, args_.scheduler, view, maps, width, height, picture_);
        !drawn) {
        return drawn;
    }

    if (args_.renderer == nullptr) {
        return Result<void>::Success();
    }

    const auto format = texturegraph::TextureOutputFormatOf(texturegraph::TextureOutputKind::Color);
    if (auto encoded = texturegraph::EncodeTextureOutput(picture_, width, height, format, pixels_);
        !encoded) {
        return encoded;
    }

    if (texture_ != ui::NoUiTexture && (textureWidth_ != width || textureHeight_ != height)) {
        ReleaseTexture();
    }

    if (texture_ != ui::NoUiTexture) {
        return args_.renderer->UpdateTexture(texture_, pixels_.View());
    }

    auto made = args_.renderer->CreateTexture({.width = width,
                                               .height = height,
                                               .format = ui::UiTextureFormat::Rgba8Srgb,
                                               .usage = ui::UiTextureUsage::Dynamic},
                                              pixels_.View());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    texture_ = made.Value();
    textureWidth_ = width;
    textureHeight_ = height;
    canvas_->Show(texture_);
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
