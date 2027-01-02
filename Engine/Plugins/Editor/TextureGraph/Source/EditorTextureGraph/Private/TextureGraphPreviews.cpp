#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureGraphPreviews.h"

#include "EditorTextureGraphLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <Platform/Clock.h>
#include <TextureGraphTools/TextureGraphEvaluator.h>
#include <TextureGraphTools/TextureGraphNodeRegistry.h>
#include <TextureGraphTools/TextureGraphOutput.h>
#include <TextureGraphTools/TextureNodeType.h>
#include <TextureGraphTools/TextureOutputEncode.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

using texturegraph::TextureGraphEvaluator;
using texturegraph::TextureGraphOutput;
using texturegraph::TextureGraphProblem;
using texturegraph::TextureGraphProblemKind;
using texturegraph::TextureNodeOp;
using texturegraph::TextureNodeType;

// 노드 안 그림이 보이는 크기와 계산하는 크기다.
constexpr float NodePreviewSize = 96.0f;
constexpr uint32 NodePreviewTexels = 128;
// 큰 그림의 긴 변이다.
constexpr uint32 MainPreviewTexels = 512;
constexpr float MainPreviewMinSize = 128.0f;
// 미리보기가 읽는 텍스처의 가장 큰 변이다.
constexpr uint32 PreviewSourceTexels = 1024;
// 한 프레임에 작은 그림에 쓰는 시간이다. 이 시간이 지나면 남은 그림은 다음 프레임에 한다.
constexpr uint64 NodePreviewBudgetNanoseconds = 8'000'000;
constexpr float PreviewCaptionGap = 6.0f;

constexpr TextLiteral HistogramRangeText =
    Loc("TextureGraph.Editor.HistogramRange", "Min {Min}   Max {Max}   Average {Average}");

const nodegraph::GraphNode* FindDocumentNode(const nodegraph::GraphReadView& view, Guid node,
                                             Guid& graph) noexcept {
    for (const nodegraph::Graph& each : view.Document().graphs) {
        if (const nodegraph::GraphNode* found = view.FindNode(each, node)) {
            graph = each.id;
            return found;
        }
    }

    return nullptr;
}

} // namespace

TextureGraphPreviews::TextureGraphPreviews(Allocator& allocator,
                                           const TextureGraphPreviewsArgs& args) noexcept
    : allocator_(allocator), args_(args),
      loader_(allocator, *args.packages, PreviewSourceTexels, args.bakery), image_(allocator),
      pixels_(allocator), pictures_(allocator), mainPixels_(allocator), surface_(allocator) {
}

TextureGraphPreviews::~TextureGraphPreviews() noexcept {
    Stop();
}

Result<void> TextureGraphPreviews::Start() noexcept {
    if (args_.nodes == nullptr || !args_.model || args_.document == nullptr || !args_.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto made = MakeMainPanel(); !made) {
        return made;
    }

    if (auto made = MakeHistogramPanel(); !made) {
        return made;
    }

    if (auto started = surface_.Start({.scheduler = args_.scheduler,
                                       .gpu = args_.gpu,
                                       .renderer = args_.renderer,
                                       .shaper = args_.shaper});
        !started) {
        return started;
    }

    revision_ = args_.document->Revision();
    started_ = true;
    return Result<void>::Success();
}

Result<void> TextureGraphPreviews::MakeMainPanel() noexcept {
    auto image = SharedPtr<TexturePreviewImage>::TryMake(allocator_, allocator_, args_.shaper,
                                                         MainPreviewMinSize);
    auto label =
        ui::MakePlainLabel(allocator_, args_.shaper, ui::BlankIfEmpty(Text()), ui::NormalFontSize);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!image || !label || !column) {
        return Result<void>::Failure(!image   ? image.Error()
                                     : !label ? label.Error()
                                              : column.Error());
    }

    if (auto added = column.Value()->TryAddSlot(
            label.Value(), {.before = PreviewCaptionGap, .after = PreviewCaptionGap});
        !added) {
        return added;
    }

    if (auto added = column.Value()->TryAddSlot(image.Value(), ui::Fill(1)); !added) {
        return added;
    }

    mainImage_ = Move(image.Value());
    mainImage_->SetZoomable(true);
    main_.element = WeakPtr<TexturePreviewImage>(mainImage_);
    caption_ = Move(label.Value());
    panel_ = SharedPtr<ui::Element>(column.Value());
    return Result<void>::Success();
}

