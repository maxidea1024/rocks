#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// SDK 빌드 도구(Rocks.Build.Cli)로 도는 프로젝트 명령이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md
// 32.93절 f-D2). Game과 Sparks의 인자는 `<명령> --sdk <SDK> --project <폴더> --target <이름>Editor
// --configuration <구성>`이다.
enum class ProjectToolCommand : uint8 {
    // `game` — Editor 타깃 전체 다시 빌드(Docs/Design/RocksStrata 30.4절 7 ST7d2).
    Game,
    // `sparks` — Sparks 단계만(편집기 저장 compile — ScriptRuntime 33장 e2-D9).
    Sparks,
    // `new-project` — 템플릿으로 새 프로젝트를 만든다(Docs/Design/RocksStrata 43.4.3절 6). 인자는
    // `--sdk <SDK> --template <폴더> --name <이름> --destination <위치>`다.
    NewProject,
};

} // namespace rocks::editor
