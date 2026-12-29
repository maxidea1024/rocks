#pragma once

#include "ExchangeRigNames.h"

#include <ControlRig/ControlRigControl.h>
#include <ControlRig/ControlRigElement.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

// 에셋에 적힌 컨트롤에 대해 노드의 대응이 묻는 것이다(Docs/Design/UnrealExchange 27.8절). 받는
// 이름은 모두 UE의 이름이고, 만들기 그래프가 만들 컨트롤은 모른다. 만들 때 받은 것은 모두 이
// 객체보다 오래 산다. 상태를 바꾸지 않는다.
class ExchangeRigControls {
public:
    ExchangeRigControls(Span<const ControlRigElement> elements,
                        Span<const ControlRigControl> controls,
                        const ExchangeRigNames& elementNames, NamePool& names) noexcept
        : elements_(elements), controls_(controls), elementNames_(elementNames), names_(names) {
    }

    // 컨트롤의 종류를 RigControlType의 이름으로 준다. 없는 컨트롤이면 "Unknown"이다. 오류: 이름
    // 풀의 오류.
    Result<StringView> TypeOf(StringView control) const noexcept;

    // 컨트롤의 모든 성분에 최소와 최대가 있는지다. 모르는 컨트롤이면 거짓이다. 오류: 이름 풀의
    // 오류.
    Result<bool> IsLimited(StringView control) const noexcept;

    // control의 채널 가운데 보이는 이름(없으면 이름)이 channel인 것이다. channel에 적힌 모듈의
    // 이름은 보지 않는다. 없으면 빈 이름이다. 오류: 이름 풀의 오류.
    Result<Name> FindChannel(StringView control, StringView channel) const noexcept;

private:
    // UE의 컨트롤 text의 Rocks 이름이다. 이름이 될 수 없으면 빈 이름이다.
    Result<Name> Find(StringView text) const noexcept;
    const ControlRigControl* FindControl(Name name) const noexcept;

    Span<const ControlRigElement> elements_;
    Span<const ControlRigControl> controls_;
    const ExchangeRigNames& elementNames_;
    NamePool& names_;
};

} // namespace rocks::exchange_detail
