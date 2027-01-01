#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 프로젝트·플러그인 기술자의 enum 값이다(Docs/Design/RocksStrata 30.4절 5, BuildTargets 3.1·3.6절).
// 철자는 C# Rocks.Build enum 이름 그대로이고 대소문자를 구분한다(기술자에 적는 철자). 값 순서도
// C#과 같다. 이름 표(…Names)의 index가 enum 값이다.
namespace rocks {

// 기술자 형식 버전이다(C# DescriptorReader.CurrentFileVersion과 같다).
inline constexpr int64 DescriptorFileVersion = 1;

// 플러그인 기술자 확장자다(프로젝트 기술자는 ProjectLocation.h의 ProjectDescriptorExtension).
inline constexpr StringView PluginDescriptorExtension = ".rocksplugin";

// 타깃 종류다(C# TargetType — UE TargetType과 같은 다섯 값).
enum class DescriptorTargetType : uint8 {
    Game,
    Editor,
    Client,
    Server,
    Program
};

inline constexpr StringView DescriptorTargetTypeNames[] = {"Game", "Editor", "Client", "Server",
                                                           "Program"};

// 플랫폼이다(C# NativePlatform).
enum class DescriptorPlatform : uint8 {
    Windows,
    MacOS,
    Android,
    IOS
};

inline constexpr StringView DescriptorPlatformNames[] = {"Windows", "MacOS", "Android", "IOS"};

// 플러그인 참조 조건의 구성이다(C# PluginConfiguration — Asan·Coverage 빌드는 Debug로 본다).
enum class DescriptorConfiguration : uint8 {
    Debug,
    Development,
    Release
};

inline constexpr StringView DescriptorConfigurationNames[] = {"Debug", "Development", "Release"};

// 기술자 모듈 type이다(C# ModuleType — BuildTargets 3.1절 표).
enum class DescriptorModuleType : uint8 {
    Runtime,
    Developer,
    Editor,
    ServerOnly,
    ClientOnly,
    // 쿠킹 전 에셋에만 있는 형식·노드의 모듈이다(UE UncookedOnly). 에디터 데이터가 있는 타깃에만
    // 들어간다.
    UncookedOnly
};

inline constexpr StringView DescriptorModuleTypeNames[] = {
    "Runtime", "Developer", "Editor", "ServerOnly", "ClientOnly", "UncookedOnly"};

// 게임 기능이 엔진 시작 때 자동으로 갈 상태다(C# GameFeatureState —
// Docs/Design/ModularGameplay 5.1절).
enum class DescriptorGameFeatureState : uint8 {
    Installed,
    Registered,
    Loaded,
    Active
};

inline constexpr StringView DescriptorGameFeatureStateNames[] = {"Installed", "Registered",
                                                                 "Loaded", "Active"};

// 기술자 모듈 적재 단계다(C# LoadingPhase — 모듈 로더 3.11절).
enum class DescriptorLoadingPhase : uint8 {
    EarliestPossible,
    PostConfigInit,
    PreDefault,
    Default,
    PostDefault,
    PostEngineInit,
    None
};

inline constexpr StringView DescriptorLoadingPhaseNames[] = {
    "EarliestPossible", "PostConfigInit", "PreDefault", "Default",
    "PostDefault",      "PostEngineInit", "None"};

} // namespace rocks
