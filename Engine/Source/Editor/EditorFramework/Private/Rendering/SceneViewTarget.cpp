#include <EditorFramework/Rendering/SceneViewTarget.h>

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

// 장면을 그려 요소에 보이는 렌더 타깃이다(Docs/Design/RocksStrata 37장 STD198).
namespace rocks::editor {

namespace {

int32 RoundPixels(float value) noexcept {
    if (!math::IsFinite(value) || value <= 0.0f) {
        return 0;
    }

    const double rounded = math::Floor(static_cast<double>(value) + 0.5);
    constexpr double Largest = static_cast<double>(NumericLimits<int32>::Max());
    return static_cast<int32>(math::Min(rounded, Largest));
}

} // namespace

float SceneViewLayoutScale(const ui::Geometry& geometry) noexcept {
    const ui::AffineTransform2D& layout = geometry.layout;
    return math::Sqrt(layout.m00 * layout.m00 + layout.m10 * layout.m10);
}

IntVec2 SceneViewPixelSize(Vec2 layoutSize, float scale) noexcept {
    if (!math::IsFinite(scale) || scale <= 0.0f) {
        return IntVec2();
    }

    return IntVec2(RoundPixels(layoutSize.x * scale), RoundPixels(layoutSize.y * scale));
}

SceneViewTarget::~SceneViewTarget() noexcept {
    if (scenes_ != nullptr && !texture_.IsNull()) {
        scenes_->ReleaseRenderTarget(texture_);
    }
}

bool SceneViewTarget::Fit(IntVec2 size) noexcept {
    if (scenes_ == nullptr || size.x <= 0 || size.y <= 0) {
        return false;
    }

    const uint32 width = static_cast<uint32>(size.x);
    const uint32 height = static_cast<uint32>(size.y);
    if (texture_.IsNull()) {
        auto created = scenes_->CreateRenderTarget(width, height);
        if (!created) {
            ReportFailure(created.Error(), false);
            return false;
        }

        texture_ = created.Value();
    } else if (size_ == size) {
        return false;
    } else if (auto resized = scenes_->ResizeRenderTarget(texture_, width, height); !resized) {
        ReportFailure(resized.Error(), true);
        return false;
    }

    size_ = size;
    reportedFailure_ = ErrorCode::None;
    return true;
}

render::RenderHandle SceneViewTarget::Handle(IntVec2 size) const noexcept {
    return scenes_ != nullptr && Fits(size) ? scenes_->RenderTargetHandle(texture_)
                                            : render::RenderHandle{};
}

void SceneViewTarget::NoteDrawn() noexcept {
    if (scenes_ != nullptr && !texture_.IsNull()) {
        scenes_->NoteTargetDrawn(texture_);
    }
}

void SceneViewTarget::ReportFailure(ErrorCode error, bool resize) noexcept {
    if (reportedFailure_ == error) {
        return;
    }

    reportedFailure_ = error;
    Log::Error(LogEditorFramework, "The viewport render target could not be {Action} ({Error})",
               StringView(resize ? "resized" : "created"), ErrorCodeName(error));
}

} // namespace rocks::editor
