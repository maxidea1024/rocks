#pragma once

#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailStage.h>
#include <UiCore/Rendering/UiTexture.h>
#include <World/World.h>

namespace editor_viewport_test {

using namespace rocks;

// 그리지 않고 부른 것만 적는 썸네일 무대다. World는 시험의 것이다.
class FakeThumbnailStage final : public editor::AssetThumbnailStage {
public:
    explicit FakeThumbnailStage(World& world) noexcept : world_(world), own_(CountAll()) {
    }

    World& GetWorld() noexcept override {
        return world_;
    }

    Result<void> Frame(const editor::AssetThumbnailPose& asked) noexcept override {
        ++frames;
        pose = asked;
        return Result<void>::Success();
    }

    Result<void> Draw(ui::UiTextureId) noexcept override {
        isDrawing = true;
        return Result<void>::Success();
    }

    bool IsDrawn() const noexcept override {
        return isDrawing;
    }

    void Stop() noexcept override {
        isDrawing = false;
    }

    // 무대에 남은 Actor의 수다. WorldSettings처럼 World가 처음부터 가진 것은 세지 않는다.
    uint32 Actors() noexcept {
        return CountAll() - own_;
    }

    editor::AssetThumbnailPose pose{};
    uint32 frames = 0;
    bool isDrawing = false;

private:
    uint32 CountAll() noexcept {
        uint32 count = 0;
        world_.ForEachActor([&count](ObjectHandle) noexcept { ++count; });
        return count;
    }

    World& world_;
    uint32 own_ = 0;
};

} // namespace editor_viewport_test
