#pragma once

#include <AssetDatabase/PluginTypeOwners.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 타입이 등록되지 않은 까닭과 할 일을 플러그인 이름으로 알리는
// 글이다(Docs/Design/BuildTargets 3.15절 BD63). 레벨을 열 때의 알림과 Asset Browser의 툴팁이 같이
// 쓴다. asset은 그 타입을 쓰는 것의 이름이고 문장의 주어다. projectFile은 프로젝트 기술자의
// 경로다(파일 이름만 보인다).
//
// 사용 예:
//   if (const auto owner = session.FindPluginType(type); owner.HasValue()) {
//       const Text tip =
//           MissingPluginText(Text::FromValue("Meadow"), *owner, session.ProjectFile());
//   }
ROCKS_EDITORFRAMEWORK_API Text MissingPluginText(const Text& asset, const PluginTypeOwner& owner,
                                                 StringView projectFile) noexcept;

// state의 까닭을 로그에 적을 때 쓰는 문장 조각이다("the project turns it off").
ROCKS_EDITORFRAMEWORK_API StringView MissingPluginReason(PluginTypeState state) noexcept;

} // namespace rocks::editor
