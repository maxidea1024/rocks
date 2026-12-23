#pragma once

#include <AssetRuntime/PerPlatformInt32.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::world_fixture {

// 설정 화면 시험 struct다(Docs/Design/RocksStrata 31장 ST5g3). Editor branch는 Editor
// Preferences(사용자 층 — UserConfig 필드만 쓴다), 그 밖 branch는 Project Settings(프로젝트 층)에
// 선다. 시험이 자기 config 문맥에 RegisterSettings로 등록한다.

// Editor Preferences 절이다(표시 이름·도움말 메타가 있다).
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "SettingsProbe"), DisplayName = "Probe Editor",
             Help = "Probe editor preferences")
struct SettingsProbeEditor {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Grid", UserConfig) int32 gridSize = 10;
    ROCKS_PROPERTY(Edit, Category = "Grid", UserConfig) float snapScale = 1.0f;
    // 재시작해야 효력을 갖는 사용자 설정이다.
    ROCKS_PROPERTY(Edit, Category = "Startup", UserConfig, RestartRequired) int32 workers = 2;
    // UserConfig가 아니므로 Editor Preferences에서 읽기 전용이다.
    ROCKS_PROPERTY(Edit, Category = "Grid") bool locked = false;
};

// Project Settings 절이다(표시 이름 메타가 없다 — 타입 이름의 기본 표시 이름이 보인다).
ROCKS_STRUCT(Settings(Branch = "Game", Section = "ProbeRules"))
struct SettingsProbeRules {
    ROCKS_GENERATED_BODY()

    explicit SettingsProbeRules(Allocator& allocator) noexcept
        : title(allocator), poolSize(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Rules") int32 maxPlayers = 4;
    ROCKS_PROPERTY(Edit, Category = "Rules") String title;
    ROCKS_PROPERTY(Edit, Category = "Rules", RestartRequired) bool hardcore = false;
    // 플랫폼별 값이다(29장 ST6d8 — 설정 객체의 덮어쓰기 행).
    ROCKS_PROPERTY(Edit, Category = "Rules") PerPlatformInt32 poolSize;
};

// Project Settings Engine 범주 절이다(Render branch — 범주 기본 Engine).
ROCKS_STRUCT(Settings(Branch = "Render", Section = "ProbeRender"))
struct SettingsProbeRender {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Render") float exposure = 1.0f;
};

// 노출 필드가 없는 설정이다(사용자 상태만 — 설정 화면에 절이 없다, 31장 세부 1 개정 20).
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "ProbeHidden"))
struct SettingsProbeHidden {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(UserConfig) int32 openCount = 0;
};

} // namespace rocks::world_fixture
