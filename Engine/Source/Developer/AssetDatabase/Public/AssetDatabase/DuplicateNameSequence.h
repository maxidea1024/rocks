#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>

// 고유 이름 후보 차례다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.3절 복제 이름 규칙 — UE
// CreateUniqueAssetName). 원래 이름부터, 끝 숫자를 떼어 그 수부터 올리며 자릿수를 0으로 채운다
// (`Rock` → `Rock`, `Rock1`, `Rock2`; `Rock07` → `Rock07`, `Rock08`). 숫자만인 이름은 `_`를 붙여
// 2부터다(`42` → `42_2`, `42_3`). 세션 복제·Keep Both 경로와 Asset Browser 임포트의 같은 일괄
// 이름, 임포트의 독립 에셋(Docs/Design/Font 14.3절)이 같이 쓴다(23장 23.4절 세부 2·3).
//
// 사용 예:
//   DuplicateNameSequence names("Rock");
//   String candidate(allocator);
//   for (uint32 attempt = 0; attempt < MaxDuplicateNameAttempts; ++attempt) {
//       if (!names.Next(candidate)) { break; }
//       if (IsFree(candidate.View())) { break; }
//   }
//
// 후보는 이름 규칙을 보지 않는다(자릿수를 더해 64 byte를 넘을 수 있다 — 부르는 쪽이 경로로 풀어
// 본다). 끝 숫자가 MaxDuplicateSuffix를 넘으면 그 값으로 본다(올려도 넘치지 않는다).
//
// 수명: name이 가리키는 문자열은 이 객체보다 오래 산다.
namespace rocks {

// 비었는지 보는 후보 수의 상한이다.
inline constexpr uint32 MaxDuplicateNameAttempts = 1000;

class ROCKS_ASSETDATABASE_API DuplicateNameSequence {
public:
    explicit DuplicateNameSequence(StringView name) noexcept;

    // 다음 후보 이름을 out에 쓴다(처음은 원래 이름). 오류: 할당 실패.
    Result<void> Next(String& out) noexcept;

private:
    StringView name_;
    StringView trimmed_;
    uint64 suffix_ = 0;
    usize width_ = 0;
    bool allDigits_ = false;
};

} // namespace rocks
