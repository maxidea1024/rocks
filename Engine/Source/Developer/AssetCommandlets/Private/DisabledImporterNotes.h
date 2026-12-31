#pragma once

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Object/AssetId.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 임포터를 찾지 못한 까닭이 끈 플러그인이면 그 이름을 표준 오류에 한 줄로 알린다
// (Docs/Design/BuildTargets 3.15절 BD69). 종료 코드는 바꾸지 않는다. 오류: 출력 쓰기 실패, 할당
// 실패.
namespace rocks::commandlet_host {

// importerId로 가져온 asset(논리 경로)의 임포터가 끈 플러그인의 것이면 알린다. 등록된 임포터이거나
// 어느 끈 플러그인의 것도 아니면 아무것도 쓰지 않는다.
Result<void> NoteRecordedImporter(CommandletOutput& output, Allocator& allocator,
                                  StringView command, const EditSession& session, StringView asset,
                                  Guid importerId) noexcept;

// 실패한 재임포트의 대상 id(진단의 asset)를 색인에서 찾아 NoteRecordedImporter를 부른다. 색인에
// 없거나 다시 가져올 기록이 아니면 할 일이 없다.
Result<void> NoteReimportFailure(CommandletOutput& output, Allocator& allocator, StringView command,
                                 const EditSession& session, AssetId id) noexcept;

// 실패한 임포트가 고른 임포터를 끈 플러그인이 가졌으면 알린다. importer(`--importer=`)가 있으면
// 이름으로, 없으면 source의 확장자로 찾는다.
Result<void> NoteImportFailure(CommandletOutput& output, Allocator& allocator, StringView command,
                               const EditSession& session, StringView source,
                               StringView importer) noexcept;

} // namespace rocks::commandlet_host
