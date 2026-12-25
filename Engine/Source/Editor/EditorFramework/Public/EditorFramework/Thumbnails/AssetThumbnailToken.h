#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AssetThumbnailService;

// 썸네일 하나를 쓰고 있다는 표다(AssetThumbnailService::Request). 사는 동안 서비스는 그 그림을
// 만들고 버리지 않는다. 놓으면 아직 만들지 않은 그림은 만들기 줄에서 빠진다. 서비스보다 오래 살아도
// 된다(그 뒤에는 아무 일도 하지 않는다). 옮길 수만 있다. UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API AssetThumbnailToken {
public:
    AssetThumbnailToken() noexcept = default;
    AssetThumbnailToken(AssetThumbnailToken&& other) noexcept;
    AssetThumbnailToken& operator=(AssetThumbnailToken&& other) noexcept;
    ~AssetThumbnailToken() noexcept;

    AssetThumbnailToken(const AssetThumbnailToken&) = delete;
    AssetThumbnailToken& operator=(const AssetThumbnailToken&) = delete;

    void Reset() noexcept;

    bool IsValid() const noexcept {
        return static_cast<bool>(link_);
    }

    AssetId Asset() const noexcept {
        return asset_;
    }

private:
    friend class AssetThumbnailService;

    // 서비스로 가는 길이다. 서비스가 부서질 때 끊는다.
    struct Link {
        AssetThumbnailService* service = nullptr;
    };

    AssetThumbnailToken(SharedPtr<Link> link, uint64 handle, AssetId asset) noexcept
        : link_(Move(link)), handle_(handle), asset_(asset) {
    }

    SharedPtr<Link> link_;
    uint64 handle_ = 0;
    AssetId asset_;
};

} // namespace rocks::editor
