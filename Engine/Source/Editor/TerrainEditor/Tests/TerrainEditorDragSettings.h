#pragma once

// 끄는 동안 병합하는 프로젝트 설정의 시험 틀이다(Docs/Design/Terrain 5.7절 TN2d4c2 — 에디터 데이터
// 빌드). TerrainEditorMergeDragTests, TerrainEditorSplineUpdateTests,
// TerrainEditorGroupWatchTests가 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>

namespace rocks::test::terrain_editor {

// 지형 프로젝트 설정을 등록한 설정 문맥이다(enabled면 끄는 동안 병합을 켠 층을 얹는다). 이 문맥을
// 쓰는 장면보다 오래 산다.
struct DragSettings {
    explicit DragSettings(bool enabled) noexcept {
        rocks::config::ConfigContext& context = fixture.Context();
        ready = RegisterTerrainTypes(fixture.registration).IsOk() &&
                context.RegisterSettings<TerrainSettings>().IsOk() && (!enabled || Enable().IsOk());
    }

    // 끄는 동안 병합을 켠다(층을 얹고 Sync).
    Result<void> Enable() noexcept {
        constexpr const char* Text =
            R"({ "Terrain": { "updateEditLayersDuringInteractiveChanges": true } })";
        rocks::config::ConfigContext& context = fixture.Context();
        if (auto added = context.AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5",
                                              "Engine", "<engine>", StringView(Text));
            !added) {
            return added;
        }

        return context.Sync();
    }

    rocks::config::ConfigContext* Context() noexcept {
        return &fixture.Context();
    }

    rocks::test::config::ConfigFixture fixture;
    bool ready = false;
};

} // namespace rocks::test::terrain_editor

#endif // ROCKS_WITH_EDITOR_DATA
