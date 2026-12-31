#pragma once

#include "ShaderSourceTestSupport.h"

#include <Core/Module/ModuleEntry.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <stdio.h>
#include <string.h>

// 엔진 플러그인의 셰이더 폴더 시험(Docs/Design/ShaderSystem 16.9절)이 함께 쓰는 가짜 플러그인이다.
// fixture의 `Engine/Plugins` 아래에 쓴다.
namespace rocks::plugin_shader_test {

using namespace rocks::shader_source_test;

// `Engine/Plugins/<group>/<name>`에 기술자를 쓴다. modules와 dependencies는 JSON 배열의 내용이다.
inline bool WritePlugin(const Fixture& fixture, const char* group, const char* name,
                        const char* modules = "", const char* dependencies = "") noexcept {
    char path[FixturePathBytes];
    char text[1024];
    snprintf(path, sizeof(path), "Engine/Plugins/%s/%s/%s.rocksplugin", group, name, name);
    const int bytes =
        snprintf(text, sizeof(text),
                 "{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": "
                 "\"%s\", \"modules\": [%s], \"plugins\": [%s]}",
                 name, modules, dependencies);
    return bytes > 0 && static_cast<usize>(bytes) < sizeof(text) &&
           fixture.Write(path, StringView(text));
}

// `Engine/Plugins/<group>/<name>/Shaders/<file>`에 쓴다.
inline bool WriteShader(const Fixture& fixture, const char* group, const char* name,
                        const char* file, StringView text) noexcept {
    char path[FixturePathBytes];
    snprintf(path, sizeof(path), "Engine/Plugins/%s/%s/Shaders/%s", group, name, file);
    return fixture.Write(path, text);
}

// `Engine/Plugins/<group>` 폴더를 지운다.
inline bool RemoveGroup(const Fixture& fixture, const char* group) noexcept {
    char relative[FixturePathBytes];
    char path[FixturePathBytes];
    snprintf(relative, sizeof(relative), "Engine/Plugins/%s", group);
    return fixture.Child(relative, path, sizeof(path)) &&
           static_cast<bool>(
               platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), path, strlen(path)));
}

// 실제로 컴파일하는 시험의 플러그인 `Paint`다. 모듈은 PaintRuntime이고, 원문이 같은 폴더의
// Paint.rsh를 include한다.
inline constexpr char PaintModules[] = "{\"name\": \"PaintRuntime\", \"type\": \"Runtime\"}";
inline constexpr char PaintSource[] = "#include \"/Plugin/Paint/Paint.rsh\"\n"
                                      "float4 PSMain() : SV_Target { return PaintColor(); }\n";
inline constexpr char PaintRed[] = "float4 PaintColor() { return float4(1.0, 0.0, 0.0, 1.0); }\n";
inline constexpr char PaintGreen[] = "float4 PaintColor() { return float4(0.0, 1.0, 0.0, 1.0); }\n";

inline bool WritePaint(const Fixture& fixture, const char* group, StringView color) noexcept {
    return WritePlugin(fixture, group, "Paint", PaintModules) &&
           WriteShader(fixture, group, "Paint", "Paint.rsf", PaintSource) &&
           WriteShader(fixture, group, "Paint", "Paint.rsh", color);
}

// Paint가 켜진 실행 파일의 모듈 표다.
inline constexpr ModuleTableRow PaintModuleTable[] = {{.name = "Core"}, {.name = "PaintRuntime"}};

} // namespace rocks::plugin_shader_test
