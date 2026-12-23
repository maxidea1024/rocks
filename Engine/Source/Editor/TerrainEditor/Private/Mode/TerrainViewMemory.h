#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Terrain/Render/TerrainViewMode.h>

namespace rocks {

// 지형 모드 전용 보기를 기억한다(Docs/Design/Terrain 7.9.7절 — UE
// FEdModeLandscape::CurrentLandscapeViewMode). 모드가 끝날 때 전용 보기면 Normal로 돌리고, 다음에
// 모드가 시작할 때 되살린다. 콘솔 변수는 다음 설정 Sync에 바뀐다. 쓰지 못하면 Error 로그를 남긴다.
class TerrainViewMemory final {
public:
    void Enter() noexcept;
    void Exit() noexcept;

private:
    void Set(TerrainViewMode mode) noexcept;

    // 되살릴 전용 보기다. 없으면 Normal이다.
    TerrainViewMode kept_ = TerrainViewMode::Normal;
    // Enter가 보기를 바꿨다. 아직 적용되지 않았을 수 있다.
    bool isRestored_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
