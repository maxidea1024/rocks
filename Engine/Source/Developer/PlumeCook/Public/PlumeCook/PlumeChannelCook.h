#pragma once

#include <AssetCooker/CookProcessor.h>

// PlumeChannel(효과 채널) 쿠킹 처리기다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.10절). 런타임과 같은 PlumeChannelLayout::Make로 변수 목록을
// 검사하고 기본 쓰기로 쿠킹 패키지를 쓴다. 실행 중에 처음 알던 잘못을 쿠킹에서 먼저 잡는다.
//
// 진단: 대표 에셋이 채널이 아님 TypeMismatch, layout 실패(빈 이름·겹치는 이름·모르는 타입·둘 수
// 없는 타입) InvalidSetting(CorruptData — Error 로그는 Make가 남겼다), handler·finalWritePhase가
// enum 범위 밖 InvalidSetting(CorruptData), 아직 없는 처리기 종류(Islands·GameplayBurst)는 처리기
// 경고 UnsupportedSetting(런타임에서 Unsupported다 — 그 단계가 생기면 지운다).
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   PlumeChannelCookProcessor channelCook;
//   context.cookProcessors = {&RegisterPlumeChannelCookProcessor, &channelCook};
//
// 수명: 처리기는 상태가 없다. 스레드: 쿠킹 실행기 스레드(Registry 소유 스레드) 전용이다.
namespace rocks {

// 처리기 정체성이다(버전 1: PU11b1 첫 판). 검사나 출력이 바뀌면 버전을 올린다.
inline constexpr NuggetProcessorId PlumeChannelCookProcessorId{
    Guid{0x524f434b504c4348ull, 0x0000000000000001ull},
    Guid{0x524f434b504c4356ull, 0x0000000000000001ull}};

class ROCKS_PLUMECOOK_API PlumeChannelCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return PlumeChannelCookProcessorId;
    }

    void WriteSettingsKey(NuggetKeyWriter& writer,
                          const AssetIndexEntry& entry) const noexcept override;
    Result<void> Cook(CookContext& context) const noexcept override;
};

// 처리기 표에 PlumeChannel 처리기로 넣는다(state는 PlumeChannelCookProcessor — null이면
// InvalidArgument).
ROCKS_PLUMECOOK_API Result<void>
RegisterPlumeChannelCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
