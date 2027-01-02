#pragma once

#include "TextureAssetLoader.h"
#include "TextureHistogramView.h"
#include "TextureImageJob.h"
#include "TexturePreviewChannel.h"
#include "TexturePreviewImage.h"
#include "TextureSurfacePreview.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeBodySource.h>
#include <Localization/Text.h>
#include <TextureGraphTools/TextureGraphProblem.h>
#include <TextureGraphTools/TextureImage.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks {

class EditorPackageSet;
class WorkerScheduler;

} // namespace rocks

namespace rocks::texturegraph {

class TextureGraphEvaluator;
class TextureGraphGpuQueue;
class TextureGraphNodeRegistry;

} // namespace rocks::texturegraph

namespace rocks::ui {

class TextLabel;
class TextShaper;
class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

class EditDocument;
class GraphCanvas;
class GraphSessionModel;
class MaterialBakery;

// TextureGraphPreviews의 재료다. 가리키는 것은 Stop까지 산다.
struct TextureGraphPreviewsArgs {
    const texturegraph::TextureGraphNodeRegistry* nodes = nullptr;
    SharedPtr<GraphSessionModel> model;
    WeakPtr<GraphCanvas> canvas;
    EditorPackageSet* packages = nullptr;
    // 그래프 에셋의 문서다. revision이 바뀌면 그래프를 다시 본다.
    const EditDocument* document = nullptr;
    WorkerScheduler* scheduler = nullptr;
    // 그림을 GPU로 계산한다. null이면 모두 CPU다.
    texturegraph::TextureGraphGpuQueue* gpu = nullptr;
    // 머티리얼을 굽는다. null이면 머티리얼 노드는 그림이 없다.
    MaterialBakery* bakery = nullptr;
    // null이면 계산만 하고 그리지 않는다(시험).
    ui::UiRenderer* renderer = nullptr;
    SharedPtr<ui::TextShaper> shaper;
};

// 창 하나의 미리보기 그림이다(Docs/Design/TextureGraph.ko.md 7.3절). 노드 안 작은 그림, Preview
// 탭의 큰 그림, 그 그림의 분포(Histogram 탭), 도형에 입힌 출력들(3D Preview 탭)을 계산한다.
//
// 큰 그림은 눈 단추로 고정한 노드, 없으면 마지막에 고른 노드, 그것도 없으면 첫 Output 노드다. 작은
// 그림은 화면에 보이는 노드만, 한 프레임에 정한 시간만큼 만든다.
// 지문(TextureGraphEvaluator::Sign)이 그대로인 노드는 다시 계산하지 않으므로, 노드를 옮기거나 다른
// 가지를 고쳐도 비용이 없다.
//
// 사용 예:
//   auto previews = SharedPtr<TextureGraphPreviews>::TryMake(allocator, allocator, args);
//   if (auto started = previews.Value()->Start(); !started) { ... }
//   canvas->SetNodeBodySource(previews.Value());
//   ... 프레임마다 previews->Update() ...
//   canvas->SetNodeBodySource({});
//   previews->Stop();
//
// 스레드: UI 스레드 전용이다. 행 계산만 scheduler의 worker가 나눠 한다.
class TextureGraphPreviews final : public GraphNodeBodySource {
public:
    TextureGraphPreviews(Allocator& allocator, const TextureGraphPreviewsArgs& args) noexcept;
    ~TextureGraphPreviews() noexcept override;

    TextureGraphPreviews(const TextureGraphPreviews&) = delete;
    TextureGraphPreviews& operator=(const TextureGraphPreviews&) = delete;

    // Preview 탭의 내용을 만든다. 오류: 재료가 모자람 InvalidArgument, 할당과 글자 셰이핑의 오류.
    Result<void> Start() noexcept;
    // 그림과 텍스처를 놓는다. 캔버스에서 먼저 뗀다. 여러 번 불러도 된다.
    void Stop() noexcept;