Result<void> TextureGraphPreviews::MakeHistogramPanel() noexcept {
    auto view = SharedPtr<TextureHistogramView>::TryMake(allocator_, allocator_);
    auto label =
        ui::MakePlainLabel(allocator_, args_.shaper, ui::BlankIfEmpty(Text()), ui::NormalFontSize);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!view || !label || !column) {
        return Result<void>::Failure(!view    ? view.Error()
                                     : !label ? label.Error()
                                              : column.Error());
    }

    if (auto added = column.Value()->TryAddSlot(
            label.Value(), {.before = PreviewCaptionGap, .after = PreviewCaptionGap});
        !added) {
        return added;
    }

    if (auto added = column.Value()->TryAddSlot(view.Value(), ui::Fill(1)); !added) {
        return added;
    }

    histogramView_ = Move(view.Value());
    histogramLabel_ = Move(label.Value());
    histogramPanel_ = SharedPtr<ui::Element>(column.Value());
    return Result<void>::Success();
}

void TextureGraphPreviews::Stop() noexcept {
    started_ = false;
    for (Picture& picture : pictures_) {
        ReleaseTexture(picture);
    }

    pictures_.Clear();
    ReleaseTexture(main_);
    main_ = {};
    mainPixels_.Reset();
    surface_.Stop();
    loader_.Clear();
    mainImage_.Reset();
    caption_.Reset();
    panel_.Reset();
    histogramView_.Reset();
    histogramLabel_.Reset();
    histogramPanel_.Reset();
    args_.model.Reset();
    args_.document = nullptr;
    args_.renderer = nullptr;
    args_.gpu = nullptr;
    args_.bakery = nullptr;
}

void TextureGraphPreviews::ReleaseTexture(Picture& picture) noexcept {
    picture.job.Cancel(args_.gpu);
    if (const SharedPtr<TexturePreviewImage> element = picture.element.Lock()) {
        element->Clear();
    }

    if (args_.renderer != nullptr && picture.texture != ui::NoUiTexture) {
        args_.renderer->ReleaseTexture(picture.texture);
    }

    picture.texture = ui::NoUiTexture;
}

bool TextureGraphPreviews::HasBody(const nodegraph::GraphNode& node) const noexcept {
    if (!started_) {
        return false;
    }

    // 값 하나인 노드는 값 칸이 이미 결과를 보인다.
    const TextureNodeType* type = args_.nodes->Catalog().Find(node.type);
    return type != nullptr && !texturegraph::IsTextureValueNode(type->op) &&
           texturegraph::HasTextureImage(type->op);
}

Vec2 TextureGraphPreviews::BodySize() const noexcept {
    return {NodePreviewSize, NodePreviewSize};
}

Result<SharedPtr<ui::Element>> TextureGraphPreviews::MakeBody(Guid node) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto element = SharedPtr<TexturePreviewImage>::TryMake(allocator_, allocator_, args_.shaper,
                                                           NodePreviewSize);
    if (!element) {
        return Made::Failure(element.Error());
    }

    Picture* picture = nullptr;
    for (Picture& each : pictures_) {
        picture = each.node == node ? &each : picture;
    }

    if (picture == nullptr) {
        Picture added;
        added.node = node;
        if (auto pushed = pictures_.TryPushBack(Move(added)); !pushed) {
            return Made::Failure(pushed.Error());
        }

        picture = &pictures_.Last();
    }

    picture->element = WeakPtr<TexturePreviewImage>(element.Value());
    if (picture->texture != ui::NoUiTexture) {
        element.Value()->ShowTexture(picture->texture, 1.0f);
    } else {
        // 새 요소에는 앞의 까닭이 없으므로 다시 계산한다.
        picture->hasSignature = false;
        picture->checked = 0;
    }

    return Made::Success(SharedPtr<ui::Element>(Move(element.Value())));
}

void TextureGraphPreviews::NoteChanges() noexcept {
    const uint64 revision = args_.document->Revision();
    const bool textures = loader_.DropChanged();
    if (textures) {
        ++assetRevision_;
        // 지문은 에셋의 내용을 모르므로 버린다.
        main_.hasSignature = false;
        for (Picture& picture : pictures_) {
            picture.hasSignature = false;
        }

        surface_.ForgetSignatures();
    }

    if (textures || updateRequested_ || (autoUpdate_ && revision != revision_)) {
        revision_ = revision;
        updateRequested_ = false;
        ++stamp_;
    }
}

