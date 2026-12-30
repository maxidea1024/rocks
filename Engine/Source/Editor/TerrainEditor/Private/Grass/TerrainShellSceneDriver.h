#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainGrassSceneDriver.h"

namespace rocks::editor {

class ShellExtensions;

} // namespace rocks::editor

namespace rocks {

class PendingWorkRegistry;

// 셸의 장면 렌더 서비스(ShellSceneRendering)로 장면을 진행한다. 서비스는 셸이 장치를 연 동안만
// 있으므로 부를 때마다 찾는다. 없으면 그릴 수 없다.
//
// 수명: extensions와 work를 빌린다. work는 셰이더처럼 뒤에서 하는 일의 등록소이고, 없으면(null)
// 그 일이 나아가는지는 알 수 없다.
class TerrainShellSceneDriver final : public TerrainGrassSceneDriver {
public:
    TerrainShellSceneDriver(const editor::ShellExtensions& extensions,
                            const PendingWorkRegistry* work) noexcept;

    bool CanRender() const noexcept override;
    uint64 LoadingCount() const noexcept override;
    bool IsContentCurrent() const noexcept override;
    void Advance() noexcept override;

private:
    const editor::ShellExtensions& extensions_;
    const PendingWorkRegistry* work_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
