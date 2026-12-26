#pragma once

#include "EditorAssetSessionTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Text/StringBuilder.h>

// 플러그인 마운트가 있는 에디터 에셋 세션 시험 장면이다(Docs/Design/AssetSystem 4.8절).
// EditorBackend 세션 시험과 AssetBrowser 시험이 같이 쓴다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor_session_test {

inline constexpr usize PluginSceneMounts = 5;

// Game·Engine 다음에 이름 순서로 Fishing(프로젝트의 게임 기능), Racing(프로젝트), Water(엔진)를 켠
// 세션 장면이다.
struct PluginSessionScene : SessionScene {
    PluginSessionScene(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : SessionScene(env, projectTag, engineTag), fishingSource(env.allocator),
          racingSource(env.allocator), waterSource(env.allocator),
          pluginSources{&gameSource, &engineSource, &fishingSource, &racingSource, &waterSource} {
    }

    bool PreparePlugins(AssetEnv& env, const Sources* contents) noexcept {
        return Prepare(env, contents) &&
               WritePlugin(project.Root(), "Fishing",
                           ", \"gameFeature\": { \"initialState\": \"Registered\" }") &&
               WritePlugin(project.Root(), "Racing", "") &&
               WritePlugin(engine.Root(), "Water", "") &&
               WriteText(project.Root(), SessionProjectFile,
                         "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ "
                         "{ \"name\": \"Fishing\", \"enabled\": true }, "
                         "{ \"name\": \"Racing\", \"enabled\": true }, "
                         "{ \"name\": \"Water\", \"enabled\": true } ] }\n");
    }

    // root/Plugins/<name>에 기술자(extra는 ", "로 시작하는 칸)와 빈 Content를 만든다.
    bool WritePlugin(StringView root, StringView name, StringView extra) noexcept {
        auto content = TryFormat(allocator, "/Plugins/{}/Content", name);
        auto file = TryFormat(allocator, "Plugins/{}/{}.rocksplugin", name, name);
        auto text = TryFormat(allocator,
                              "{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                              "\"friendlyName\": \"{}\"{} }}\n",
                              name, extra);
        return content && file && text && MakeDirectory(root, content.Value().View()) &&
               WriteText(root, file.Value().View(), text.Value().View());
    }

    bool OpenPlugins(AssetEnv& env) noexcept {
        EditorAssetSessionConfig config = Config(env);
        config.sources = pluginSources;
        return static_cast<bool>(session.Open(config));
    }

    // 프로젝트 플러그인 name의 Content 아래 relative의 절대 경로다.
    String PluginPath(StringView name, StringView relative) noexcept {
        auto path =
            TryFormat(allocator, "{}/Plugins/{}/Content/{}", project.Root(), name, relative);
        CHECK(path);
        return path ? Move(path.Value()) : String(allocator);
    }

    SessionChangeSource fishingSource;
    SessionChangeSource racingSource;
    SessionChangeSource waterSource;
    AssetChangeSource* pluginSources[PluginSceneMounts];
};

} // namespace rocks::editor_session_test

#endif
