#pragma once

#include <Core/Containers/Array.h>
#include <EditorBackend/AssetEditing/AssetPreSaveHook.h>
#include <EditorBackend/AssetEditing/AssetPreSaveToken.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 에셋 타입별 저장 전 hook 표다(Docs/Design/MaterialEditor 5.4절 — MED11). AssetEditing::Save가
// 대표 객체 타입의 hook을 찾아 집합 Save 직전에 부른다. 대응은 정확한 타입이다(base 사슬을 따르지
// 않는다). 셸은 확장 등록부가 표 하나를 쥐고(ShellExtensions::AssetPreSave) 편집기 모듈은
// ShellExtensions::RegisterAssetPreSave로 건다. 소유 스레드에서만 쓰고, hook 호출 안에서 등록을
// 바꾸지 않는다.
//
// 사용 예:
//   AssetPreSaveHooks hooks(allocator);
//   auto token = hooks.Register(GeneratedType<Material>::Id(), AssetPreSaveHook::CreateLambda(
//       [](const AssetPreSaveArgs& args) noexcept { return SyncReferences(args); }));
//   AssetEditing editing(allocator, set, documents, {}, &hooks);
//
// 수명: 토큰과 이 표를 쓰는 AssetEditing보다 오래 산다(소멸할 때 등록이 남으면 Fatal).
class ROCKS_EDITORBACKEND_API AssetPreSaveHooks {
public:
    explicit AssetPreSaveHooks(Allocator& allocator) noexcept;
    ~AssetPreSaveHooks() noexcept;
    AssetPreSaveHooks(const AssetPreSaveHooks&) = delete;
    AssetPreSaveHooks& operator=(const AssetPreSaveHooks&) = delete;

    // type의 hook을 건다. 오류: 빈 type·hook 없음 InvalidArgument, 같은 type AlreadyExists, 할당
    // 실패 OutOfMemory.
    Result<AssetPreSaveToken> Register(TypeId type, AssetPreSaveHook&& hook) noexcept;

    // type의 hook이다(없으면 null). 다음 등록 변경까지 유효하다.
    const AssetPreSaveHook* Find(TypeId type) const noexcept;

    // 등록된 hook 수다(AssetEditing은 0이면 대표 객체 조회 없이 저장한다).
    usize Count() const noexcept {
        return entries_.Size();
    }

private:
    friend class AssetPreSaveToken;

    struct Entry {
        uint64 handle = 0;
        TypeId type{};
        AssetPreSaveHook hook{};
    };

    void Release(uint64 handle) noexcept;

    Array<Entry> entries_;
    uint64 nextHandle_ = 1;
};

} // namespace rocks::editor
