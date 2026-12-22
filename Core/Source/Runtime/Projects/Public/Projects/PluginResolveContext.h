#pragma once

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
    // 플랫폼으로 해석하므로 C#에 대응이 없다(BuildTargets 3.10절 2항, 개정 48).
    bool hostTool = false;
};

} // namespace rocks