bool TextureGraphPreviews::IsStale(const Picture& picture) const noexcept {
    return picture.checked != stamp_;
}

bool TextureGraphPreviews::IsInView(Guid node) const noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    return canvas && canvas->IsNodeInView(node);
}

bool TextureGraphPreviews::NeedsFrames() const noexcept {
    if (!started_ || args_.model->IsClosed()) {
        return false;
    }

    for (const Picture& picture : pictures_) {
        if (picture.job.IsWorking()) {
            return true;
        }
    }

    return main_.job.IsWorking() || NeedsWork() || surface_.NeedsFrames(stamp_);
}

bool TextureGraphPreviews::NeedsWork() const noexcept {
    if (selectionChanged_ || updateRequested_ || IsStale(main_) || surface_.NeedsMaps(stamp_) ||
        (autoUpdate_ && args_.document->Revision() != revision_)) {
        return true;
    }

    for (const Picture& picture : pictures_) {
        if (IsStale(picture) && IsInView(picture.node)) {
            return true;
        }
    }

    return false;
}

void TextureGraphPreviews::OnSelectionChanged() noexcept {
    selectionChanged_ = true;
}

void TextureGraphPreviews::TogglePinned(Guid node) noexcept {
    pinned_ = pinned_ == node ? Guid{} : node;
    selectionChanged_ = true;
    if (const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock()) {
        canvas->SetPreviewedNode(pinned_);
    }
}

void TextureGraphPreviews::SetTiled(bool tiled) noexcept {
    if (mainImage_) {
        mainImage_->SetTiled(tiled);
    }
}

void TextureGraphPreviews::SetAutoUpdate(bool enabled) noexcept {
    autoUpdate_ = enabled;
}

