#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

namespace editor {

class RegistryEditing;

} // namespace editor

// 팔레트에서 고른 식생 타입 여럿을 한 문서로 보인다(Docs/Design/Foliage 11.11절 "세부 정보").
// Inspector와 편집 명령이 문서 하나의 객체만 다루기 때문이다. 편집 기록은 에셋 편집의 것이라
// 저장 표시와 되돌리기가 에셋 창과 같다.
//
// 수명: editing과 packages를 빌린다. 둘보다 먼저 부순다. 소유 스레드 전용이다.
class FoliageTypeDocument final : public editor::EditDocument {
public:
    // 열린 타입 하나다.
    struct Entry {
        AssetId type{};
        ObjectHandle package{};
        ObjectHandle object{};

        bool operator==(const Entry&) const noexcept = default;
    };

    FoliageTypeDocument(Allocator& allocator, editor::RegistryEditing& editing,
                        const EditorPackageSet& packages) noexcept;
    ~FoliageTypeDocument() override;

    // 담는 타입을 바꾼다. 끌기가 남았으면 부르지 않는다. 보는 쪽은 앞의 대상을 먼저 놓는다.
    void SetEntries(Array<Entry>&& entries) noexcept;
    Span<const Entry> Entries() const noexcept {
        return entries_.View();
    }

    bool Contains(ObjectHandle object) const noexcept override;
    EditScope TargetScope(ObjectHandle object) const noexcept override;
    // 하나라도 쓸 수 없는 패키지면 참이다.
    bool IsReadOnly() const noexcept override;
    bool ConcernsPackages(Span<const AssetId> packages) const noexcept override;

private:
    const EditorPackageSet& packages_;
    Array<Entry> entries_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
