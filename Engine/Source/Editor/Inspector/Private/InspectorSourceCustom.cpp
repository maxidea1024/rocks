#include "InspectorSource.h"

#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>

// 사용자 정의 행·묶음과 다시 짓기 요청이다(Docs/Design/RocksStrata 29장 ST6d 세부 6 ST6d4).
namespace rocks::editor {

static_assert(InspectorNoCustom == InspectorLayoutBuilder::NoCustomParent);

Result<void> InspectorSource::SetRefreshWake(Delegate<void(bool)>&& wake) noexcept {
    if (!refreshSignal_) {
        auto made = SharedPtr<InspectorRefreshSignal>::TryMake(allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        refreshSignal_ = Move(made.Value());
    }

    // 요청은 표시만 하고 보기를 깨운다(다시 읽기가 구조 바뀜으로 다시 짓는다). 사용자 정의
    // delegate 안이면 바로 다시 읽지 않는다(표·기록을 쓰는 중이다).
    refreshWake_ = Move(wake);
    refreshSignal_->request = Delegate<void()>::CreateLambda([this]() noexcept {
        refreshRequested_ = true;
        refreshWake_.ExecuteIfBound(customCallDepth_ == 0);
    });
    return Result<void>::Success();
}

void InspectorSource::RetireCustoms() noexcept {
    customShown_.Clear();
    if (customCallDepth_ == 0) {
        retiredCustoms_.Clear();
        customs_.Clear();
        return;
    }

    // 실행 중인 delegate가 이 기록에 있을 수 있다 — 지우지 않고 옮긴다(옮기기 실패면 남겨 둔다:
    // 표 마디가 다시 지어지므로 남은 기록은 다음 짓기에서 지운다).
    if (auto reserved = retiredCustoms_.TryReserve(retiredCustoms_.Size() + customs_.Size());
        !reserved) {
        return;
    }

    for (InspectorLayoutBuilder::Custom& custom : customs_) {
        (void)retiredCustoms_.TryPushBack(Move(custom));
    }

    customs_.Clear();
}

Result<void> InspectorSource::TakeCustoms(Span<InspectorLayoutBuilder* const> layouts,
                                          Array<InspectorBuildCustom>& out) noexcept {
    RetireCustoms();
    // 배치마다 끝 번호다. 묶음 번호는 그 배치 안 번호이므로 저장소 번호로 옮긴다.
    Array<usize> ends(allocator_);
    for (InspectorLayoutBuilder* layout : layouts) {
        const auto start = static_cast<uint32>(customs_.Size());
        if (auto taken = layout->TakeCustoms(customs_); !taken) {
            return taken;
        }

        for (usize index = start; index < customs_.Size(); ++index) {
            if (customs_[index].parent != InspectorLayoutBuilder::NoCustomParent) {
                customs_[index].parent += start;
            }
        }

        if (auto pushed = ends.TryPushBack(customs_.Size()); !pushed) {
            return pushed;
        }
    }

    if (auto reserved = customShown_.TryReserve(customs_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.TryReserve(customs_.Size()); !reserved) {
        return reserved;
    }

    uint32 source = 0;
    for (uint32 index = 0; index < customs_.Size(); ++index) {
        while (index >= ends[source]) {
            ++source;
        }

        const InspectorLayoutBuilder::Custom& custom = customs_[index];
        const bool shown = CustomShown(index);
        // 예약했으므로 실패하지 않는다.
        (void)customShown_.TryPushBack(static_cast<uint8>(shown));
        (void)out.TryPushBack(InspectorBuildCustom{.category = custom.category.View(),
                                                   .source = source,
                                                   .tag = custom.tag.View(),
                                                   .parent = custom.parent,
                                                   .group = custom.group,
                                                   .initiallyCollapsed = custom.initiallyCollapsed,
                                                   .shown = shown,
                                                   .row = &custom.row});
    }

    return Result<void>::Success();
}

bool InspectorSource::CustomShown(uint32 custom) const noexcept {
    const InspectorLayoutBuilder::Custom& record = customs_[custom];
    if (record.row.visible.IsBound()) {
        const CustomCall call(*this);
        if (!record.row.visible.Execute()) {
            return false;
        }
    }

    return record.parent == InspectorLayoutBuilder::NoCustomParent || CustomShown(record.parent);
}

void InspectorSource::ReadCustoms() noexcept {
    // 요청은 실제로 다시 지을 때(SetTargets) 지운다 — 다시 짓지 않는 읽기가 끼어도 남는다.
    if (refreshRequested_) {
        structureChanged_ = true;
    }

    for (uint32 index = 0; index < customs_.Size() && index < customShown_.Size(); ++index) {
        if ((customShown_[index] != 0) != CustomShown(index)) {
            structureChanged_ = true;
            return;
        }
    }
}

const InspectorLayoutBuilder::Custom* InspectorSource::CustomOf(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr || node->custom == InspectorNoCustom || node->custom >= customs_.Size()) {
        return nullptr;
    }

    return &customs_[node->custom];
}

void InspectorSource::DescribeCustom(const InspectorNode& node,
                                     ui::PropertyGridItem& out) const noexcept {
    if (node.custom == InspectorNoCustom || node.custom >= customs_.Size()) {
        return;
    }

    const InspectorCustomRow& row = customs_[node.custom].row;
    // 검색 글자는 원문이다(격자 filterText는 문자열 — 내부 이름처럼 번역 화면에서도 영어로 찾는다,
    // 번역한 이름은 격자가 행 label 언어로 찾는다).
    out.filterText = row.filterText.SourcePattern();
    out.internalName = StringView();
    out.readOnly = false;
    out.enabled = true;
    if (row.enabled.IsBound()) {
        const CustomCall call(*this);
        out.enabled = row.enabled.Execute();
    }

    out.valueWidth = row.valueWidth;
    // 되돌리기 화살표는 reset이 있고 resetVisible(비면 참)일 때다(29장 ST6d5 — UE
    // OverrideResetToDefault).
    out.customResetVisible = false;
    if (row.reset.IsBound()) {
        out.customResetVisible = true;
        if (row.resetVisible.IsBound()) {
            const CustomCall call(*this);
            out.customResetVisible = row.resetVisible.Execute();
        }
    }
}

bool InspectorSource::ResetCustom(uint64 key) noexcept {
    const InspectorLayoutBuilder::Custom* custom = CustomOf(key);
    if (custom == nullptr || custom->group) {
        return false;
    }

    const InspectorCustomRow& row = custom->row;
    bool shown = row.reset.IsBound();
    if (shown && row.resetVisible.IsBound()) {
        const CustomCall call(*this);
        shown = row.resetVisible.Execute();
    }

    bool enabled = true;
    if (shown && row.enabled.IsBound()) {
        const CustomCall call(*this);
        enabled = row.enabled.Execute();
    }

    if (!shown || !enabled) {
        Log::Warning(LogInspector, "The Inspector row {Tag} cannot be reset", custom->tag.View());
        return true;
    }

    const CustomCall call(*this);
    row.reset.Execute();
    return true;
}

Result<SharedPtr<ui::Element>>
InspectorSource::MakeCustomElement(const InspectorRowFactory& factory, Allocator& allocator,
                                   bool required) const noexcept {
    if (!factory.IsBound()) {
        return required ? Result<SharedPtr<ui::Element>>::Failure(ErrorCode::InvalidArgument)
                        : Result<SharedPtr<ui::Element>>::Success({});
    }

    const CustomCall call(*this);
    auto made = factory.Execute(allocator);
    if (!made) {
        return made;
    }

    if (required && !made.Value()) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::InvalidArgument);
    }

    return made;
}

Result<SharedPtr<ui::Element>> InspectorSource::MakeNameElement(const ui::PropertyGridItem& item,
                                                                Allocator& allocator) noexcept {
    const InspectorLayoutBuilder::Custom* custom = CustomOf(item.key);
    if (custom == nullptr || custom->group) {
        return Result<SharedPtr<ui::Element>>::Success({});
    }

    return MakeCustomElement(custom->row.makeName, allocator, false);
}

Result<SharedPtr<ui::Element>>
InspectorSource::MakeWholeRowElement(const ui::PropertyGridItem& item,
                                     Allocator& allocator) noexcept {
    const InspectorLayoutBuilder::Custom* custom = CustomOf(item.key);
    if (custom == nullptr) {
        return Result<SharedPtr<ui::Element>>::Success({});
    }

    return MakeCustomElement(custom->row.makeWholeRow, allocator, false);
}

} // namespace rocks::editor