void TextureGraphPreviews::SetChannel(TexturePreviewChannel channel) noexcept {
    if (channel_ == channel) {
        return;
    }

    channel_ = channel;
    if (mainPixels_.IsEmpty()) {
        return;
    }

    if (auto shown = UploadMain(); !shown) {
        Log::Warning(LogEditorTextureGraph,
                     "The channel of a texture preview could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

bool TextureGraphPreviews::IsTiled() const noexcept {
    return mainImage_ && mainImage_->IsTiled();
}

void TextureGraphPreviews::DropGone() noexcept {
    for (usize at = pictures_.Size(); at > 0; --at) {
        if (!pictures_[at - 1].element.Lock()) {
            ReleaseTexture(pictures_[at - 1]);
            (void)pictures_.TryRemoveAt(at - 1);
        }
    }
}

void TextureGraphPreviews::Update() noexcept {
    if (!started_ || args_.model->IsClosed()) {
        return;
    }

    NoteChanges();
    CollectPending(main_);
    for (Picture& picture : pictures_) {
        CollectPending(picture);
    }

    surface_.Collect();
    if (NeedsWork()) {
        Recompute();
    }

    surface_.Draw();
}

void TextureGraphPreviews::Recompute() noexcept {
    auto read = args_.model->Read();
    if (!read) {
        // 다른 편집이 문서를 잡고 있다. 다음 프레임에 다시 한다.
        return;
    }

    DropGone();
    const nodegraph::GraphReadView view = read.Value().View();
    TextureGraphEvaluator evaluator(allocator_, *args_.nodes);
    evaluator.SetLoader(&loader_);
    evaluator.SetScheduler(args_.scheduler);
    selectionChanged_ = false;
    // 다시 볼 것이 없는 그림의 문제는 그대로 둔다.
    TextureGraphProblem openProblem;
    if (auto opened = evaluator.Open(view.Document(), openProblem); !opened) {
        problem_ = openProblem;
        main_.checked = stamp_;
        main_.hasSignature = false;
        ShowFailure(main_, problem_, opened.Error());
        ShowDiagnostic(view, problem_);
        for (Picture& picture : pictures_) {
            picture.checked = stamp_;
        }

        surface_.Skip(stamp_);
        return;
    }

    UpdateMain(view, evaluator);
    UpdatePictures(view, evaluator);
    if (surface_.NeedsMaps(stamp_)) {
        UpdateSurface(evaluator);
    }
}

void TextureGraphPreviews::UpdateSurface(TextureGraphEvaluator& evaluator) noexcept {
    Array<TextureGraphOutput> outputs(allocator_);
    // 출력 설정의 문제는 큰 그림이 보인다. 여기서는 읽은 출력만 입힌다.
    TextureGraphProblem problem;
    (void)evaluator.CollectOutputs(outputs, problem);
    if (auto updated = surface_.UpdateMaps(stamp_, evaluator, outputs.View()); !updated) {
        Log::Warning(LogEditorTextureGraph,
                     "The 3D texture preview could not be computed ({Error})",
                     ErrorCodeName(updated.Error()));
    }
}

Guid TextureGraphPreviews::ChooseShown(const nodegraph::GraphReadView& view) const noexcept {
    Guid graph;
    if (pinned_ != Guid{} && FindDocumentNode(view, pinned_, graph) != nullptr) {
        return pinned_;
    }

    if (const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock()) {
        Guid selected;
        for (const Guid node : canvas->Selection()) {
            const nodegraph::GraphNode* found = FindDocumentNode(view, node, graph);
            const TextureNodeType* type =
                found != nullptr ? args_.nodes->Catalog().Find(found->type) : nullptr;
            if (type != nullptr && texturegraph::HasTextureImage(type->op)) {
                selected = node;
            }
        }

        if (selected != Guid{}) {
            return selected;
        }
    }

    // 고른 것을 지웠거나 비웠으면 앞에 보던 노드를 그대로 둔다.
    if (main_.node != Guid{} && FindDocumentNode(view, main_.node, graph) != nullptr) {
        return main_.node;
    }

    for (const nodegraph::Graph& each : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : each.nodes) {
            if (node.type == args_.nodes->Catalog().OutputType()) {
                return node.id;
            }
        }
    }

    return {};
}

void TextureGraphPreviews::UpdateMain(const nodegraph::GraphReadView& view,
                                      TextureGraphEvaluator& evaluator) noexcept {
    const Guid shown = ChooseShown(view);
    if (shown == main_.node && !IsStale(main_)) {
        return;
    }

    if (shown != main_.node) {
        main_.node = shown;
        main_.hasSignature = false;
    }

    main_.checked = stamp_;
    Array<TextureGraphOutput> outputs(allocator_);
    TextureGraphProblem outputProblem;
    const Result<void> collected = evaluator.CollectOutputs(outputs, outputProblem);
    Guid graph;
    const nodegraph::GraphNode* node = FindDocumentNode(view, shown, graph);
    if (node == nullptr) {
        problem_ = outputProblem;
        ReleaseTexture(main_);
        mainPixels_.Reset();
        ShowHistogram();
        SetCaption(Text());
        ShowDiagnostic(view, problem_);
        return;
    }

    // 출력 노드면 텍스처와 같은 비율로 보인다.
    uint32 width = MainPreviewTexels;
    uint32 height = MainPreviewTexels;
    for (const TextureGraphOutput& output : outputs) {
        if (collected && output.node == shown) {
            const uint32 longest = math::Max(output.width, output.height);
            width = math::Max(MainPreviewTexels * output.width / longest, 1u);
            height = math::Max(MainPreviewTexels * output.height / longest, 1u);
        }
    }

    const Result<void> refreshed = Refresh(main_, *node, width, height, evaluator, problem_);
    if (refreshed) {
        nodegraph::GraphNodeTitle title(allocator_);
        const bool titled = nodegraph::ReadGraphNodeTitle(view, *node, allocator_, title).IsOk();
        SetCaption(titled ? Text::FromValue(title.name.View()) : Text());
        problem_ = collected ? problem_ : outputProblem;
    }

    ShowDiagnostic(view, problem_);
}

void TextureGraphPreviews::UpdatePictures(const nodegraph::GraphReadView& view,
                                          TextureGraphEvaluator& evaluator) noexcept {
    const uint64 start = platform::MonotonicNanoseconds();
    for (Picture& picture : pictures_) {
        if (!IsStale(picture) || !IsInView(picture.node)) {
            continue;
        }

        picture.checked = stamp_;
        Guid graph;
        if (const nodegraph::GraphNode* node = FindDocumentNode(view, picture.node, graph)) {
            TextureGraphProblem problem;
            (void)Refresh(picture, *node, NodePreviewTexels, NodePreviewTexels, evaluator, problem);
        }

        if (platform::MonotonicNanoseconds() - start > NodePreviewBudgetNanoseconds) {
            return;
        }
    }
}

Result<void> TextureGraphPreviews::Refresh(Picture& picture, const nodegraph::GraphNode& node,
                                           uint32 width, uint32 height,
                                           TextureGraphEvaluator& evaluator,
                                           TextureGraphProblem& problem) noexcept {
    uint64 signature = 0;
    Result<void> done = evaluator.Sign(node.id, signature, problem);
    if (done && picture.hasSignature && picture.signature == signature &&
        picture.requestedWidth == width && picture.requestedHeight == height) {
        return done;
    }

    picture.job.Cancel(args_.gpu);
    if (done) {
        ++evaluations_;
        const TextureNodeType* type = args_.nodes->Catalog().Find(node.type);
        picture.isNormal = type != nullptr && (type->op == TextureNodeOp::NormalFromHeight ||
                                               type->op == TextureNodeOp::NormalBlend);
        picture.requestedWidth = width;
        picture.requestedHeight = height;
        done = picture.job.Start(node.id, width, height, evaluator, args_.gpu, allocator_, image_,
                                 problem);
    }

    if (done && !picture.job.IsWorking()) {
        done = Upload(picture, width, height);
    }

    if (!done) {
        picture.hasSignature = false;
        // 굽는 동안은 앞 그림을 그대로 둔다. 끝나면 NoteChanges가 다시 계산하게 한다.
        if (problem.kind != TextureGraphProblemKind::MaterialNotReady ||
            picture.texture == ui::NoUiTexture) {
            ShowFailure(picture, problem, done.Error());
        }

        return done;
    }

    picture.signature = signature;
    picture.hasSignature = true;
    return done;
}

void TextureGraphPreviews::CollectPending(Picture& picture) noexcept {
    if (!picture.job.IsWorking()) {
        return;
    }

    auto polled = picture.job.Poll(*args_.gpu, image_);
    if (polled && !polled.Value()) {
        return;
    }

    Result<void> shown = polled ? Upload(picture, picture.requestedWidth, picture.requestedHeight)
                                : Result<void>::Failure(polled.Error());
    if (!shown) {
        // 다음 Update가 CPU로 다시 계산한다.
        picture.job.UseCpuNext();
        picture.hasSignature = false;
        picture.checked = 0;
    }
}

Result<void> TextureGraphPreviews::Upload(Picture& picture, uint32 width, uint32 height) noexcept {
    if (&picture != &main_) {
        return UploadImage(picture, image_, width, height);
    }

    mainPixels_ = Move(image_);
    ShowHistogram();
    return UploadMain();
}

Result<void> TextureGraphPreviews::UploadMain() noexcept {
    const uint32 width = main_.requestedWidth;
    const uint32 height = main_.requestedHeight;
    if (channel_ == TexturePreviewChannel::Color) {
        return UploadImage(main_, mainPixels_, width, height);
    }

    texturegraph::TextureImage gray(allocator_);
    if (auto sized = gray.TryAllocate(mainPixels_.Width(), mainPixels_.Height()); !sized) {
        return sized;
    }

    for (uint32 y = 0; y < gray.Height(); ++y) {
        for (uint32 x = 0; x < gray.Width(); ++x) {
            const LinearColor& texel = mainPixels_.At(x, y);
            const float value = channel_ == TexturePreviewChannel::Red     ? texel.r
                                : channel_ == TexturePreviewChannel::Green ? texel.g
                                : channel_ == TexturePreviewChannel::Blue  ? texel.b
                                                                           : texel.a;
            gray.At(x, y) = LinearColor(value, value, value, 1.0f);
        }
    }

    return UploadImage(main_, gray, width, height);
}

void TextureGraphPreviews::ShowHistogram() noexcept {
    histogram_ = MeasureTextureHistogram(mainPixels_);
    if (!histogramView_) {
        return;
    }

    histogramView_->Show(histogram_);
    const Text text = histogram_.texels == 0
                          ? Text()
                          : Text::Format(HistogramRangeText,
                                         {{"Min", static_cast<double>(histogram_.minimum)},
                                          {"Max", static_cast<double>(histogram_.maximum)},
                                          {"Average", static_cast<double>(histogram_.average)}});
    if (auto shown = ui::BindPlainLabel(*histogramLabel_, args_.shaper, ui::BlankIfEmpty(text),
                                        ui::NormalFontSize);
        !shown) {
        Log::Warning(LogEditorTextureGraph,
                     "The range of a texture preview could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> TextureGraphPreviews::UploadImage(Picture& picture,
                                               const texturegraph::TextureImage& image,
                                               uint32 width, uint32 height) noexcept {
    // 노멀은 저장된 값 그대로, 나머지는 눈에 보이는 색으로 보인다.
    const auto format = texturegraph::TextureOutputFormatOf(
        picture.isNormal ? texturegraph::TextureOutputKind::Mask
                         : texturegraph::TextureOutputKind::Color);
    if (auto encoded = texturegraph::EncodeTextureOutput(image, width, height, format, pixels_);
        !encoded) {
        return encoded;
    }

    // 알파는 비친 바탕 때문에 색을 읽기 어려워 보이지 않는다.
    constexpr usize BytesPerPixel = 4;
    constexpr uint8 Opaque = 255;
    for (usize at = BytesPerPixel - 1; at < pixels_.Size(); at += BytesPerPixel) {
        pixels_[at] = Opaque;
    }

    const bool resized = picture.width != width || picture.height != height;
    picture.width = width;
    picture.height = height;
    if (args_.renderer == nullptr) {
        return Result<void>::Success();
    }

    if (resized) {
        ReleaseTexture(picture);
    }

    if (picture.texture != ui::NoUiTexture) {
        if (auto updated = args_.renderer->UpdateTexture(picture.texture, pixels_.View());
            !updated) {
            return updated;
        }
    } else {
        auto made = args_.renderer->CreateTexture({.width = width,
                                                   .height = height,
                                                   .format = ui::UiTextureFormat::Rgba8Srgb,
                                                   .usage = ui::UiTextureUsage::Dynamic},
                                                  pixels_.View());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        picture.texture = made.Value();
    }

    if (const SharedPtr<TexturePreviewImage> element = picture.element.Lock()) {
        element->ShowTexture(picture.texture,
                             static_cast<float>(width) / static_cast<float>(height));
    }

    return Result<void>::Success();
}

void TextureGraphPreviews::ShowFailure(Picture& picture, const TextureGraphProblem& problem,
                                       ErrorCode error) noexcept {
    ReleaseTexture(picture);
    if (&picture == &main_) {
        mainPixels_.Reset();
        ShowHistogram();
    }

    const Text reason = problem.kind != TextureGraphProblemKind::None
                            ? Text(texturegraph::TextureGraphProblemText(problem.kind))
                            : Text::FromValue(ErrorCodeName(error));
    if (const SharedPtr<TexturePreviewImage> element = picture.element.Lock()) {
        element->ShowProblem(reason);
    }

    if (&picture == &main_) {
        SetCaption(reason);
    }
}

void TextureGraphPreviews::ShowDiagnostic(const nodegraph::GraphReadView& view,
                                          const TextureGraphProblem& problem) noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    if (!canvas || (problem.kind == marked_.kind && problem.node == marked_.node)) {
        return;
    }

    StringView message = texturegraph::TextureGraphProblemText(problem.kind).Source();
    if (problem.kind == TextureGraphProblemKind::MaterialNotLoaded &&
        !loader_.MaterialProblem().IsEmpty()) {
        message = loader_.MaterialProblem();
    }

    nodegraph::GraphDiagnosticList list(allocator_);
    Guid graph;
    Result<void> shown = Result<void>::Success();
    // 굽는 중인 것은 고칠 문제가 아니라 노드에 표시하지 않는다.
    if (problem.kind != TextureGraphProblemKind::None &&
        problem.kind != TextureGraphProblemKind::MaterialNotReady &&
        FindDocumentNode(view, problem.node, graph) != nullptr) {
        shown =
            list.Add(nodegraph::GraphDiagnosticSeverity::Error, static_cast<uint32>(problem.kind),
                     Guid{}, graph, problem.node, Name(), message);
    }

    if (shown) {
        shown = canvas->SetDiagnostics(list.items.View());
    }

    if (!shown) {
        Log::Warning(LogEditorTextureGraph,
                     "The problem of a texture graph could not be marked ({Error})",
                     ErrorCodeName(shown.Error()));
        return;
    }

    marked_ = problem;
}

void TextureGraphPreviews::SetCaption(const Text& text) noexcept {
    if (!caption_ || (text.IsEmpty() && captionText_.IsEmpty()) || captionText_.IsIdentical(text)) {
        return;
    }

    captionText_ = text.Clone();
    if (auto shown =
            ui::BindPlainLabel(*caption_, args_.shaper, ui::BlankIfEmpty(text), ui::NormalFontSize);
        !shown) {
        Log::Warning(LogEditorTextureGraph,
                     "The name of a texture preview could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
