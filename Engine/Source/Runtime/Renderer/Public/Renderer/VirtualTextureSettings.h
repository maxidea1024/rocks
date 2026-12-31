#pragma once

#include <Base/Types.h>
#include <RenderData/RenderVirtualTextureTileSettings.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>

namespace rocks::render {

// 한 프레임에 만드는 양과 타일을 놓는 규칙이다(Docs/Design/VirtualTexture 3.7절).
struct VirtualTextureBudget {
    uint32 pages = 2;
    uint32 lockedPages = 64;
    uint32 continuousUpdates = 1;
    uint32 pageFreeThreshold = 15;
    uint32 dirtyKeepFrames = 8;
    // 페이지 테이블의 자리를 늘리는 칸이다. 타일이 2^11개 이상인 adaptive에서만 쓴다.
    uint32 cellChanges = 4;
};

// 페이지와 풀의 설정이다. 내용을 누가 그리는지와 상관없다(Docs/Design/VirtualTexture 3.7절).
struct VirtualTextureSettings {
    // 피드백 칸 하나가 맡는 화면 타일의 한 변이다. 2의 거듭제곱으로 올리고 4–64로 자른다.
    uint32 feedbackTileSize = 16;
    // 풀 하나의 크기다. 모양이 다른 풀은 따로 센다.
    uint32 poolSizeMegabytes = 64;
    // 풀이 모자라 더하는 값에 더한다. 클수록 흐리다.
    float mipBias = 0.0f;
    // level을 고를 때 화면에서 길게 늘어난 픽셀을 짧은 쪽에 맞추는 상한이다. 클수록 비스듬한 면이
    // 선명하다. 1이면 긴 쪽에 맞춘다. 1–16으로 자른다.
    uint32 maxAnisotropy = 8;
    VirtualTextureBudget budget;
};

// 런타임 가상 텍스처의 설정이다(render.virtual_texture.* — Docs/Design/VirtualTexture 3.7절).
// RendererSystemSettings에 실려 렌더 lane에 간다.
struct RuntimeVirtualTextureSettings {
    // 끄면 가상 텍스처를 만들지 않고, 있던 것은 놓는다.
    bool enabled = true;
    // 화면을 그리는 view마다 통계를 글자로 적는다(9.1.5절).
    bool showStatistics = false;
    // 볼륨의 scalabilityGroup마다 긴 축의 타일 수(log2)에 더하는 값이다.
    int32 tileCountBias[VirtualTextureScalabilityGroupCount] = {};
    VirtualTextureSettings textures;

    // 타일 수를 정하는 값만 뽑는다. 호스트가 RenderSceneConnection에도 준다.
    RenderVirtualTextureTileSettings TileSettings() const noexcept {
        RenderVirtualTextureTileSettings tiles;
        tiles.enabled = enabled;
        for (uint8 group = 0; group < VirtualTextureScalabilityGroupCount; ++group) {
            tiles.tileCountBias[group] = tileCountBias[group];
        }

        return tiles;
    }

    // 볼륨에 더할 값이다. 그룹이 없으면 0이다.
    int32 TileCountBias(uint8 scalabilityGroup) const noexcept {
        return TileSettings().TileCountBias(scalabilityGroup);
    }
};

// 프레임마다의 예산을 에디터의 것(render.virtual_texture.*_in_editor)으로 바꾼다. 에디터의 화면을
// 그리는 쪽이 RendererSystemSettingsFromCVars 뒤에 부른다. 설정이 묶이지 않은 스레드에서 부르면
// Fatal이다.
ROCKS_RENDERER_API void
UseEditorVirtualTextureBudget(RuntimeVirtualTextureSettings& settings) noexcept;

} // namespace rocks::render
