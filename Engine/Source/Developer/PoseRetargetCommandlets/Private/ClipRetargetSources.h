#pragma once

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks::commandlet_host {

// clip-retarget이 옮길 에셋이다. 같은 에셋은 한 번만 있다.
class ROCKS_POSERETARGETCOMMANDLETS_API ClipRetargetSources {
public:
    explicit ClipRetargetSources(Allocator& allocator) noexcept;

    // argument의 에셋을 더한다. 에셋이 아니면 폴더로 보고 그 아래의 클립과 컴포지션을 모두
    // 더한다. 폴더에도 없으면 옮긴 에셋의 옛 경로로 보고 별칭으로 찾는다. 돌려주는 값은
    // ContinueCommand이거나 종료 코드다. 그때 실패 줄은 이미 썼다.
    Result<int32> Add(CommandletOutput& output, const EditSession& session,
                      StringView argument) noexcept;

    // 적은 차례다. 폴더 안에서는 경로의 차례다.
    Span<const AssetId> Assets() const noexcept {
        return assets_.View();
    }

    // 이름을 적지 않았고 폴더에서만 찾은 에셋인지다. 여기에 없는 에셋이면 거짓이다.
    bool IsFromFolder(AssetId asset) const noexcept;

private:
    Result<void> AddAsset(AssetId asset, bool isFromFolder) noexcept;
    // 폴더에 클립이나 컴포지션이 있었는지를 준다. 그런 폴더가 없으면 거짓이다. 오류: OutOfMemory.
    Result<bool> AddFolder(const AssetIndex& index, StringView folder) noexcept;

    Allocator* allocator_;
    Array<AssetId> assets_;
    // 값은 폴더에서만 찾았는지다.
    HashMap<AssetId, bool, SeededHash<AssetId>> isFromFolder_;
};

} // namespace rocks::commandlet_host
