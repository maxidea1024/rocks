#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <TerrainEditor/TerrainBrushRenderer.h>

namespace rocks {

class RenderSceneSubsystem;
class World;

// 편집 World의 render target 창구(RenderTargetScene)로 스크립트 brush를 그린다(Docs/Design/Terrain
// 18.6절). 스크립트의 그리기와 같은 줄에 선다.
//
// 수명: world를 빌리고 먼저 부순다. 게임 스레드 전용이다.
class TerrainSceneBrushRenderer final : public TerrainBrushRenderer {
public:
    explicit TerrainSceneBrushRenderer(World& world) noexcept : world_(world) {
    }

    bool IsReady() const noexcept override;
    uint64 ConnectionSerial() const noexcept override;
    Result<RenderTargetRef> Create(TerrainBrushTarget kind, int32 sizeX,
                                   int32 sizeY) noexcept override;
    void Release(const RenderTargetRef& target) noexcept override;
    Result<uint64> BeginGroup() noexcept override;
    ErrorCode GroupError() const noexcept override;
    Result<void> EndGroup(TerrainBrushDrawDone&& done) noexcept override;
    void CancelGroup(uint64 group) noexcept override;
    Result<void> Upload(const RenderTargetRef& target, int32 sizeX, int32 sizeY,
                        render::RenderBlob&& pixels) noexcept override;
    Result<void> Copy(const RenderTargetRef& destination,
                      const RenderTargetRef& source) noexcept override;
    void Protect(const RenderTargetRef& target) noexcept override;
    Result<uint64> Read(const RenderTargetRef& target) noexcept override;
    Result<render::RenderBlob> TakeRead(uint64 read) noexcept override;

private:
    // World가 장면을 그리지 않으면 null이다.
    RenderSceneSubsystem* Scene() const noexcept;

    World& world_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
