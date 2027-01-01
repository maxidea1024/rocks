#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks::bake_extract {

struct ExtractGame;
struct ExtractState;

// 창구의 일이 방금 asset을 읽었다고 적는다(Docs/Design/Ignis 14.20.9절 "에셋의 판"). 읽은 결과가
// 기댄 에셋을 dependencies에 더한다: asset과, 열 때 찾지 못한 참조다. 뒤의 것은 그 에셋이 생기면
// 결과가 달라진다. 읽지 못한 에셋도 적는다. 빈
// id면 아무것도 하지 않는다. 추출에 보관이 없으면 아무것도 하지 않는다. 오류: 할당
// 실패.
Result<void> NoteRead(ExtractState& state, const ExtractGame& game, AssetId asset,
                      Array<AssetId>& dependencies) noexcept;

// 창구의 일이 내용은 읽지 않고 가리키기만 한 assets를 적는다. 사라지면 가리킨 쪽을 다시 읽어야
// 한다. 빈 id는 건너뛴다. 추출에 보관이 없으면 아무것도 하지 않는다. 오류: 할당 실패.
Result<void> NoteReferences(ExtractState& state, const ExtractGame& game,
                            Span<const AssetId> assets) noexcept;

// 간직한 것을 쓴다고 적는다. dependencies는 그것이 기댄 에셋이다. 추출의 끝에서 그대로인지 본다.
// 오류: 할당 실패.
Result<void> NoteKept(ExtractState& state, Span<const AssetId> dependencies) noexcept;

} // namespace rocks::bake_extract
