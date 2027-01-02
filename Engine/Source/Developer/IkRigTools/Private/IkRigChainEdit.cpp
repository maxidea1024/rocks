#include "ItemNames.h"

#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <IkRig/IkHierarchy.h>
#include <IkRig/IkRig.generated.h>
#include <IkRigTools/IkRigChainEdit.h>

// rig의 리타깃 사슬을 고치는 일이다(Docs/Design/IkRig 6.4절).

namespace rocks {
namespace {

struct ChainPlace {
    int32 startBone = -1;
    usize chain = 0;
    NameLease name;
};

} // namespace

Result<Name> ChooseIkRigChainName(const IkRig& rig, StringView text, NamePool& names,
                                  usize ignored) noexcept {
    return ik_rig_edit_detail::ChooseUniqueName(rig.chains.View(), text.TrimAscii(), ignored, names,
                                                rig.chains.GetAllocator());
}

Result<Name> AddIkRigChain(IkRig& rig, StringView name, IkRigChain chain,
                           NamePool& names) noexcept {
    auto chosen = ChooseIkRigChainName(rig, name, names);
    if (!chosen) {
        return chosen;
    }

    chain.name = chosen.Value();
    if (auto added = rig.chains.TryPushBack(chain); !added) {
        return Result<Name>::Failure(added.Error());
    }

    return chosen;
}

bool RenameIkRigChain(IkRig& rig, usize chain, Name to) noexcept {
    if (chain >= rig.chains.Size() || ik_rig_edit_detail::IsSameText(rig.chains[chain].name, to)) {
        return false;
    }

    rig.chains[chain].name = to;
    return true;
}

Result<bool> SortIkRigChains(IkRig& rig, const IkHierarchy& hierarchy, NamePool& names) noexcept {
    Allocator& allocator = rig.chains.GetAllocator();
    Array<ChainPlace> places(allocator);
    for (usize index = 0; index < rig.chains.Size(); ++index) {
        auto name = names.Acquire(rig.chains[index].name);
        if (!name) {
            return Result<bool>::Failure(name.Error());
        }

        ChainPlace place;
        place.startBone = hierarchy.FindBone(rig.chains[index].startBone);
        place.chain = index;
        place.name = Move(name.Value());
        if (auto added = places.TryPushBack(Move(place)); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    places.Sort([](const ChainPlace& left, const ChainPlace& right) noexcept {
        if (left.startBone != right.startBone) {
            return left.startBone < right.startBone;
        }

        const int order = CompareIgnoringAsciiCase(left.name.View(), right.name.View());
        return order != 0 ? order < 0 : left.chain < right.chain;
    });

    bool isChanged = false;
    Array<IkRigChain> sorted(allocator);
    for (const ChainPlace& place : places) {
        isChanged = isChanged || place.chain != sorted.Size();
        if (auto added = sorted.TryPushBack(rig.chains[place.chain]); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (isChanged) {
        rig.chains = Move(sorted);
    }

    return Result<bool>::Success(isChanged);
}

} // namespace rocks
