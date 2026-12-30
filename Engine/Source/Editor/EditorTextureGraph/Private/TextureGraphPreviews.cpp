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
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <Platform/Clock.h>
#include <TextureGraphGpu/TextureGraphGpuQueue.h>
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
    : allocator_(allocator), args_(args), loader_(allocator, *args.packages, PreviewSourceTexels),
      image_(allocator), pixels_(allocator), pictures_(allocator), captionText_(allocator) {
}

TextureGraphPreviews::~TextureGraphPreviews() noexcept {
    Stop();
}

Result<void> TextureGraphPreviews::Start() noexcept {
    if (args_.nodes == nullptr || !args_.model || args_.document == nullptr || !args_.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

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
    main_.element = WeakPtr<TexturePreviewImage>(mainImage_);
    caption_ = Move(label.Value());
    panel_ = SharedPtr<ui::Element>(column.Value());
    revision_ = args_.document->Revision();
    started_ = true;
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
    loader_.Clear();
    mainImage_.Reset();
    caption_.Reset();
    panel_.Reset();
    args_.model.Reset();
    args_.document = nullptr;
    args_.renderer = nullptr;
    args_.gpu = nullptr;
}

void TextureGraphPreviews::CancelPending(Picture& picture) noexcept {
    if (picture.pending != 0 && args_.gpu != nullptr) {
        args_.gpu->Cancel(picture.pending);
    }

    picture.pending = 0;
}

void TextureGraphPreviews::ReleaseTexture(Picture& picture) noexcept {
    CancelPending(picture);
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
    }

    if (textures || revision != revision_) {
        revision_ = revision;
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
        if (picture.pending != 0) {
            return true;
        }
    }

    return main_.pending != 0 || NeedsWork();
}

bool TextureGraphPreviews::NeedsWork() const noexcept {
    if (selectionChanged_ || args_.document->Revision() != revision_ || IsStale(main_)) {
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

    if (!NeedsWork()) {
        return;
    }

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

        return;
    }

    UpdateMain(view, evaluator);
    UpdatePictures(view, evaluator);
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
        SetCaption({});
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
        SetCaption(titled ? title.name.View() : StringView());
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

    CancelPending(picture);
    if (done) {
        ++evaluations_;
        const TextureNodeType* type = args_.nodes->Catalog().Find(node.type);
        picture.isNormal = type != nullptr && (type->op == TextureNodeOp::NormalFromHeight ||
                                               type->op == TextureNodeOp::NormalBlend);
        picture.requestedWidth = width;
        picture.requestedHeight = height;
        done = Compute(picture, width, height, evaluator, problem);
    }

    if (done && picture.pending == 0) {
        done = Upload(picture, width, height);
    }

    if (!done) {
        picture.hasSignature = false;
        ShowFailure(picture, problem, done.Error());
        return done;
    }

    picture.signature = signature;
    picture.hasSignature = true;
    return done;
}

Result<void> TextureGraphPreviews::Compute(Picture& picture, uint32 width, uint32 height,
                                           TextureGraphEvaluator& evaluator,
                                           TextureGraphProblem& problem) noexcept {
    const bool usesCpu = args_.gpu == nullptr || picture.usesCpu || !args_.gpu->IsSupported();
    // 까닭이 잠깐일 수 있어(셰이더 준비 중) 다음 그림은 다시 GPU에 맡긴다.
    picture.usesCpu = false;
    if (usesCpu) {
        return evaluator.Evaluate(picture.node, 0, width, height, image_, problem);
    }

    texturegraph::TextureGraphProgram program(allocator_);
    auto recorded = evaluator.Record(picture.node, 0, width, height, program, problem);
    if (!recorded) {
        return recorded;
    }

    if (program.IsConstant()) {
        return image_.TrySetConstant(program.color);
    }

    auto submitted = args_.gpu->Submit(Move(program));
    if (submitted) {
        picture.pending = submitted.Value();
        return Result<void>::Success();
    }

    return evaluator.Evaluate(picture.node, 0, width, height, image_, problem);
}

void TextureGraphPreviews::CollectPending(Picture& picture) noexcept {
    if (picture.pending == 0) {
        return;
    }

    auto polled = args_.gpu->Poll(picture.pending, image_);
    if (polled && !polled.Value()) {
        return;
    }

    picture.pending = 0;
    Result<void> shown = polled ? Upload(picture, picture.requestedWidth, picture.requestedHeight)
                                : Result<void>::Failure(polled.Error());
    if (!shown) {
        // 다음 Update가 CPU로 다시 계산한다.
        picture.usesCpu = true;
        picture.hasSignature = false;
        picture.checked = 0;
    }
}

Result<void> TextureGraphPreviews::Upload(Picture& picture, uint32 width, uint32 height) noexcept {
    // 노멀은 저장된 값 그대로, 나머지는 눈에 보이는 색으로 보인다.
    const auto format = texturegraph::TextureOutputFormatOf(
        picture.isNormal ? texturegraph::TextureOutputKind::Mask
                         : texturegraph::TextureOutputKind::Color);
    if (auto encoded = texturegraph::EncodeTextureOutput(image_, width, height, format, pixels_);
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
    const StringView message = problem.kind != TextureGraphProblemKind::None
                                   ? texturegraph::TextureGraphProblemMessage(problem.kind)
                                   : ErrorCodeName(error);
    if (const SharedPtr<TexturePreviewImage> element = picture.element.Lock()) {
        element->ShowProblem(Text::FromValue(message));
    }

    if (&picture == &main_) {
        SetCaption(message);
    }
}

void TextureGraphPreviews::ShowDiagnostic(const nodegraph::GraphReadView& view,
                                          const TextureGraphProblem& problem) noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    if (!canvas || (problem.kind == marked_.kind && problem.node == marked_.node)) {
        return;
    }

    nodegraph::GraphDiagnosticList list(allocator_);
    Guid graph;
    Result<void> shown = Result<void>::Success();
    if (problem.kind != TextureGraphProblemKind::None &&
        FindDocumentNode(view, problem.node, graph) != nullptr) {
        shown = list.Add(nodegraph::GraphDiagnosticSeverity::Error,
                         static_cast<uint32>(problem.kind), Guid{}, graph, problem.node, Name(),
                         texturegraph::TextureGraphProblemMessage(problem.kind));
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

void TextureGraphPreviews::SetCaption(StringView text) noexcept {
    if (!caption_ || captionText_.View() == text) {
        return;
    }

    Result<void> shown = captionText_.TryAssign(text);
    if (shown) {
        shown =
            ui::BindPlainLabel(*caption_, args_.shaper, Text::FromValue(text), ui::NormalFontSize);
    }

    if (!shown) {
        Log::Warning(LogEditorTextureGraph,
                     "The name of a texture preview could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
