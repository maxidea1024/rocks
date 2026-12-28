#pragma once

#include "ClipRetargetArguments.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <PoseRetarget/RetargetGameValue.h>

namespace rocks {
class PoseRetarget;
} // namespace rocks

namespace rocks::commandlet_host {

// 인수로 적은 프로필과 게임 값이다. 리타깃 에셋에 있는 것만 받는다(Docs/Design/PoseRetarget RTD38).
class ClipRetargetChoices {
public:
    explicit ClipRetargetChoices(Allocator& allocator) noexcept
        : profiles_(allocator), gameValues_(allocator) {
    }

    // 리타깃 에셋을 열어 인수의 이름을 찾는다. 돌려주는 값은 ContinueCommand이거나 종료 코드다.
    // 그때 실패 줄은 이미 썼다.
    Result<int32> Read(CommandletOutput& output, EditSession& session,
                       const ClipRetargetArguments& arguments, AssetId retarget) noexcept;

    // 적은 차례다.
    Span<const Name> Profiles() const noexcept {
        return profiles_.View();
    }

    Span<const RetargetGameValue> GameValues() const noexcept {
        return gameValues_.View();
    }

private:
    Result<int32> ReadProfiles(CommandletOutput& output, EditSession& session,
                               const ClipRetargetArguments& arguments,
                               const PoseRetarget& asset) noexcept;
    Result<int32> ReadGameValues(CommandletOutput& output, EditSession& session,
                                 const ClipRetargetArguments& arguments,
                                 const PoseRetarget& asset) noexcept;

    Array<Name> profiles_;
    Array<RetargetGameValue> gameValues_;
};

} // namespace rocks::commandlet_host
