#pragma once

#include <Base/Compiler.h>
#include <Projects/DescriptorValues.h>

// 플러그인 해석 문맥이다(C# PluginContext — Docs/Design/BuildTargets 3.6절 BS4): 이번 빌드·실행의
// 타깃 종류·플랫폼·구성. 조건 있는 참조와 플러그인 지원 플랫폼, 모듈 포함 규칙을 이것으로 판정한다.
// Asan·Coverage 빌드는 configuration을 Debug로 준다.
//
// 사용 예(Rocks Strata — Development 빌드의 Windows 에디터):
//   const PluginResolveContext context{.targetType = DescriptorTargetType::Editor,
//                                      .platform = DescriptorPlatform::Windows,
//                                      .configuration = DescriptorConfiguration::Development};
namespace rocks {

struct PluginResolveContext {
    DescriptorTargetType targetType = DescriptorTargetType::Game;
    DescriptorPlatform platform = DescriptorPlatform::Windows;
    DescriptorConfiguration configuration = DescriptorConfiguration::Debug;
    // 출시 대상이 아니라 호스트에서 도는 도구의 문맥이다(에셋 명령·에디터 원천 — platform은 도구가
    // 도는 호스트). 참이면 프로젝트 targetPlatforms에 platform이 없어도 되고, platform을 지원하지
    // 않는 플러그인과 조건이 이 문맥과 맞지 않아 꺼진 의존은 오류 대신 뺀다(Android 전용 프로젝트를
    // Windows에서 쿠킹한다). 기술자가 "enabled": false로 끈 의존은 그대로 오류다. 빌드는 늘 대상
    // 플랫폼으로 해석하므로 C#에 대응이 없다(BuildTargets 3.10절 2항, 개정 51).
    bool hostTool = false;
};

// 이 프로세스의 플랫폼과 구성으로 만든 문맥이다. 게임은 자기 타깃 종류로 부른다.
//
//   plugins.Resolve(MakePluginContext(DescriptorTargetType::Server));
constexpr PluginResolveContext MakePluginContext(DescriptorTargetType targetType) noexcept {
    static_assert(ROCKS_PLATFORM_WINDOWS || ROCKS_PLATFORM_MAC || ROCKS_PLATFORM_ANDROID ||
                      ROCKS_PLATFORM_IOS,
                  "DescriptorPlatform has no value for this platform");
    return PluginResolveContext{.targetType = targetType,
                                .platform = ROCKS_PLATFORM_WINDOWS   ? DescriptorPlatform::Windows
                                            : ROCKS_PLATFORM_ANDROID ? DescriptorPlatform::Android
                                            : ROCKS_PLATFORM_IOS     ? DescriptorPlatform::IOS
                                                                     : DescriptorPlatform::MacOS,
                                .configuration = ROCKS_BUILD_DEBUG ? DescriptorConfiguration::Debug
                                                 : ROCKS_BUILD_DEVELOPMENT
                                                     ? DescriptorConfiguration::Development
                                                     : DescriptorConfiguration::Release};
}

// 프로젝트를 여는 도구(에셋 명령, 에디터의 콘텐츠와 Tryout)의 문맥이다. Editor 타깃을 호스트 도구
// 규칙으로 본다(Docs/Design/BuildTargets 3.10절 2항).
constexpr PluginResolveContext MakeToolPluginContext() noexcept {
    PluginResolveContext context = MakePluginContext(DescriptorTargetType::Editor);
    context.hostTool = true;
    return context;
}

} // namespace rocks
