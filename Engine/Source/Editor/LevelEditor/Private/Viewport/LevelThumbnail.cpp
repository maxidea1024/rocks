#include "LevelThumbnail.h"

#include "LevelViewportPanel.h"
#include "LevelViewportTracker.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <EditorViewport/ThumbnailSceneView.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 열린 레벨의 World를 썸네일 view로 한 장 그리는 일감이다.
class LevelThumbnailJob final : public AssetThumbnailJob, private EditorLevelSessionListener {
public:
    LevelThumbnailJob(EditorLevelSession& session, ShellSceneRendering& scenes,
                      const EditorViewportCamera& camera, int32 size) noexcept
        : session_(session), view_(scenes), camera_(camera), size_(size) {
    }

    ~LevelThumbnailJob() noexcept override {
        if (isListening_) {
            session_.RemoveListener(*this);
        }
    }

    Result<void> Start() noexcept {
        auto added = session_.AddListener(*this);
        isListening_ = static_cast<bool>(added);
        return added;
    }

    Result<bool> Prepare(IntVec2& size) noexcept override {
        if (isClosed_) {
            return Result<bool>::Failure(ErrorCode::Unsupported);
        }

        size = IntVec2(size_, size_);
        return Result<bool>::Success(true);
    }

    Result<void> Draw(ui::UiTextureId target) noexcept override {
        World* world = isClosed_ ? nullptr : session_.GetWorld();
        if (world == nullptr) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        return view_.Start(*world, camera_, target);
    }

    Result<bool> IsDrawn() noexcept override {
        if (isClosed_) {
            return Result<bool>::Failure(ErrorCode::Unsupported);
        }

        return Result<bool>::Success(view_.IsDrawn());
    }

private:
    // 레벨이 닫히거나 다른 레벨로 바뀌었다. 찍던 것은 버린다.
    void OnLevelChanged(EditorLevelSession&) noexcept override {
        isClosed_ = true;
        view_.Stop();
    }

    EditorLevelSession& session_;
    ThumbnailSceneView view_;
    EditorViewportCamera camera_{};
    int32 size_ = 0;
    bool isListening_ = false;
    bool isClosed_ = false;
};

} // namespace

EditorViewportCamera LevelThumbnailCamera(const EditorViewportCamera& camera, IntVec2 viewSize,
                                          int32 imageSize) noexcept {
    EditorViewportCamera cropped = camera;
    if (viewSize.x <= 0 || viewSize.y <= 0 || imageSize <= 0) {
        return cropped;
    }

    const double width = static_cast<double>(viewSize.x);
    const double height = static_cast<double>(viewSize.y);
    if (!camera.IsPerspective()) {
        // 한 픽셀이 나타내는 길이가 그림 크기에 반비례한다.
        cropped.orthoZoom =
            camera.orthoZoom * math::Min(width, height) / static_cast<double>(imageSize);
        return cropped;
    }

    // 화각은 가로의 것이다. 세로가 더 길면 가로 전체가 정사각형의 폭이다.
    if (width > height) {
        const double halfFov = math::DegreesToRadians(camera.fovDegrees * 0.5);
        cropped.fovDegrees =
            math::RadiansToDegrees(math::Atan(math::Tan(halfFov) * height / width)) * 2.0;
    }

    return cropped;
}

Result<UniquePtr<AssetThumbnailJob>>
MakeLevelThumbnail(const AssetThumbnailArgs& args, const LevelViewportTracker& viewports) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailJob>>;
    LevelViewportPanel* panel = viewports.Current();
    if (panel == nullptr || !panel->Session().IsOpen() ||
        !(panel->Session().LevelId() == args.asset)) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    if (args.preview.scenes == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    const EditorViewportCamera camera = LevelThumbnailCamera(
        panel->Viewport().Navigation().Camera(), panel->Viewport().PixelSize(), args.maxSize);
    auto job = UniquePtr<LevelThumbnailJob>::TryMake(args.allocator, panel->Session(),
                                                     *args.preview.scenes, camera, args.maxSize);
    if (!job) {
        return Made::Failure(job.Error());
    }

    if (auto started = job.Value()->Start(); !started) {
        return Made::Failure(started.Error());
    }

    return Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())));
}

} // namespace rocks::editor
