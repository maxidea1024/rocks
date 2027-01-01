#pragma once

namespace rocks {

struct BakeExtractResult;

} // namespace rocks

namespace rocks::bake_session {

// 같은 장면(revision)을 다시 추출한 from에서 장면 밖의 값만 to로 옮긴다: 지문, 진단, 물체의 주인,
// Level 목록, 셀 묶음. 장면이 같아도 이것들은 다를 수 있다. to의 장면은 건드리지 않으므로, worker를
// 기다리는 스레드가 그 장면을 읽고 있어도 된다. from의 장면은 비어 있어도 된다.
ROCKS_IGNIS_API void AdoptSceneValues(BakeExtractResult& from, BakeExtractResult& to) noexcept;

} // namespace rocks::bake_session