    bool HasBody(const nodegraph::GraphNode& node) const noexcept override;
    Vec2 BodySize() const noexcept override;
    Result<SharedPtr<ui::Element>> MakeBody(Guid node) noexcept override;

    // 셸 프레임마다 부른다.
    void Update() noexcept;
    bool NeedsFrames() const noexcept;

    // 그래프 선택이 바뀌었다. 다음 Update가 큰 그림을 바꾼다.
    void OnSelectionChanged() noexcept;
    // 큰 그림을 node에 고정한다. 이미 고정한 노드면 푼다.
    void TogglePinned(Guid node) noexcept;

    Guid Pinned() const noexcept {
        return pinned_;
    }

    void SetTiled(bool tiled) noexcept;
    bool IsTiled() const noexcept;

    // 큰 그림이 보이는 채널이다. 그림을 다시 계산하지 않는다.
    void SetChannel(TexturePreviewChannel channel) noexcept;

    TexturePreviewChannel Channel() const noexcept {
        return channel_;
    }

    // 끄면 그래프를 고쳐도 RequestUpdate까지 앞 그림을 둔다. 느린 그래프를 고칠 때 쓴다. 새로
    // 보이는 노드와 새로 고른 노드는 그래도 계산한다. 켜면 밀린 것을 바로 계산한다. 기본은 켬이다.
    void SetAutoUpdate(bool enabled) noexcept;

    bool IsAutoUpdate() const noexcept {
        return autoUpdate_;
    }

    // 다음 Update가 지금의 그래프로 모두 다시 본다.
    void RequestUpdate() noexcept {
        updateRequested_ = true;
    }

    // Histogram 탭과 3D Preview 탭의 내용이다(Start 전과 Stop 뒤에는 null).
    const SharedPtr<ui::Element>& HistogramPanel() const noexcept {
        return histogramPanel_;
    }

    const SharedPtr<ui::Element>& SurfacePanel() const noexcept {
        return surface_.Panel();
    }

    // 큰 그림의 분포다.
    const TextureHistogram& Histogram() const noexcept {
        return histogram_;
    }

    const TextureSurfacePreview& Surface() const noexcept {
        return surface_;
    }

    TextureSurfacePreview& Surface() noexcept {
        return surface_;
    }

    // Preview 탭의 내용이다(Start 전과 Stop 뒤에는 null).
    const SharedPtr<ui::Element>& Panel() const noexcept {
        return panel_;
    }

    // 큰 그림의 노드다(보일 노드가 없으면 0).
    Guid Shown() const noexcept {
        return main_.node;
    }

    // 큰 그림을 만들지 못한 까닭이다.
    const texturegraph::TextureGraphProblem& Problem() const noexcept {
        return problem_;
    }

    // 미리보기가 쓰는 에셋 읽기다. 부르는 그래프의 핀을 맞출 때도 쓴다.
    TextureAssetLoader& Loader() noexcept {
        return loader_;
    }

    // 읽은 에셋이 바뀔 때마다 오르는 번호다.
    uint64 AssetRevision() const noexcept {
        return assetRevision_;
    }

    // 지금까지 계산한 그림 수다(시험).
    uint64 EvaluationCount() const noexcept {
        return evaluations_;
    }

private:
    struct Picture {
        Guid node{};
        WeakPtr<TexturePreviewImage> element;
        ui::UiTextureId texture = ui::NoUiTexture;
        // 보이는 텍스처의 크기다.
        uint32 width = 0;
        uint32 height = 0;
        // 마지막으로 계산을 시킨 크기다.
        uint32 requestedWidth = 0;
        uint32 requestedHeight = 0;
        // 마지막으로 확인한 문서의 번호다(stamp_).
        uint64 checked = 0;
        uint64 signature = 0;
        bool hasSignature = false;
        // GPU가 계산하는 동안은 앞 그림을 보인다.
        TextureImageJob job;
        // 색이 아니라 값인 그림(노멀)이다.
        bool isNormal = false;
    };

