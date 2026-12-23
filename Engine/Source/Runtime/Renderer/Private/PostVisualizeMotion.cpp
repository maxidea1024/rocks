#include <Renderer/PostVisualizeMotion.h>

#include <Core/Hash/Fnv1a.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Renderer/RenderView.h>

namespace rocks::render {

namespace {

constexpr usize MotionBlurLabelBytes = 64;
constexpr uint32 ViewHashMask = 0xffffu;
constexpr LinearColor MotionBlurLabelColor{1.0f, 1.0f, 0.0f, 1.0f};

// 이름과 값을 한 줄에 쓰며 위에서 아래로 쌓는다.
class MotionBlurLabelWriter {
public:
    explicit MotionBlurLabelWriter(PostCanvasText& canvas) noexcept : canvas_(canvas) {
    }

    void Text(int32 x, StringView text) noexcept {
        count_ += canvas_.AddShadowedString(x, y_, text, MotionBlurLabelColor) ? 1u : 0u;
    }

    template <class... Arguments>
    void Value(const char* name, StringView format, const Arguments&... arguments) noexcept {
        NextLine();
        Text(VisualizeMotionBlurLabelX, StringView(name));
        char storage[MotionBlurLabelBytes];
        FixedStringBuilder value{Span<char>(storage)};
        if (value.TryAppendFormat(format, arguments...).IsOk()) {
            Text(VisualizeMotionBlurLabelX + VisualizeMotionBlurValueOffset, value.View());
        }
    }

    void NextLine() noexcept {
        y_ += VisualizeMotionBlurLabelStep;
    }

    uint32 Count() const noexcept {
        return count_;
    }

private:
    PostCanvasText& canvas_;
    int32 y_ = VisualizeMotionBlurLabelY;
    uint32 count_ = 0;
};

} // namespace

bool MotionBlurVisualized(const RenderView& view) noexcept {
    return view.postProcessing && view.visualizeMotionBlur;
}

uint32 VisualizedViewHash(const RenderView& view) noexcept {
    const Mat4d worldToView = Mat4d::Translation(-view.cameraLocation) * view.translatedWorldToView;
    double values[16];
    for (int32 row = 0; row < 4; ++row) {
        for (int32 column = 0; column < 4; ++column) {
            // −0과 0은 같은 행렬이다.
            values[row * 4 + column] = worldToView.At(row, column) + 0.0;
        }
    }

    const uint32 hash = Fnv1a32(StringView(reinterpret_cast<const char*>(values), sizeof(values)));
    return (hash ^ (hash >> 16)) & ViewHashMask;
}

MotionBlurVisualization MakeMotionBlurVisualization(const RenderView& view,
                                                    uint32 previousViewHash) noexcept {
    MotionBlurVisualization out;
    out.mode = view.motionBlurSettings.visualizeMode;
    out.debugInformation = view.motionBlurSettings.visualizeDebugInformation;
    out.clipToTranslatedWorld = view.clipToTranslatedWorldNoJitter;
    out.worldOrigin =
        Vec3(static_cast<float>(math::Fmod(view.cameraLocation.x, VisualizeMotionCheckerPeriod)),
             static_cast<float>(math::Fmod(view.cameraLocation.y, VisualizeMotionCheckerPeriod)),
             static_cast<float>(math::Fmod(view.cameraLocation.z, VisualizeMotionCheckerPeriod)));
    out.frameIndex = view.frameIndex;
    out.worldPaused = view.worldPaused;
    out.viewHash = VisualizedViewHash(view);
    out.previousViewHash = previousViewHash;
    return out;
}

uint32 AddVisualizeMotionBlurLabels(PostCanvasText& canvas,
                                    const MotionBlurVisualization& visualization) noexcept {
    if (!visualization.debugInformation) {
        return 0;
    }

    MotionBlurLabelWriter labels(canvas);
    labels.NextLine();
    labels.Text(VisualizeMotionBlurLabelX, "Visualize MotionBlur");
    labels.Value("FrameNo:", StringView("{}"), visualization.frameIndex);
    labels.Value("Paused:", StringView("{}"), visualization.worldPaused ? 1 : 0);
    labels.Value("ViewMatrix:", StringView("View={:04x} PrevView={:04x}"), visualization.viewHash,
                 visualization.previousViewHash);
    return labels.Count();
}

} // namespace rocks::render
