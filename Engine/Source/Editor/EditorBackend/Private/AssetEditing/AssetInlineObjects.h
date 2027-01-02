#pragma once

#include <EditorBackend/InlineObjects/InlineObjectEdits.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class InlineObjectInitializers;
class TransactionHistory;

namespace detail {

// 에셋 문서의 안쪽 객체 편집이다. 하위 객체를 기록하는 진입점(AssetSubobjectEdits.h)을 쓴다.
class AssetInlineObjects final : public InlineObjectEdits {
public:
    AssetInlineObjects(TransactionHistory& history, EditorPackageSet& packages) noexcept;

    void SetInitializers(const InlineObjectInitializers* initializers) noexcept {
        initializers_ = initializers;
    }

    Result<ObjectHandle> Create(ObjectHandle outer, Guid field, TypeId type,
                                StringView name) noexcept override;
    Result<ObjectHandle> Duplicate(ObjectHandle source, Guid field,
                                   StringView name) noexcept override;
    Result<void> Destroy(Span<const InlineObjectRemoval> objects) noexcept override;

private:
    // 만든 객체에 초기화 함수를 부른다. 실패하면 객체를 지운다.
    Result<ObjectHandle> Initialize(const InlineObjectRemoval& created, bool duplicated) noexcept;

    TransactionHistory& history_;
    EditorPackageSet& packages_;
    const InlineObjectInitializers* initializers_ = nullptr;
};

} // namespace detail

} // namespace rocks::editor
