#pragma once

#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <NetBotTool/NetBotRun.h>

namespace rocks::net {

// 지금 상태를 JSON 한 줄로 쓴다(끝에 줄바꿈이 있다). NetBot을 자식으로 띄운 쪽이 모두 Playing이
// 되기를 기다리거나 까닭을 보는 데 쓴다. 오류: out의 것.
ROCKS_NETBOTTOOL_API Result<void> WriteNetBotStatus(const NetBotRun& run,
                                                    StringBuilderBase& out) noexcept;

// 끝난 실행의 조건과 결과를 JSON 문서 하나로 쓴다. 비밀번호와 토큰은 들지 않는다. 봇이 하지 않는 일
// (client_input, 상태를 푸는 것)도 적는다. 오류: out의 것.
ROCKS_NETBOTTOOL_API Result<void> WriteNetBotReport(const NetBotRun& run,
                                                    StringBuilderBase& out) noexcept;

// 앞의 줄을 쓴 뒤로 알릴 만한 것이 바뀌었는지다. 단계, 봇의 수, 명단 파일의 상태를 본다.
class ROCKS_NETBOTTOOL_API NetBotStatusWatch {
public:
    static constexpr uint64 IntervalNs = 1'000'000'000;

    // 봇이 줄지어 붙는 동안 줄이 쏟아지지 않는다.
    static constexpr uint64 LeastNs = 100'000'000;

    // 줄을 쓸 때면 참이다. 바뀌었거나 IntervalNs가 지났다.
    bool IsDue(const NetBotRun& run, uint64 nowNs) noexcept;

private:
    static constexpr usize CountKinds = 7;

    uint64 writtenNs_ = 0;
    uint32 counts_[CountKinds] = {};
    NetBotRunStage stage_ = NetBotRunStage::Idle;
    NetBotLevelsFile levels_ = NetBotLevelsFile::Unused;
    bool hasWritten_ = false;
};

} // namespace rocks::net
