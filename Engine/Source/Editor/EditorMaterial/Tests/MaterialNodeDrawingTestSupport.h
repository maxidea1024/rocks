#pragma once

#include "../Private/NodePreviews/MaterialNodeTextures.h"

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <UiCore/Rendering/UiRenderer.h>

// 메모리에서 만든 머티리얼을 그리는 시험이 함께 쓰는 대역이다: 텍스처 통로와 셰이더 컴파일.
#if ROCKS_WITH_EDITOR_DATA

namespace material_node_drawing_test {

using namespace rocks;
using editor::MaterialNodeTextureAccess;
using editor::MaterialNodeTextureReading;
using editor::MaterialNodeTextureState;

inline constexpr StringView PictureFormat = "D3D12_SM6";

// 텍스처를 시험이 정한 때에 준비하는 대역이다.
struct FakeNodeTextures final : MaterialNodeTextureAccess {
    explicit FakeNodeTextures(ui::UiRenderer& used) noexcept : renderer(used) {
    }

    Result<void> Acquire(AssetId) noexcept override {
        ++held;
        return Result<void>::Success();
    }

    void Release(AssetId) noexcept override {
        --held;
    }

    MaterialNodeTextureReading Read(AssetId) const noexcept override {
        return reading;
    }

    Result<ui::UiTextureId> Share(AssetId) noexcept override {
        if (refusesShare) {
            return Result<ui::UiTextureId>::Failure(ErrorCode::OutOfMemory);
        }

        const uint8 pixel[] = {255, 255, 255, 255};
        auto made = renderer.CreateTexture({.width = 1, .height = 1}, pixel);
        shared += made ? 1 : 0;
        return made;
    }

    void Unshare(ui::UiTextureId texture) noexcept override {
        renderer.ReleaseTexture(texture);
        --shared;
    }

    // 새 판이 준비됐다.
    void Finish(uint32 version) noexcept {
        reading.state = MaterialNodeTextureState::Ready;
        reading.handle.slot.index = version;
        reading.handle.slot.generation = 1;
    }

    ui::UiRenderer& renderer;
    MaterialNodeTextureReading reading{};
    int32 held = 0;
    int32 shared = 0;
    bool refusesShare = false;
};

// 표에 오른 묶음을 모두 컴파일한 것으로 한다. failing 형식 묶음은 실패다.
inline bool FinishShaders(Allocator& allocator, shader::DevelopmentMaterialBundleTable& table,
                          uint64 failing = 0) noexcept {
    auto results = SharedPtr<shader::DevelopmentMaterialResults>::TryMake(allocator, allocator);
    if (!results) {
        return false;
    }

    if (failing != 0 && !results.Value()->AddFailure(PictureFormat, failing,
                                                     shader::ShaderBundleDropReason::JobFailed,
                                                     Array<shader::ShaderDiagnostic>(allocator))) {
        return false;
    }

    return table.PublishResults(results.Value(), table.Generation()).IsOk();
}

} // namespace material_node_drawing_test

#endif // ROCKS_WITH_EDITOR_DATA
