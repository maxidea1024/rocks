#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>

namespace rocks::net {

// schema 등록, 한도, 놓친 통지다(Docs/Design/GameNetworking 10.5절).
inline constexpr LogCategory LogNetRepl{"NetRepl"};

} // namespace rocks::net
