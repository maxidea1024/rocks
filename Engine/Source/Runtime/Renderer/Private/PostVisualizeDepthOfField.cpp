#include <Renderer/PostVisualizeDepthOfField.h>

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/RenderView.h>

namespace rocks::render {

namespace {

constexpr usize DepthOfFieldLabelBytes = 96;
constexpr float LensCentimetersToMillimeters = 10.0f;
constexpr LinearColor DepthOfFieldTitleColor{1.0f, 1.0f, 0.0f, 1.0f};
constexpr LinearColor DepthOfFieldLabelColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor DepthOfFieldLensColor{0.5f, 0.5f, 1.0f, 1.0f};

// 줄을 위에서 아래로 쌓는다.
class DepthOfFieldLabelWriter {
public:
    explicit DepthOfFieldLabelWriter(PostCanvasText& canvas) noexcept : canvas_(canvas) {
    }

    void Text(const char* text, LinearColor color = DepthOfFieldLabelColor,
              int32 x = VisualizeDepthOfFieldLabelX) noexcept {
        y_ += VisualizeDepthOfFieldLabelStep;
        count_ += canvas_.AddShadowedString(x, y_, StringView(text), color) ? 1u : 0u;
    }

    template <class... Arguments>
    void Format(LinearColor color, StringView format, const Arguments&... arguments) noexcept {
        char storage[DepthOfFieldLabelBytes];
        FixedStringBuilder line{Span<char>(storage)};
        y_ += VisualizeDepthOfFieldLabelStep;
        const bool formatted = line.TryAppendFormat(format, arguments...).IsOk();
        count_ += formatted && canvas_.AddShadowedString(VisualizeDepthOfFieldLabelX, y_,
                                                         line.View(), color)
                      ? 1u
                      : 0u;
    }

    void BlankLine() noexcept {
        y_ += VisualizeDepthOfFieldLabelStep;
    }

    uint32 Count() const noexcept {
        return count_;
    }

private:
    PostCanvasText& canvas_;
    int32 y_ = VisualizeDepthOfFieldLabelY;
    uint32 count_ = 0;
};

float FieldOfViewDegrees(double tanHalf) noexcept {
    return static_cast<float>(2.0 * math::RadiansToDegrees(math::Atan2(tanHalf, 1.0)));
}

} // namespace

DepthOfFieldVisualization MakeDepthOfFieldVisualization(const RenderView& view) noexcept {
    const PostDepthOfFieldSettings& lens = view.post.depthOfField;
    const DepthOfFieldCocModel model = MakeDepthOfFieldCocModel(view);
    const Vec4 depthTransform = ComputeInvDeviceZToWorldZTransform(view.viewToClipNoJitter);
    DepthOfFieldVisualization out;
    out.inverseDepth = Vec2(depthTransform.z, -depthTransform.w);
    out.focalDistance = lens.focalDistance;
    out.focalRegion = lens.focalRegion;
    out.nearTransition = math::Max(lens.nearTransitionRegion, MinDepthOfFieldTransition);
    out.farTransition = math::Max(lens.farTransitionRegion, MinDepthOfFieldTransition);
    out.fstop = model.fstop;
    out.depthBlurKilometers = lens.depthBlurAmount;
    out.depthBlurRadius = lens.depthBlurRadius;
    out.fieldOfView =
        Vec2(FieldOfViewDegrees(view.tanHalfFov[0]), FieldOfViewDegrees(view.tanHalfFov[1]));
    out.focalLength = model.focalLength * LensCentimetersToMillimeters;
    out.squeeze = model.squeeze;
    out.sensorSize = Vec2(model.sensorWidth * LensCentimetersToMillimeters,
                          model.sensorHeight * LensCentimetersToMillimeters);
    return out;
}

uint32 AddVisualizeDepthOfFieldLabels(PostCanvasText& canvas,
                                      const DepthOfFieldVisualization& visualization) noexcept {
    DepthOfFieldLabelWriter labels(canvas);
    labels.Text("Visualize Depth of Field", DepthOfFieldTitleColor, VisualizeDepthOfFieldTitleX);
    labels.BlankLine();
    labels.Text("Cinematic DOF (blue is far, green is near, black is in focus)");
    labels.BlankLine();
    labels.Format(DepthOfFieldLabelColor, StringView("Focal Distance: {:.2f}"),
                  visualization.focalDistance);
    labels.Format(DepthOfFieldLabelColor, StringView("Aperture: f/{:.2f}"), visualization.fstop);
    labels.BlankLine();
    labels.Text("Depth Blur (not related to Depth of Field, due to light traveling long distances "
                "in atmosphere)");
    labels.Format(DepthOfFieldLabelColor, StringView("  km for 50%: {:.2f}"),
                  visualization.depthBlurKilometers);
    labels.Format(DepthOfFieldLabelColor, StringView("  Radius (pixels in 1920x): {:.2f}"),
                  visualization.depthBlurRadius);
    labels.BlankLine();
    labels.Format(DepthOfFieldLensColor, StringView("Field Of View in deg.: {:.1f} x {:.1f}"),
                  visualization.fieldOfView.x, visualization.fieldOfView.y);
    labels.Format(DepthOfFieldLensColor, StringView("Focal Length: {:.1f} mm"),
                  visualization.focalLength);
    labels.Format(DepthOfFieldLensColor, StringView("Squeeze Factor: {:.1f}"),
                  visualization.squeeze);
    labels.Format(DepthOfFieldLensColor, StringView("Sensor: {:.1f} x {:.1f} mm"),
                  visualization.sensorSize.x, visualization.sensorSize.y);
    return labels.Count();
}

} // namespace rocks::render
