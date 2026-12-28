#include "ClipEventSame.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Object/ObjectRegistry.h>
#include <Object/ValueSame.h>
#include <ObjectSerialization/StructRecord.h>
#include <Base/Compiler.h>

namespace rocks::editor {

namespace clip_event_same {

using Settings = InstancedStruct<ClipEventSettings>;

// 설정은 타입이 정해져 있지 않아 저장하는 byte로 견준다. 앞에 타입의 id가 있다.
bool IsSame(EditorPackageSet& packages, const Settings& a, const Settings& b,
            Allocator& scratch) noexcept {
    if (a.IsEmpty() || b.IsEmpty()) {
        return a.IsEmpty() && b.IsEmpty();
    }

    const auto save = [&](const Settings& settings) noexcept {
        return SaveStructRecord(scratch, packages.Registry(), packages.Access(), settings.Type(),
                                settings.Data());
    };
    const auto left = save(a);
    const auto right = save(b);
    return left && right && rocks::detail::SameValue(left.Value(), right.Value());
}

} // namespace clip_event_same

bool IsSameClipEvent(EditorPackageSet& packages, const ClipEvent& a, const ClipEvent& b,
                     Allocator& scratch) noexcept {
    using rocks::detail::SameValue;
    bool isSame = SameValue(a.time, b.time) && SameValue(a.duration, b.duration) &&
                  a.track == b.track && SameValue(a.name, b.name) && SameValue(a.type, b.type) &&
                  SameValue(a.triggerChance, b.triggerChance) &&
                  a.triggerOnDedicatedServer == b.triggerOnDedicatedServer &&
                  a.triggerOnFollower == b.triggerOnFollower &&
                  SameValue(a.triggerWeightThreshold, b.triggerWeightThreshold) &&
                  a.filterType == b.filterType && a.filterLod == b.filterLod &&
                  a.immediate == b.immediate;
#if ROCKS_WITH_EDITOR_DATA
    isSame = isSame && a.linkMethod == b.linkMethod && SameValue(a.linkSlot, b.linkSlot);
#endif
    return isSame && clip_event_same::IsSame(packages, a.settings, b.settings, scratch);
}

} // namespace rocks::editor
