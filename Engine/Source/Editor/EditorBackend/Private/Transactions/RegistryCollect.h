#pragma once

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

} // namespace rocks

namespace rocks::editor::detail {

// 동기 회수다. 진행 중인 증분 회수를 먼저 닫는다(Marking은 취소하고, 그 뒤 단계는 회수를 미룬 채
// 끝낸다 — Collect는 증분 회수 안에서 Busy다). 지운 객체의 슬롯이 비어야 같은 handle로 되살릴 수
// 있으므로 구조 기록이 부른다. 실패는 Warning이고 what이 로그의 주어다.
//
// 사용 예:
//   CollectNow(registry, access, "Restoring asset objects");
void CollectNow(ObjectRegistry& registry, const ObjectAccessContext& access,
                const char* what) noexcept;

} // namespace rocks::editor::detail
