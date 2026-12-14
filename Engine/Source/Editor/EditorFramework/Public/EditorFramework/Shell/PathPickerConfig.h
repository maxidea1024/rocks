#pragma once

#include <EditorFramework/Shell/PathPickerMode.h>

#include <Core/Delegate.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 경로 선택기 바뀜 알림이다. path는 고른 폴더(폴더 방식) 또는 `<폴더>/<이름>`(이름 방식)의 논리
// 경로이고 호출 동안만 산다. ready는 그 경로로 OK할 수 있는지다(폴더가 골라졌고 이름이 규칙에 맞고
// 비어 있음).
using PathPickerChanged = Delegate<void(StringView path, bool ready)>;

// 경로 선택기 설정이다(Docs/Design/RocksStrata 38장 세부 5 — UE SDlgPickPath·SDlgPickAssetPath의
// 내용). 셸 ShellAssetBrowsing::OpenPathDialog가 채워 ShellExtensions::MakePathPicker로 넘긴다.
// initialFolder·initialName은 Initialize 동안만 빌리고, delegate는 선택기가 옮겨 쥔다.
//
// 사용 예(New Level 대화상자 내용):
//   PathPickerConfig config{.mode = PathPickerMode::AssetName,
//                           .initialFolder = "/Game/Maps",
//                           .initialName = "NewLevel"};
//   config.onChanged = PathPickerChanged::CreateLambda([](StringView path, bool ready) noexcept
//   {});
struct PathPickerConfig {
    PathPickerMode mode = PathPickerMode::Folder;
    // 처음 고를 폴더(논리 경로)다. 색인에 없으면 가장 가까운 조상, 그것도 없으면 `/Game`이다.
    StringView initialFolder{};
    // 이름 방식의 처음 이름이다(폴더 방식은 쓰지 않는다).
    StringView initialName{};
    // 고른 경로·OK 가능이 바뀔 때다(Initialize 끝에 처음 값으로 한 번 부른다).
    PathPickerChanged onChanged{};
    // 이름 상자 Enter·폴더 두 번 누르기다(OK와 같은 뜻 — ready 판정은 받는 쪽이 한다).
    Delegate<void()> onConfirmed{};
};

} // namespace rocks::editor
