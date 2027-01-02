#pragma once

#include <Base/Types.h>

namespace rocks {

class ProjectPluginSet;

} // namespace rocks

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::ui {

class VectorImageAtlas;

} // namespace rocks::ui

namespace rocks::editor {

// 켜진 플러그인의 에디터 아이콘을 atlas에 등록한다(Docs/Design/Foliage 11.11절): 플러그인마다
// `<플러그인>/Content/Editor/Icons` 아래의 SVG이고, 키는 그 폴더 기준의 경로다. 그래서 플러그인은
// 자기 이름의 폴더 아래에 둔다(`Foliage/Paint`). 등록한 수를 돌려준다. 폴더가 없는 플러그인은
// 지나가고, 읽지 못한 폴더는 까닭을 Warning으로 남기고 다음 플러그인으로 간다.
//
// 사용 예(셸 — 플러그인 목록을 정한 바로 뒤):
//   (void)RegisterPluginIcons(icons, platform::PhysicalFileSystem(), plugins);
usize RegisterPluginIcons(ui::VectorImageAtlas& atlas, platform::FileSystem& files,
                          const ProjectPluginSet& plugins) noexcept;

} // namespace rocks::editor
