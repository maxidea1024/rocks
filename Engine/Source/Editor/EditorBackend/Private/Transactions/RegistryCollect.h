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

// 회수가 끝나지 않은 객체가 있을 수 있는지다: 증분 회수가 도는 중이거나 분류만 된 객체가 남았다.
// InspectLifecycle은 회수를 기다리는 객체와 회수가 끝나 붙잡힌 슬롯을 모두 Retired로 주므로, 같은
// handle로 되살리기 전에 이것도 함께 본다. 참이면 CollectNow를 부른다.
bool HasRunningReclaim(const ObjectRegistry& registry) noexcept;

} // namespace rocks::editor::detail
