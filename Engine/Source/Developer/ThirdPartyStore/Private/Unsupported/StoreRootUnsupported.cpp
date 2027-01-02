#include <ThirdPartyStore/ThirdPartyStore.h>

// 저장소는 개발 호스트(Windows·macOS)에만 있다.
namespace rocks::third_party {

platform::FileStatus GetStoreRoot(char*, usize, usize& bytes) noexcept {
    bytes = 0;
    return {platform::FileCode::Unsupported, 0};
}

} // namespace rocks::third_party
