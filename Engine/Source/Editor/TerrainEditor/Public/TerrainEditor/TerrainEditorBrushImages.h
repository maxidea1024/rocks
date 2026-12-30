#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/Brush/TerrainBrushImage.h>
#include <TerrainTools/Brush/TerrainImageChannel.h>

namespace rocks {

namespace editor {

class EditorWorldServices;

} // namespace editor

// Alpha와 Pattern 붓이 쓰는 텍스처를 붓 그림으로 읽는다(Docs/Design/Terrain 8.9.4절). 마지막에 읽은
// 하나를 기억하고, 텍스처나 channel이 다르거나 그 패키지가 바뀌면 다시 읽는다. 그림 객체가 같은
// 동안 화면 표시도 텍스처를 다시 올리지 않는다.
//
// 사용 예:
//   const SharedPtr<const TerrainBrushImage>& image =
//       service.BrushImages().Find(texture, TerrainImageChannel::Red);
//   if (!image) { ... 붓을 쓸 수 없다 ... }
//
// 수명: services를 빌린다. 게임 스레드 전용이고, 서비스 목록이 에셋을 열 수 있는 자리에서 부른다.
class ROCKS_TERRAINEDITOR_API TerrainEditorBrushImages final {
public:
    explicit TerrainEditorBrushImages(editor::EditorWorldServices& services) noexcept
        : services_(services) {
    }

    TerrainEditorBrushImages(const TerrainEditorBrushImages&) = delete;
    TerrainEditorBrushImages& operator=(const TerrainEditorBrushImages&) = delete;

    // texture(Texture2D 패키지)의 원본에서 channel을 읽은 그림이다. texture가 null이거나 읽지
    // 못했으면 비어 있다. 읽지 못한 까닭은 Error로 한 번 남긴다. 돌려준 참조는 다음 호출까지
    // 유효하다.
    const SharedPtr<const TerrainBrushImage>& Find(const AssetId& texture,
                                                   TerrainImageChannel channel) noexcept;

    // 에셋 패키지가 바뀌었다. 읽은 텍스처가 packages에 있으면 다음 Find가 다시 읽는다. packages가
    // 비면 무엇이 바뀌었는지 모르는 것이라 늘 다시 읽는다.
    void PackagesChanged(Span<const AssetId> packages) noexcept;

    // 읽은 그림이 낡아 버렸을 때(PackagesChanged) 부를 콜백이다. 편집 모드가 붓을 다시 보인다. 다시
    // 주면 바꾸고, 빈 것을 주면 부르지 않는다. 콜백 안에서 에셋을 열지 않는다.
    void SetOnDropped(Delegate<void()>&& callback) noexcept {
        onDropped_ = Move(callback);
    }

    // 기억한 그림을 놓는다. 붓이나 표시가 쥔 그림은 남는다.
    void Clear() noexcept;

private:
    Result<SharedPtr<const TerrainBrushImage>> Read(const AssetId& texture,
                                                    TerrainImageChannel channel) const noexcept;

    editor::EditorWorldServices& services_;
    // image_가 무엇을 읽은 것인지다. null이면 읽은 것이 없다. 실패한 것도 적는다.
    AssetId texture_{};
    TerrainImageChannel channel_ = TerrainImageChannel::Red;
    SharedPtr<const TerrainBrushImage> image_;
    Delegate<void()> onDropped_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
