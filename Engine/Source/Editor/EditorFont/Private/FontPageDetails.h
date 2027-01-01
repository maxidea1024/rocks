#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetEditingListener.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class AssetEditing;
class ShellExtensions;

// Page Details 탭의 재료다. 포인터는 모두 Release까지 산다. editing만 null일 수 있다(셸 밖 — 안내
// 글만 보인다).
struct FontPageDetailsArgs {
    ShellExtensions* extensions = nullptr;
    // Font 창의 세부 재료다. document는 글꼴의 문서다. 대상과 배치는 쓰지 않는다.
    const AssetDetailsArgs* details = nullptr;
    AssetEditing* editing = nullptr;
    // 보이던 페이지의 문서가 닫혀 대상을 비웠다. 통지 안에서 부르므로 여기서 다시 Show하지 말고
    // 다음 프레임에 한다.
    Delegate<void()> closed{};
};

// Font 창의 Page Details 탭이다(Docs/Design/Font 17.7절 — UE FFontEditor의 Page Properties). 고른
// 페이지 Texture2D의 세부를 보이고 고치게 한다.
//
// 페이지는 자기 패키지의 에셋이라 문서도 따로 있다. 문서는 텍스처 편집기와 나눠 쓰며 그 창이 닫히면
// 함께 닫힌다. 그때 대상을 비우고 closed로 알린다. 여기서 연 문서는 닫지 않는다: 그사이 다른 창이
// 쓰기 시작했을 수 있고, 남은 문서는 패키지가 닫힐 때 사라진다.
//
// 사용 예:
//   if (auto ready = pageDetails_.Initialize(args); !ready) { return ready; }
//   (void)pageDetails_.Show(page->asset, page->texture);
//   (void)pageDetails_.Show({}, {});         // 고른 페이지가 없다
//   pageDetails_.Release();                  // 문서를 닫기 전. 문서 닫기 통지 안에서도 된다
//
// 수명: Release 뒤에 부순다. UI 스레드 전용이다.
class FontPageDetails final : private AssetEditingListener {
public:
    FontPageDetails() noexcept = default;
    ~FontPageDetails() noexcept;

    FontPageDetails(const FontPageDetails&) = delete;
    FontPageDetails& operator=(const FontPageDetails&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 세부 공장의 오류, 할당 실패.
    Result<void> Initialize(FontPageDetailsArgs&& args) noexcept;
    void Release() noexcept;

    // 페이지 하나를 보인다. asset이 비면 안내 글이다. 배치나 통지 밖에서 부른다. 오류: 열려 있지
    // 않은 페이지 NotFound, 문서 열기와 세부 보기의 오류. 실패하면 안내 글을 보인다.
    Result<void> Show(AssetId asset, ObjectHandle texture) noexcept;

    // 탭의 내용과 그 코드의 lease다.
    const AssetDetailsContent& Content() const noexcept {
        return content_;
    }

    // 보이는 페이지의 문서다. 없으면 null이다(시험).
    const AssetDocument* Document() const noexcept {
        return document_;
    }

private:
    void OnDocumentClosing(AssetDocument& document) noexcept override;
    void Clear() noexcept;

    AssetDetailsContent content_{};
    AssetEditing* editing_ = nullptr;
    EditCommands* commands_ = nullptr;
    AssetDocument* document_ = nullptr;
    Delegate<void()> closed_{};
    bool listens_ = false;
};

} // namespace rocks::editor
