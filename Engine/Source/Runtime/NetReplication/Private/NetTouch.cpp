#include <NetReplication/NetTouch.h>

namespace rocks::net {

StringView NetTouchText(NetTouch touch) noexcept {
    switch (touch) {
    case NetTouch::None:
        return "as placed";
    case NetTouch::NotJudged:
        return "not compared with the saved values";
    case NetTouch::Late:
        return "registered after its level";
    case NetTouch::Saved:
        return "restored from a save";
    case NetTouch::Value:
        return "a replicated field changed";
    case NetTouch::Place:
        return "it moved or was attached";
    case NetTouch::Component:
        return "a component was enabled, disabled, shown or hidden";
    case NetTouch::Structure:
        return "a component or subobject was added or removed";
    case NetTouch::Owner:
        return "a connection owns or controls it";
    case NetTouch::Linked:
        return "a reference saved in its level was filled in";
    case NetTouch::Group:
        return "its group, filter or replicated fields were changed";
    case NetTouch::Memory:
        return "there was no memory to keep the saved values";
    case NetTouch::Disabled:
        return "net.repl.skip_untouched is off";
    case NetTouch::Resent:
        return "its whole state was asked for again";
    case NetTouch::Rpc:
        return "an RPC was called on it";
    }

    return "unknown";
}

} // namespace rocks::net
