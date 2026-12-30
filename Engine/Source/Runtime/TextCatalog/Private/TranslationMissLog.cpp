#include "TranslationMissLog.h"
#include "TextCatalogLog.h"
#include <Core/Guid.h>
#include <Localization/TextMemory.h>
#include <TextCatalog/TextCatalogTrace.h>
#include <TextCatalog/TextService.h>

// 번역 누락 진단 구현이다(Docs/Design/Localization 8.7절, LZ3d3).
namespace rocks {

TraceCounter MissingTranslationsCounter{"text.translation.missing", TraceCounterKind::Integer};
TraceCounter StaleTranslationsCounter{"text.translation.stale", TraceCounterKind::Integer};

} // namespace rocks

namespace rocks::textcatalog {

namespace {

// gate 아래에서 정하고 gate 밖에서 남길 로그다.
enum class MissLogReport : uint8 {
    None,
    Miss,
    Limit,
    AllocationFailed,
};

// 로그의 Problem 자리 문구다.
constexpr StringView MissingTranslationProblem = "no translation";
constexpr StringView StaleTranslationProblem = "the translation is out of date";

// 카운터를 쥔(마지막으로 게시한) 언어의 진단이다. 프로세스 전역이라 TextService가 여럿이어도
// 하나다. 잠금 순서는 이 gate 다음 진단의 gate다(OnTranslationMissing은 이 gate를 잡지 않는다).
platform::Mutex& TranslationCounterOwnerGate() noexcept {
    static platform::Mutex gate;
    return gate;
}

TranslationMissLog* translationCounterOwner = nullptr;

} // namespace

TranslationMissLog::TranslationMissLog(const CultureTag& culture) noexcept
    : culture_(culture), reported_(TextAllocator()) {
}

TranslationMissLog::~TranslationMissLog() noexcept {
    platform::LockGuard owner(TranslationCounterOwnerGate());
    if (translationCounterOwner == this) {
        translationCounterOwner = nullptr;
    }
}

void TranslationMissLog::Activate() noexcept {
    // 다른 서비스의 언어가 카운터를 쥐고 있어도 먼저 끈다(마지막으로 게시한 언어의 값 — 8.7절).
    platform::LockGuard owner(TranslationCounterOwnerGate());
    if (translationCounterOwner != nullptr && translationCounterOwner != this) {
        translationCounterOwner->SetActive(false);
    }

    translationCounterOwner = this;
    platform::LockGuard lock(gate_);
    active_ = true;
    MissingTranslationsCounter.Set(missing_);
    StaleTranslationsCounter.Set(stale_);
}

void TranslationMissLog::Deactivate() noexcept {
    platform::LockGuard owner(TranslationCounterOwnerGate());
    SetActive(false);
    if (translationCounterOwner == this) {
        translationCounterOwner = nullptr;
    }
}

void TranslationMissLog::ResetCounters() noexcept {
    platform::LockGuard owner(TranslationCounterOwnerGate());
    if (translationCounterOwner != nullptr) {
        translationCounterOwner->SetActive(false);
        translationCounterOwner = nullptr;
    }

    MissingTranslationsCounter.Set(0);
    StaleTranslationsCounter.Set(0);
}

void TranslationMissLog::SetActive(bool active) noexcept {
    platform::LockGuard lock(gate_);
    active_ = active;
}

void TranslationMissLog::OnTranslationMissing(const TextTranslationMiss& miss) noexcept {
    MissLogReport report = MissLogReport::None;
    ErrorCode error = ErrorCode::None;
    {
        platform::LockGuard lock(gate_);
        if (reported_.Contains(miss.id)) {
            return;
        }

        if (reported_.Count() >= MaxReportedTranslationMisses) {
            if (limitReported_) {
                return;
            }

            limitReported_ = true;
            report = MissLogReport::Limit;
        } else if (auto added = reported_.Add(miss.id); !added) {
            if (allocationReported_) {
                return;
            }

            allocationReported_ = true;
            report = MissLogReport::AllocationFailed;
            error = added.Error();
        } else {
            report = MissLogReport::Miss;
            int64& count = miss.stale ? stale_ : missing_;
            ++count;
            if (active_) {
                (miss.stale ? StaleTranslationsCounter : MissingTranslationsCounter).Add(1);
            }
        }
    }

    const StringView culture = culture_.View();
    switch (report) {
    case MissLogReport::Miss: {
        const StringView problem = miss.stale ? StaleTranslationProblem : MissingTranslationProblem;
        if (miss.key.IsEmpty()) {
            Log::Warning(LogTextCatalog, "Text {TextId} in culture '{Culture}': {Problem}", miss.id,
                         culture, problem);
        } else {
            Log::Warning(LogTextCatalog,
                         "Text '{Key}' ({TextId}) in culture '{Culture}': {Problem}", miss.key,
                         miss.id, culture, problem);
        }

        break;
    }
    case MissLogReport::Limit:
        Log::Warning(LogTextCatalog,
                     "Culture '{Culture}' has more than {Limit} texts without a current "
                     "translation; further ones are not reported",
                     culture, MaxReportedTranslationMisses);
        break;
    case MissLogReport::AllocationFailed:
        Log::Error(LogTextCatalog,
                   "A translation miss in culture '{Culture}' could not be recorded ({Error}); "
                   "further recording failures are not reported",
                   culture, ErrorCodeName(error));
        break;
    case MissLogReport::None:
        break;
    }
}

} // namespace rocks::textcatalog
