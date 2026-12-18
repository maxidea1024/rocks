#include <Core/Assert.h>
#include <Object/RefusedRequestCapture.h>

namespace rocks {

namespace {

// 이 스레드의 현재 창이다(ObjectRuntime 모듈 안에만 두어 모듈마다 사본이 생기지 않게 한다).
thread_local RefusedRequestCapture* t_currentCapture = nullptr;

} // namespace

RefusedRequestCapture::RefusedRequestCapture() noexcept : previous_(t_currentCapture) {
    t_currentCapture = this;
}

RefusedRequestCapture::~RefusedRequestCapture() {
    ROCKS_ASSERT(t_currentCapture == this); // 창은 연 순서의 반대로 닫는다(스택 객체)
    t_currentCapture = previous_;
}

RefusedRequestCapture* RefusedRequestCapture::Current() noexcept {
    return t_currentCapture;
}

void RefusedRequestCapture::Note(ObjectHandle target, StringView code) noexcept {
    if (count_ == 0) {
        target_ = target;
        code_ = code;
    }

    ++count_;
}

} // namespace rocks
