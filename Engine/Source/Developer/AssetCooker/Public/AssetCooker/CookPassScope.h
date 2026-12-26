#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class CookProcessorTable;

// 쿠킹 pass 하나다(Docs/Design/Terrain 14.6.1절 "쿠킹 pass"): cookKey를 계산할 때부터 그 키로
// 저장하는 마지막 일까지 처리기가 색인 밖의 설정을 고정하게 한다. Begin이 테이블의 처리기(기본
// 처리기 포함)마다 한 번씩 CookProcessor::BeginPass를 부르고, 없어질 때 부른 것만 역순으로
// EndPass를 부른다. 같은 처리기를 여러 타입에 등록했어도 한 번이다.
//
// 사용 예:
//   CookPassScope pass(*request.processors);
//   if (auto begun = pass.Begin(); !begun) { return begun; }
//   ... // ComputeCookKeys, CookPackages, 게시
//
// 수명: 테이블과 처리기는 pass보다 오래 산다. pass 동안 테이블에 등록하지 않는다. 할당하지 않는다.
class ROCKS_ASSETCOOKER_API CookPassScope {
public:
    explicit CookPassScope(const CookProcessorTable& processors) noexcept;
    ~CookPassScope() noexcept;

    CookPassScope(const CookPassScope&) = delete;
    CookPassScope& operator=(const CookPassScope&) = delete;

    // pass를 시작한다. 처리기 하나라도 실패하면 이미 시작한 처리기를 끝내고 그 오류를 돌려준다.
    // 이미 시작했으면 InvalidArgument다.
    Result<void> Begin() noexcept;

private:
    void End() noexcept;

    const CookProcessorTable* processors_;
    // 테이블 순서로 여기까지(이 번호 앞) 시작했다.
    usize begun_ = 0;
    bool active_ = false;
};

} // namespace rocks
