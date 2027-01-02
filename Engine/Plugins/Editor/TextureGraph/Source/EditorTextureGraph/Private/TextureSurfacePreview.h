#pragma once

#include "TextureImageJob.h"
#include "TextureSurfaceCanvas.h"
#include "TextureSurfaceRenderer.h"
#include "TextureSurfaceSlots.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <TextureGraphTools/TextureGraphOutput.h>
#include <TextureGraphTools/TextureImage.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::texturegraph {

class TextureGraphEvaluator;
class TextureGraphGpuQueue;

} // namespace rocks::texturegraph

namespace rocks::ui {

class TextShaper;
class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

// 그래프의 출력들을 도형에 입혀 보이는 3D Preview 탭이다(Docs/Design/TextureGraph.ko.md 7.3절).
// 출력의 이름으로 색, 노멀, 거칠기 같은 자리를 고른다(FindTextureSurfaceSources). 저장하거나
// 내보내지 않은 결과를 바로 본다. 탭이 보이지 않는 동안은 계산하지 않는다.
//
// 사용 예(TextureGraphPreviews):
//   surface.Start(args);
//   ... 프레임마다: surface.Collect();
//       if (surface.NeedsMaps(stamp)) { surface.UpdateMaps(stamp, evaluator, outputs.View()); }
//       surface.Draw();
//   surface.Stop();
//
// 수명: Args가 가리키는 것은 Stop까지 산다. UI 스레드 전용이다.
class TextureSurfacePreview final {
public:
    struct Args {
        WorkerScheduler* scheduler = nullptr;
        // null이면 CPU로 계산한다.
        texturegraph::TextureGraphGpuQueue* gpu = nullptr;
        // null이면 그리지 않는다(시험).
        ui::UiRenderer* renderer = nullptr;
        SharedPtr<ui::TextShaper> shaper;
    };

    explicit TextureSurfacePreview(Allocator& allocator) noexcept;
    ~TextureSurfacePreview() noexcept;

    TextureSurfacePreview(const TextureSurfacePreview&) = delete;
    TextureSurfacePreview& operator=(const TextureSurfacePreview&) = delete;

    // 탭의 내용을 만든다. 오류: 할당과 글자 셰이핑의 오류.
    Result<void> Start(const Args& args) noexcept;
    void Stop() noexcept;

    const SharedPtr<ui::Element>& Panel() const noexcept {
        return panel_;
    }

    // 탭이 앞에 있는지를 묻는 것을 단다. 가려진 탭의 내용도 창에 붙어 있어 요소만으로는 알 수 없다.
    // 달지 않았으면 창에 붙어 있는 동안 보이는 것으로 본다. Stop이 뗀다.
    void SetIsTabShown(Delegate<bool()>&& isTabShown) noexcept {
        isTabShown_ = Move(isTabShown);
    }

    // 창에 보이는가다. 다른 탭에 가렸으면 거짓이다.
    bool IsShown() const noexcept;
    // 보이는 동안 stamp의 그래프를 아직 읽지 않았는가다.
    bool NeedsMaps(uint64 stamp) const noexcept;
    bool NeedsFrames(uint64 stamp) const noexcept;
    // 에셋이 바뀌어 지문이 같아도 다시 계산해야 한다.
    void ForgetSignatures() noexcept;

    // 표면에 쓰는 출력을 계산한다. 계산하지 못한 자리는 앞 그림을 둔다. 오류: 할당 실패.
    Result<void> UpdateMaps(uint64 stamp, texturegraph::TextureGraphEvaluator& evaluator,
                            Span<const texturegraph::TextureGraphOutput> outputs) noexcept;
    // 계산할 수 없는 그래프다. 다음 stamp까지 앞 그림을 둔다.
    void Skip(uint64 stamp) noexcept {
        seen_ = stamp;
    }

    // 끝난 GPU 계산을 받는다.
    void Collect() noexcept;
    // 바뀐 것이 있으면 다시 그린다. 끄는 동안은 작게 그린다.
    void Draw() noexcept;

    // 지금까지 그린 횟수다(시험).
    uint64 DrawCount() const noexcept {
        return draws_;
    }

    TextureSurfaceCanvas* Canvas() const noexcept {
        return canvas_.Get();
    }

private:
    // 출력 하나의 그림이다.
    struct Map {
        explicit Map(Allocator& allocator) noexcept : image(allocator) {
        }

        Guid node{};
        texturegraph::TextureImage image;
        TextureImageJob job;
        uint64 signature = 0;
        bool hasSignature = false;
    };

    // 보이는 자리가 있고 바뀐 것이 있는가다.
    bool NeedsDraw() const noexcept;
    Result<void> MakeShapeRow(SharedPtr<ui::Element>& out) noexcept;
    Map* FindMap(Guid node) noexcept;
    // width x height 화소의 그림을 만들어 올린다.
    Result<void> DrawAt(uint32 width, uint32 height, uint32 samples) noexcept;
    void ReleaseTexture() noexcept;

    Allocator& allocator_;
    Args args_;
    Delegate<bool()> isTabShown_;
    SharedPtr<TextureSurfaceCanvas> canvas_;
    SharedPtr<ui::Element> panel_;
    Array<Map> maps_;
    // 자리마다 쓸 그림의 노드와 채널이다.
    Guid slotNodes_[TextureSurfaceSlotCount]{};
    uint8 slotChannels_[TextureSurfaceSlotCount]{};
    texturegraph::TextureImage picture_;
    Array<uint8> pixels_;
    ui::UiTextureId texture_ = ui::NoUiTexture;
    uint32 textureWidth_ = 0;
    uint32 textureHeight_ = 0;
    // 마지막으로 그린 자리의 크기다. 탭의 크기가 바뀌면 다시 그린다.
    Vec2 drawnArea_{};
    uint64 seen_ = 0;
    uint64 draws_ = 0;
    bool isDirty_ = true;
};

} // namespace rocks::editor
