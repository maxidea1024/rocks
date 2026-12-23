#pragma once

#include "Editors/InspectorAssetMenu.h"
#include "InspectorAssetLookup.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 공개 에셋 칸들의 값 연결 공통 부분이다(Docs/Design/RocksStrata 29장 ST6d 세부 7). 고르기 조건,
// 글, 찾아가기, 편집기 열기는 여기 하나이고, 값을 읽고 쓰는 것만 칸마다 다르다:
// InspectorObjectEntryBox는 객체 handle, InspectorAssetEntryBox는 에셋 id.
class InspectorEntryAssetValue : public InspectorAssetValue {
public:
    InspectorEntryAssetValue(Allocator& allocator, const InspectorAssetContext& context,
                             TypeId allowedType, bool allowClear, Delegate<bool()>&& enabled,
                             Delegate<bool(AssetId)>&& filter = {}) noexcept;

    bool IsReadOnly() const noexcept override;
    bool IsClearable() const noexcept override;
    Result<bool> Accepts(AssetId asset) const noexcept override;
    Result<void> DisplayName(AssetId asset, String& out) const noexcept override;
    Result<void> ReferenceText(String& out) const noexcept override;
    Result<AssetId> Parse(StringView text) const noexcept override;
    Result<AssetId> Selected() const noexcept override;
    Result<void> BrowseTo() const noexcept override;
    bool CanEditAsset() const noexcept override;
    Result<void> EditAsset() const noexcept override;
    ShellAssetBrowsing* Browsing() const noexcept override;
    void Warn(StringView action, ErrorCode error) const noexcept override;

protected:
    TypeRegistry& Types() const noexcept;
    // 지금 값의 에셋이다(빈 값·모르는 패키지 NotFound, 세션 없음 NotReady).
    Result<AssetId> CurrentAsset() const noexcept;
    // 허용 타입 lease다(0이면 빈 lease — 모든 타입). 오류: 세션 없음 NotReady, 타입 조회 오류.
    Result<TypeLease> Expected() const noexcept;
    // expected로 고르는 조건이다(expected가 살아 있는 동안 쓴다).
    InspectorAssetTarget TargetFor(const Result<TypeLease>& expected) const noexcept;

    Allocator& allocator_;
    InspectorAssetContext context_;
    TypeId allowedType_{};
    bool allowClear_ = true;
    Delegate<bool()> enabled_;
    // 타입이 맞는 에셋을 더 거른다. 묶이지 않으면 거르지 않는다.
    Delegate<bool(AssetId)> filter_;
};

// 칸 하나의 메뉴와 줄이다.
struct InspectorEntryParts {
    SharedPtr<InspectorAssetMenu> menu;
    SharedPtr<ui::Element> line;
};

// value를 보이는 메뉴와 줄을 만든다. 오류: 세션이 열려 있는데 allowedType이 등록되지 않은 타입이면
// 그 조회 오류(후보가 늘 비는 칸을 만들지 않는다), 할당·줄 짓기 실패.
Result<InspectorEntryParts> MakeInspectorEntryParts(Allocator& allocator, const InspectorRowUi& ui,
                                                    TypeId allowedType,
                                                    SharedPtr<InspectorAssetValue> value) noexcept;

// line의 글과 켜짐을 지금 값으로 다시 맞춘다. 오류: 짓지 않은 줄 NotReady, 글 셰이핑 오류.
Result<void> RefreshInspectorEntryLine(const SharedPtr<ui::Element>& line) noexcept;

} // namespace rocks::editor
