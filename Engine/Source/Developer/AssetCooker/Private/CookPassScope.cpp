#include <AssetCooker/CookPassScope.h>
#include <AssetCooker/CookProcessor.h>

// 쿠킹 pass다(Docs/Design/Terrain 14.6.1절).
namespace rocks {

namespace {

// at번째 처리기가 앞에서 이미 나왔는가다(같은 처리기를 여러 타입에 등록한 경우).
bool SeenEarlier(const CookProcessorTable& processors, usize at) noexcept {
    for (usize index = 0; index < at; ++index) {
        if (&processors.ProcessorAt(index) == &processors.ProcessorAt(at)) {
            return true;
        }
    }

    return false;
}

} // namespace

CookPassScope::CookPassScope(const CookProcessorTable& processors) noexcept
    : processors_(&processors) {
}

CookPassScope::~CookPassScope() noexcept {
    End();
}

Result<void> CookPassScope::Begin() noexcept {
    if (active_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    active_ = true;
    for (; begun_ < processors_->ProcessorCount(); ++begun_) {
        if (SeenEarlier(*processors_, begun_)) {
            continue;
        }

        if (auto begun = processors_->ProcessorAt(begun_).BeginPass(); !begun) {
            End();
            return begun;
        }
    }

    return Result<void>::Success();
}

void CookPassScope::End() noexcept {
    while (begun_ > 0) {
        --begun_;
        if (!SeenEarlier(*processors_, begun_)) {
            processors_->ProcessorAt(begun_).EndPass();
        }
    }

    active_ = false;
}

} // namespace rocks
