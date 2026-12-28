#pragma once

#include <ControlRig/ControlRigData.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>

namespace rocks::detail {

// 같은 rig를 쓰는 컴포넌트들이 나눠 쓰는 자료다.
struct ControlRigDataShared final : ComponentAssetShared {
    explicit ControlRigDataShared(SharedPtr<const ControlRigData>&& value) noexcept
        : data(Move(value)) {
    }

    SharedPtr<const ControlRigData> data;
};

} // namespace rocks::detail
