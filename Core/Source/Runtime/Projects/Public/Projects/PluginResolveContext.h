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
};

} // namespace rocks