    // 볼 것이 있는 그림들을 지금의 문서로 다시 본다.
    void Recompute() noexcept;
    void UpdateSurface(texturegraph::TextureGraphEvaluator& evaluator) noexcept;
    // 문서나 읽은 텍스처가 바뀌었으면 stamp_를 올린다.
    void NoteChanges() noexcept;
    bool IsStale(const Picture& picture) const noexcept;
    // 새로 계산할 그림이 있는지다.
    bool NeedsWork() const noexcept;
    bool IsInView(Guid node) const noexcept;
    // 큰 그림의 노드를 정한다.
    Guid ChooseShown(const nodegraph::GraphReadView& view) const noexcept;
    void UpdateMain(const nodegraph::GraphReadView& view,
                    texturegraph::TextureGraphEvaluator& evaluator) noexcept;
    void UpdatePictures(const nodegraph::GraphReadView& view,
                        texturegraph::TextureGraphEvaluator& evaluator) noexcept;
    // 지문이 바뀌었으면 size 크기로 계산해 보인다. problem은 계산하지 못한 까닭이다.
    Result<void> Refresh(Picture& picture, const nodegraph::GraphNode& node, uint32 width,
                         uint32 height, texturegraph::TextureGraphEvaluator& evaluator,
                         texturegraph::TextureGraphProblem& problem) noexcept;
    // 끝난 GPU 그림을 보인다.
    void CollectPending(Picture& picture) noexcept;
    // image_를 보인다. 큰 그림이면 channel_만 보이고, 채널을 바꿀 때 다시 쓰도록 그림을 남긴다.
    Result<void> Upload(Picture& picture, uint32 width, uint32 height) noexcept;
    Result<void> UploadImage(Picture& picture, const texturegraph::TextureImage& image,
                             uint32 width, uint32 height) noexcept;
    // 큰 그림을 channel_로 보인다.
    Result<void> UploadMain() noexcept;
    Result<void> MakeMainPanel() noexcept;
    Result<void> MakeHistogramPanel() noexcept;
    void ShowHistogram() noexcept;
    void ShowFailure(Picture& picture, const texturegraph::TextureGraphProblem& problem,
                     ErrorCode error) noexcept;
    void ReleaseTexture(Picture& picture) noexcept;
    // 사라진 노드 요소의 그림을 놓는다.
    void DropGone() noexcept;
    // 문제를 노드 표지로 보인다.
    void ShowDiagnostic(const nodegraph::GraphReadView& view,
                        const texturegraph::TextureGraphProblem& problem) noexcept;
    void SetCaption(const Text& text) noexcept;

    Allocator& allocator_;
    TextureGraphPreviewsArgs args_;
    TextureAssetLoader loader_;
    texturegraph::TextureImage image_;
    Array<uint8> pixels_;
    Array<Picture> pictures_;
    Picture main_;
    SharedPtr<TexturePreviewImage> mainImage_;
    SharedPtr<ui::TextLabel> caption_;
    SharedPtr<ui::Element> panel_;
    // 큰 그림의 화소다. 보이지 않으면 비었다.
    texturegraph::TextureImage mainPixels_;
    TextureHistogram histogram_;
    SharedPtr<TextureHistogramView> histogramView_;
    SharedPtr<ui::TextLabel> histogramLabel_;
    SharedPtr<ui::Element> histogramPanel_;
    TextureSurfacePreview surface_;
    // 지금 제목 줄에 보인 문구다. 같은 문구를 다시 묶지 않으려고 쥔다.
    Text captionText_;
    texturegraph::TextureGraphProblem problem_;
    texturegraph::TextureGraphProblem marked_;
    Guid pinned_{};
    uint64 revision_ = 0;
    uint64 assetRevision_ = 1;
    // 0은 아직 보지 않았다는 뜻이라 1부터 센다.
    uint64 stamp_ = 1;
    uint64 evaluations_ = 0;
    TexturePreviewChannel channel_ = TexturePreviewChannel::Color;
    bool autoUpdate_ = true;
    bool updateRequested_ = false;
    bool selectionChanged_ = false;
    bool started_ = false;
};

} // namespace rocks::editor
