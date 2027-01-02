#include <EnginePlume/EnginePlumeSettings.h>

#include "EnginePlumeVariables.h"

// EnginePlume CVar 등록의 공개 입구다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.12절).
namespace rocks {

Result<void> RegisterEnginePlumeSettings(config::ConfigContext& context) noexcept {
    return engine_plume_variables::Register(context);
}

} // namespace rocks
