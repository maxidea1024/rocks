#pragma once

#include <AssetCommandlets/ContinueCommand.h>
#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetFileSystemBackend.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::commandlet_host {

// 명령 하나 동안 여는 에셋 너겟 캐시다(Docs/Design/AssetSystem 11장). 소멸할 때 닫는다.
//
// 예:
//   CommandNuggetCache nuggets(allocator, files);
//   auto code = nuggets.Open(output, "asset-cook", session.layout.Root());
//   if (!code || code.Value() != ContinueCommand) { return code; }
//   context.nuggets = &nuggets.Get();
class ROCKS_ASSETCOMMANDLETS_API CommandNuggetCache {
public:
    CommandNuggetCache(Allocator& allocator, platform::FileSystem& files) noexcept;
    ~CommandNuggetCache() noexcept;
    CommandNuggetCache(const CommandNuggetCache&) = delete;
    CommandNuggetCache& operator=(const CommandNuggetCache&) = delete;

    // projectRoot의 너겟 설정을 읽어 캐시를 연다. 캐시를 쓸 수 없으면(필수가 아닐 때) 경고
    // NuggetCacheDisabled 한 줄을 쓰고 캐시 없이 계속한다. command는 줄 앞에 쓰는 명령 이름이다.
    //
    // 반환: 계속하면 ContinueCommand, 아니면 실패 줄을 쓴 뒤의 종료 코드다. 오류: 할당 실패, 출력
    // 실패.
    Result<int32> Open(CommandletOutput& output, StringView command,
                       StringView projectRoot) noexcept;

    NuggetCache& Get() noexcept {
        return cache_;
    }

private:
    Allocator& allocator_;
    platform::FileSystem& files_;
    NuggetSystemClock clock_;
    NuggetCache cache_;
};

} // namespace rocks::commandlet_host
