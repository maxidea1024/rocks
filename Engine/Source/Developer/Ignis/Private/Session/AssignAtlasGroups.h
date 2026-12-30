#pragma once

#include <Core/Result.h>
#include <LevelAssetsEditor/LevelStreamingRowSource.h>

namespace rocks {

struct BakeExtractResult;
class EditorPackageSet;
class World;

} // namespace rocks

namespace rocks::bake_session {

// 스트리밍 셀마다 라이트맵 atlas를 나누도록 extracted.allocationGroups를 채운다(Docs/Design/Ignis
// 14.17.3절). 묶음 번호는 셀 번호 + 1이고, 셀에 들지 않는 물체는 0이다. 스트리밍하지 않는 레벨과 주
// Level을 게시하지 않는 굽기는 비워 둔다(모두 0). source는 셀을 셀 때 쓰는 스트리밍 행의 소스다
// (LightBakeRequest::streamingRows).
//
// world는 추출한 편집 World다. 소유 스레드의 안전 지점에서 부른다. 셀을 알아내지 못하면 IGN041을
// extracted.diagnostics 끝에 더하고 비운 채로 성공한다. 결과는 맞고 셀이 텍스처를 나눠 쓸 뿐이기
// 때문이다. 실패: OutOfMemory.
Result<void> AssignAtlasGroups(World& world, EditorPackageSet& packages,
                               LevelStreamingRowSource source,
                               BakeExtractResult& extracted) noexcept;

} // namespace rocks::bake_session
