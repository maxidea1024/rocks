#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Element;

// 도메인이 더한 방식(DistributionForm::Custom)의 이름과 내용을 주는 곳이다(Docs/Design/UiToolkit
// 53.12.7절). custom은 DistributionMode::custom 번호다. 상자보다 오래 살아야 한다.
class DistributionCustomContent {
public:
    // 메뉴에 보이는 이름이다.
    virtual Text Name(uint32 custom) const noexcept = 0;
    // 방식을 한 줄로 설명한다. 비어 있어도 된다.
    virtual Text Description(uint32 custom) const noexcept = 0;
    // 비어 있으면 기본 그림이다.
    virtual VectorImageKey Icon(uint32 custom) const noexcept = 0;
    // 값 칸 자리에 들어갈 내용이다. 상자가 방식을 보일 때마다 새로 부른다.
    virtual Result<SharedPtr<Element>> MakeContent(uint32 custom) noexcept = 0;

protected:
    ~DistributionCustomContent() = default;
};

} // namespace rocks::ui
