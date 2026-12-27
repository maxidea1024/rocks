#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

struct NotificationInfo;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
struct MeshBatchSummary;

// 묶기 결과를 알림의 글과 모양으로 바꾼다(Docs/Design/RocksStrata 58.4절). 링크는 달지 않는다.
ui::NotificationInfo MakeMeshBatchNotice(Allocator& allocator,
                                         const MeshBatchSummary& summary) noexcept;

// 까닭이 로그에 있어 Show Log 링크가 필요한 결과인지다(실패했거나 묶지 못한 컴포넌트가 있다).
bool IsMeshBatchLogWorthReading(const MeshBatchSummary& summary) noexcept;

// 결과를 셸 알림으로 보인다. 더하지 못하면 알림 서비스가 Warning을 남긴다.
void ShowMeshBatchNotice(EditorNotifications& notifications, Allocator& allocator,
                         const MeshBatchSummary& summary) noexcept;

} // namespace rocks::editor
