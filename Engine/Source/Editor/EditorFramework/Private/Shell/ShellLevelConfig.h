#pragma once

#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <World/World.h>

namespace rocks {

class WorkerScheduler;
class WorldSubsystemCatalog;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::tags {

class TagDictionary;

} // namespace rocks::tags

namespace rocks::editor {

class EditorWorldServices;
class ShellAssets;

// 셸이 레벨을 여는 데 쓰는 재료다. 가리키는 것은 레벨 세션보다 오래 산다. 뜻은
// EditorLevelSessionConfig의 같은 이름과 같다.
struct ShellLevelParts {
    const WorldSubsystemCatalog* subsystemCatalog = nullptr;
    config::ConfigContext* settings = nullptr;
    OuterSubsystemLookup outerSubsystems{};
    EditorWorldEndHook worldEnded{};
    EditorWorldServices* worldServices = nullptr;
    const tags::TagDictionary* tags = nullptr;
    WorkerScheduler* scheduler = nullptr;
};

// 셸 레벨 세션의 설정이다. 창을 띄우는 셸(ShellLevels)과 창 없는 명령(ShellCommandletRun —
// Docs/Design/RocksStrata 55장 STD401)이 같은 설정으로 레벨을 연다. assets는 연 뒤다(WorldSettings
// 클래스를 푼다).
//
// 사용 예:
//   EditorLevelSession levels(allocator, MakeShellLevelConfig(assets, {.settings = settings}));
EditorLevelSessionConfig MakeShellLevelConfig(ShellAssets& assets,
                                              const ShellLevelParts& parts) noexcept;

} // namespace rocks::editor
