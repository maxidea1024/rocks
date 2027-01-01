#pragma once

namespace rocks::bake_extract {

struct ExtractState;

// 추출이 만들거나 꺼내 쓴 것을 보관에 되돌려 넣는다(Docs/Design/Ignis 14.20.9절 "보관"). 추출의
// 마지막에, 실패하거나 취소했어도 부른다. 마친 것만 간직한다. 보관이 없으면 아무것도 하지 않는다.
// state의 메시와 머티리얼은 비워지므로 그 뒤에 읽지 않는다.
void KeepExtracted(ExtractState& state) noexcept;

} // namespace rocks::bake_extract
