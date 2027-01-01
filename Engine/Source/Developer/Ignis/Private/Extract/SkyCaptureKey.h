#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>

namespace rocks {

struct BakeExtractResult;

} // namespace rocks

namespace rocks::bake_extract {

struct ExtractState;

// CapturedScene 하늘의 cube를 정하는 입력의 키다. 같으면 다시 찍지 않는다(BakeExtractCache::sky).
// 레벨 지문의 하늘 항목(Docs/Design/Ignis 14.9.10절)에 cube의 크기와 하반구 값, 장면 원점, 메모리
// 상한을 더한다. 하늘에 찍는 물체가 있으면(hasTargets) 모든 인스턴스와 광원, 할당한 라이트맵의
// 해상도도 더한다: 물체의 색은 그것을 비추는 것에 달렸다. 없으면 물체를 옮겨도 키가 같다.
//
// 표면과 하늘 재질의 상수가 준비된 뒤에 부른다. 오류: 할당 실패.
Result<ContentHash> SkyCaptureKey(ExtractState& state, BakeExtractResult& out,
                                  bool hasTargets) noexcept;

} // namespace rocks::bake_extract
