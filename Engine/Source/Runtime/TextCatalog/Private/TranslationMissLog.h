#pragma once

#include <Core/Containers/HashSet.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <Platform/Sync.h>

namespace rocks::textcatalog {

// 언어 하나의 번역 누락 진단이다(Docs/Design/Localization 8.7절, LZ3d3). TextService가 언어마다
// 하나 만들어 그 언어의 문맥에 붙이고, 같은 언어를 다시 게시하거나 돌아와도 같은 것을 쓴다.
//
// - 처음 보는 TextId마다 Warning 하나를 남기고 그 언어의 누계(missing·stale)를 센다. 지금 게시한
//   언어(Activate)일 때만 Trace 카운터에 더한다.
// - 알린 TextId가 MaxReportedTranslationMisses에 닿으면 한도 Warning 하나 뒤 알림과 셈을 멈춘다.
// - TextId 집합 할당이 실패하면 Error 하나(처음 한 번)를 남기고 그 TextId는 알리지도 세지도 않는다.
// - 여러 스레드의 해석이 동시에 부른다. 상태는 gate 아래에서 바꾸고 로그는 gate 밖에서 남긴다.
class TranslationMissLog final : public TextTranslationObserver {
public:
    // TextId 집합은 지금 문구 allocator(TextAllocator)에 둔다.
    explicit TranslationMissLog(const CultureTag& culture) noexcept;
    ~TranslationMissLog() noexcept override;

    const CultureTag& Culture() const noexcept {
        return culture_;
    }

    // 이 언어를 게시했다: 카운터를 쥔 다른 진단(다른 TextService의 것 포함)을 끄고, 카운터를 이
    // 언어의 누계로 맞춘 뒤 이후 새 TextId마다 더한다.
    void Activate() noexcept;
    // 이 서비스가 다른 언어를 게시했거나 사라진다: 이후 이 진단은 카운터를 바꾸지 않는다.
    void Deactivate() noexcept;

    // 원문 언어를 게시했다: 카운터를 쥔 진단을 끄고 두 카운터를 0으로 맞춘다.
    static void ResetCounters() noexcept;

    void OnTranslationMissing(const TextTranslationMiss& miss) noexcept override;

private:
    void SetActive(bool active) noexcept;

    CultureTag culture_;
    platform::Mutex gate_;
    HashSet<TextId> reported_;
    int64 missing_ = 0;
    int64 stale_ = 0;
    bool active_ = false;
    bool limitReported_ = false;
    bool allocationReported_ = false;
};

} // namespace rocks::textcatalog
