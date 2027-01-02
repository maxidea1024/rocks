#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class InlineObjectInitializers;

namespace detail {

class AssetInlineObjects;

} // namespace detail

// 열린 에셋 패키지 하나의 문서다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.4절 — UE 에셋
// 편집기 하나). AssetEditing이 만들고 소유한다(OpenDocument — 직접 만들지 않는다). 한 집합의 에셋
// 문서는 RegistryEditing 하나(기록부 하나)를 나눠 쓰고, 기록부 통지는 자기 패키지 것만
// 센다(ConcernsPackages). 대상은 그 패키지의 살아 있는 객체이고 모두 원형이다(EditorMetadata 7.3
// (a)). undo 장벽은 걸지 않는다(STD28 — 모달 편집기가 원하면 History().PushUndoBarrier()를 직접
// 쓴다).
//
// 사용 예:
//   auto opened = editing.OpenDocument(heroId);
//   if (!opened) { return Result<void>::Failure(opened.Error()); }
//   AssetDocument& document = *opened.Value();
//   (void)commands.SetProperty(document.Id(), ...);
class ROCKS_EDITORBACKEND_API AssetDocument final : public EditDocument {
public:
    // editing은 set Registry의 편집 기반, package는 열린 패키지 id의 Package 객체다.
    AssetDocument(Allocator& allocator, RegistryEditing& editing, EditorPackageSet& set, AssetId id,
                  ObjectHandle package) noexcept;
    ~AssetDocument() override;

    AssetId GetAssetId() const noexcept {
        return id_;
    }

    ObjectHandle Package() const noexcept {
        return package_;
    }

    // 살아 있고 Outermost가 이 패키지인 객체인지다.
    bool Contains(ObjectHandle object) const noexcept override;

    // 늘 Archetype이다(에셋 객체는 배치 인스턴스가 아니다).
    EditScope TargetScope(ObjectHandle object) const noexcept override;

    // SetReadOnly 값이거나 패키지가 읽기 전용(EditorPackageInfo::readOnly — 열린 뒤 MarkReadOnly
    // 포함)이다.
    bool IsReadOnly() const noexcept override;

    // packages에 이 패키지가 있는지다(빈 목록은 모름 — 참).
    bool ConcernsPackages(Span<const AssetId> packages) const noexcept override;

    // 하위 객체를 기록하며 만들고 지운다(AssetSubobjectEdits.h).
    InlineObjectEdits* InlineObjects() noexcept override;

    // 새 안쪽 객체를 고치는 함수의 테이블을 건다(null이면 없음). 이 문서보다 오래 산다.
    void SetInlineObjectInitializers(const InlineObjectInitializers* initializers) noexcept;

    // 안쪽 객체 기능을 만들고 문서를 시작한다. 오류: 할당 실패, EditDocument::Start의 오류.
    Result<void> Start() noexcept override;

    AssetDocument* AsAssetDocument() noexcept override {
        return this;
    }

private:
    EditorPackageSet& set_;
    AssetId id_;
    ObjectHandle package_;
    UniquePtr<detail::AssetInlineObjects> inlineObjects_;
    const InlineObjectInitializers* initializers_ = nullptr;
};

} // namespace rocks::editor
