#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::editor {

struct ProjectPictureFile;

// 홈 화면 타일에 보일 프로젝트 그림의 UI 텍스처다(Docs/Design/RocksStrata 43.4.5절 5 — UE
// SProjectBrowser의 FSlateDynamicImageBrush). Refresh가 파일을 읽어 올리고, 수정 시각과 크기가 같은
// 파일은 다시 읽지 않는다.
//
// 사용 예(타일을 다시 묶을 때):
//   pictures.Refresh(descriptors);
//   content.image = pictures.Find(descriptor);   // 그림이 없으면 NoUiTexture
//
// 오류: 읽지 못한 그림은 Warning을 한 번 남기고 그림 없음으로 둔다(파일이 바뀌면 다시 읽는다).
// 수명: allocator·files·renderer는 이 객체보다 오래 산다. 소멸자가 텍스처를 놓는다. UI 스레드
// 전용이다.
class HomePictures {
public:
    HomePictures(Allocator& allocator, platform::FileSystem& files,
                 ui::UiRenderer& renderer) noexcept;
    ~HomePictures() noexcept;

    HomePictures(const HomePictures&) = delete;
    HomePictures& operator=(const HomePictures&) = delete;

    // descriptors(`.rocksproject` 경로)의 그림만 남긴다: 새 파일·바뀐 파일을 읽고, 목록에 없는
    // 프로젝트의 텍스처를 놓는다. 앞서 Find가 준 id는 이 뒤에 쓰지 않는다.
    void Refresh(Span<const StringView> descriptors) noexcept;
    // descriptor의 그림이다(없거나 읽지 못했으면 NoUiTexture).
    ui::UiTextureId Find(StringView descriptor) const noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : descriptor(allocator), path(allocator) {
        }

        String descriptor;
        // 읽은 파일이다. 읽지 못했어도 적어 같은 파일을 되풀이해 읽지 않는다.
        String path;
        int64 modifiedTicks = 0;
        uint64 size = 0;
        ui::UiTextureId texture = ui::NoUiTexture;
        bool listed = false;
    };

    Entry* FindEntry(StringView descriptor) noexcept;
    void RefreshOne(StringView descriptor) noexcept;
    // 파일을 읽어 텍스처로 올린다(실패하면 NoUiTexture).
    ui::UiTextureId Load(const ProjectPictureFile& file) noexcept;
    void ReleaseTexture(Entry& entry) noexcept;

    Allocator& allocator_;
    platform::FileSystem& files_;
    ui::UiRenderer& renderer_;
    Array<Entry> entries_;
};

} // namespace rocks::editor
