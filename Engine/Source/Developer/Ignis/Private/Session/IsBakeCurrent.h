#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

struct BakeExtractResult;
class EditorPackageSet;

} // namespace rocks

namespace rocks::bake_session {

// 게시할 Level마다 지금 저장된 자료가 extracted를 workerVersion으로 구운 결과와 같을지 본다
// (Docs/Design/Ignis 14.16.4절 "최신인지 확인"). 하나라도 다르거나 없으면 거짓이다.
// extracted는 표면을 평가하지 않은 추출이어도 된다. 자료를 잠깐 열었다가 닫는다.
//
// 실패: OutOfMemory. 읽을 수 없는 자료는 실패가 아니라 거짓이다.
Result<bool> IsBakeCurrent(EditorPackageSet& packages, const BakeExtractResult& extracted,
                           StringView workerVersion) noexcept;

// World에 있지만 게시하지 않는 Level 가운데, 구운 조명이 extracted의 장면과 맞지 않는 것을 out에
// 더한다(LightBakeOutcome::staleLevels). 라이트맵 텍스처가 사라진 것도 넣고,
// 한 번도 굽지 않은 Level은 넣지 않는다.
//
// 실패: OutOfMemory. 읽을 수 없는 자료의 Level은 넣지 않는다.
Result<void> ListStaleLevels(EditorPackageSet& packages, const BakeExtractResult& extracted,
                             Array<AssetId>& out) noexcept;

} // namespace rocks::bake_session
