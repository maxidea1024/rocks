#include <UiFramework/Assets/UiFontSource.h>

#include <Platform/Fatal.h>

namespace rocks::ui {

UiFontSource::~UiFontSource() noexcept {
    // 붙은 FontText가 남았으면 다음 프레임이 부서진 소스를 부른다.
    if (attachedTexts_ != 0) {
        platform::Fatal("A UI font source was destroyed while a FontText still uses it; detach it "
                        "with RemoveFontSource first");
    }
}

} // namespace rocks::ui
