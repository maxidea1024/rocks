#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

namespace rocks::ui {

class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

class ShellExtensions;
class ShellLevels;
class ShellSceneRendering;

// 프로젝트 썸네일을 찍는 데 쓰는 셸 부품이다. 모두 셸 실행 수명이다.
struct ProjectScreenshotParts {
    platform::FileSystem& files;
    const ShellLevels& levels;
    const ShellExtensions& extensions;
    ShellSceneRendering& scenes;
    const ui::UiRenderer& renderer;
};

// 지금 레벨 viewport에 마지막으로 그린 그림을 descriptor(`.rocksproject` 경로) 프로젝트의
// `Saved/AutoScreenshot.png`에 쓴다(Docs/Design/RocksStrata 43.4.5절 2 — UE
// FMainFrameHandler::ShutDownEditor). 새로 그리지 않고 렌더 타깃을 읽으며 끝나기를 기다린다. 썼으면
// 참이다. 프로젝트나 열린 레벨·viewport가 없거나 사람이 둔 `<이름>.png`가 있으면 쓰지 않고
// 거짓이다. 오류: 렌더 타깃 읽기·부호화·파일 IO 오류, 할당 실패.
//
// 떠 있는 창의 viewport는 UiWindowSet::Run이 끝나면서 닫히므로, 그 앞(주 창 닫기 guard가 닫기를
// 받아들일 때)에 부른다.
//
// 사용 예(주 창 닫기 guard):
//   if (auto saved = SaveProjectScreenshot(allocator, descriptor, parts); !saved) {
//       Log::Warning(…);
//   }
Result<bool> SaveProjectScreenshot(Allocator& allocator, StringView descriptor,
                                   const ProjectScreenshotParts& parts) noexcept;

} // namespace rocks::editor
