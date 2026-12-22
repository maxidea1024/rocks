#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeExternalDataCollector.h>
#include <StateTree/StateTreeInstanceData.h>

// 실행 문맥의 문맥 data·외부 data와 수집이다(UE FStateTreeExecutionContext 문맥 data·
// CollectActiveExternalData — Docs/Design/StateTree 6.5·6.6절).
namespace rocks {

namespace {

// template 없는 문맥의 로그 이름이다.
constexpr StringView StateTreeNoTemplateLabel = "None";

// view가 서술 요구를 채우는지다(필수는 설정·호환, 선택은 설정됐으면 호환 — UE :1327).
bool StateTreeViewSatisfies(const StateTreeDataView& view, const StateTreeDataDesc& desc) noexcept {
    if (!view.IsValid()) {
        return desc.requirement == StateTreeExternalDataRequirement::Optional;
    }

    return view.IsCompatibleWith(desc);
}

} // namespace

StateTreeExecutionContext::StateTreeExecutionContext(const StateTreeExecutionContext& parent,
                                                     StateTreeInstanceData& data) noexcept
    : data_(data), tags_(parent.tags_), collector_(parent.collector_) {
    const StateTreeTemplate* templ = data_.Template();
    const StateTreeTemplate* parentTempl = parent.data_.Template();
    if (templ == nullptr || parentTempl == nullptr) {
        return;
    }

    // UE bIsSameSchema: 같은 스키마면 문맥 data 번호가 같다.
    if (templ->SchemaType() != parentTempl->SchemaType()) {
        Log::Error(LogStateTree,
                   "State Tree ({Tree}) can't share the context data of '{Parent}': their schemas "
                   "don't match",
                   templ->AssetName(), parentTempl->AssetName());
        return;
    }

    // 같은 스키마 클래스라도 서술은 스키마 객체마다 정할 수 있다 — 번호·형식이 같을 때만 넘긴다
    // (UE는 번호 ensure — 조용히 일부만 넘기지 않는다).
    const Span<const StateTreeDataDesc> descs = templ->ContextDataDescs();
    const Span<const StateTreeDataDesc> parentDescs = parentTempl->ContextDataDescs();
    bool same = descs.Size() == parentDescs.Size();
    for (usize index = 0; same && index < descs.Size(); ++index) {
        same = descs[index].type == parentDescs[index].type &&
               descs[index].name == parentDescs[index].name;
    }

    if (!same) {
        Log::Error(LogStateTree,
                   "State Tree ({Tree}) can't share the context data of '{Parent}': their context "
                   "data descriptions don't match",
                   templ->AssetName(), parentTempl->AssetName());
        return;
    }

    OpenDataViews();
    for (usize index = 0; index < descs.Size(); ++index) {
        dataViews_[index] = parent.ContextView(index);
    }
}

void StateTreeExecutionContext::OpenDataViews() noexcept {
    const StateTreeTemplate* templ = data_.Template();
    if (templ == dataViewsTemplate_) {
        return;
    }

    dataViews_.Clear();
    externalCollection_ = ExternalCollection::NotCollected;
    dataViewsTemplate_ = templ;
    if (templ == nullptr) {
        return;
    }

    // 컴파일이 문맥 + 외부 수를 StateTreeMaxDataViews 이하로 지킨다(6.3절).
    const usize count = templ->ContextDataDescs().Size() + templ->ExternalDataDescs().Size();
    for (usize index = 0; index < count; ++index) {
        dataViews_.PushBack(StateTreeDataView{});
    }
}

StateTreeDataView StateTreeExecutionContext::ContextView(usize index) const noexcept {
    if (dataViewsTemplate_ == nullptr || dataViewsTemplate_ != data_.Template()) {
        return StateTreeDataView{};
    }

    return dataViews_[index];
}

bool StateTreeExecutionContext::SetContextDataByName(StringView name,
                                                     StateTreeDataView view) noexcept {
    const StateTreeTemplate* templ = data_.Template();
    if (templ == nullptr) {
        return false;
    }

    const StateTreeIndex16 index = templ->FindContextData(name);
    if (!index.IsValid()) {
        return false;
    }

    OpenDataViews();
    dataViews_[index.value] = view;
    return true;
}

StateTreeDataView StateTreeExecutionContext::ContextDataByName(StringView name) const noexcept {
    const StateTreeTemplate* templ = data_.Template();
    if (templ == nullptr) {
        return StateTreeDataView{};
    }

    const StateTreeIndex16 index = templ->FindContextData(name);
    return index.IsValid() ? ContextView(index.value) : StateTreeDataView{};
}

bool StateTreeExecutionContext::AreContextDataViewsValid() const noexcept {
    const StateTreeTemplate* templ = data_.Template();
    if (templ == nullptr) {
        return false;
    }

    const Span<const StateTreeDataDesc> descs = templ->ContextDataDescs();
    for (usize index = 0; index < descs.Size(); ++index) {
        if (!StateTreeViewSatisfies(ContextView(index), descs[index])) {
            return false;
        }
    }

    return true;
}

void StateTreeExecutionContext::SetExternalDataCollector(
    StateTreeExternalDataCollector* collector) noexcept {
    // UE ensure: 갱신 중 바꾸면 수집 결과와 맞지 않는다.
    if (data_.ExecutionState().phase != StateTreeUpdatePhase::Unset) {
        const StateTreeTemplate* templ = data_.Template();
        Log::Error(LogStateTree,
                   "SetExternalDataCollector can't be called while the tree is updating ({Tree})",
                   templ != nullptr ? templ->AssetName() : StateTreeNoTemplateLabel);
        return;
    }

    collector_ = collector;
}

bool StateTreeExecutionContext::IsExternalDataReady() const noexcept {
    return externalCollection_ == ExternalCollection::Succeeded &&
           dataViewsTemplate_ == data_.Template();
}

bool StateTreeExecutionContext::ExternalDescIndex(const StateTreeExternalDataHandle& handle,
                                                  usize& index) const noexcept {
    // UE GetExternalDataPtr: 무효 handle은 콜백 검사 앞에서 빈 값이다.
    if (handle.data.source == StateTreeDataSourceType::None) {
        return false;
    }

    if (currentNode_ == nullptr) {
        platform::Fatal("StateTreeExecutionContext external data read outside of a node callback");
    }

    if (handle.data.source != StateTreeDataSourceType::ExternalData) {
        platform::Fatal("StateTreeExecutionContext external data handle is not an external data "
                        "handle");
    }

    if (!IsExternalDataReady()) {
        platform::Fatal("StateTreeExecutionContext external data read before a successful "
                        "collection");
    }

    const Span<const StateTreeDataDesc> descs = dataViewsTemplate_->ExternalDataDescs();
    if (handle.data.index >= descs.Size() || descs[handle.data.index].type != handle.type) {
        platform::Fatal("StateTreeExecutionContext external data handle does not match the tree");
    }

    index = handle.data.index;
    return true;
}

StateTreeDataView
StateTreeExecutionContext::ExternalData(const StateTreeExternalDataHandle& handle) const noexcept {
    usize index = 0;
    if (!ExternalDescIndex(handle, index)) {
        return StateTreeDataView{};
    }

    return dataViews_[dataViewsTemplate_->ContextDataDescs().Size() + index];
}

void* StateTreeExecutionContext::ExternalStructOfType(const StateTreeExternalDataHandle& handle,
                                                      TypeId type) const noexcept {
    usize index = 0;
    if (!ExternalDescIndex(handle, index)) {
        return nullptr;
    }

    // 종류는 template 서술로 본다 — 빈 선택 data에서도 계약 위반을 잡는다.
    if (dataViewsTemplate_->ExternalDataDescs()[index].kind != TypeKind::Struct ||
        handle.type != type) {
        platform::Fatal("StateTreeExecutionContext::ExternalDataAs type does not match the "
                        "external data");
    }

    return dataViews_[dataViewsTemplate_->ContextDataDescs().Size() + index].Memory();
}

ObjectHandle StateTreeExecutionContext::ExternalObject(
    const StateTreeExternalDataHandle& handle) const noexcept {
    usize index = 0;
    if (!ExternalDescIndex(handle, index)) {
        return ObjectHandle{};
    }

    if (dataViewsTemplate_->ExternalDataDescs()[index].kind == TypeKind::Struct) {
        platform::Fatal("StateTreeExecutionContext::ExternalObject used on struct external data");
    }

    return dataViews_[dataViewsTemplate_->ContextDataDescs().Size() + index].Handle();
}

bool StateTreeExecutionCore::RejectWhileCollecting() noexcept {
    if (!data_.collectingExternalData_) {
        return false;
    }

    Log::Error(LogStateTree, "State Tree ({Asset}) can't be updated while collecting external data",
               templ_->AssetName());
    return true;
}

// 6.6절. frame이 없으면(시작 frame 앞 수집은 예외) 보지 않는다 — UE는 frame마다 수집한다.
bool StateTreeExecutionCore::CollectActiveExternalData(StringView function,
                                                       bool startFrame) noexcept {
    if (!state_.hasFrame && !startFrame) {
        return true;
    }

    if (CheckContextData() && CollectExternalData()) {
        return true;
    }

    Log::Warning(LogStateTree, "{Function}: Failed to collect external data ({Tree})", function,
                 templ_->AssetName());
    return false;
}

// 6.6절 1: 부를 때마다 본다(기억하지 않는다 — SRD45).
bool StateTreeExecutionCore::CheckContextData() noexcept {
    const Span<const StateTreeDataDesc> descs = templ_->ContextDataDescs();
    for (usize index = 0; index < descs.Size(); ++index) {
        if (!StateTreeViewSatisfies(context_.ContextView(index), descs[index])) {
            Log::Error(
                LogStateTree,
                "State Tree ({Tree}) context data '{Name}' is missing or has an incompatible "
                "type",
                templ_->AssetName(), descs[index].name);
            return false;
        }
    }

    return true;
}

// 6.6절 2–6: 문맥마다 한 번 수집하고 결과(실패 포함)를 기억한다(UE CollectedExternalCache).
bool StateTreeExecutionCore::CollectExternalData() noexcept {
    using Collection = StateTreeExecutionContext::ExternalCollection;
    context_.OpenDataViews();
    if (context_.externalCollection_ != Collection::NotCollected) {
        return context_.externalCollection_ == Collection::Succeeded;
    }

    const Span<const StateTreeDataDesc> descs = templ_->ExternalDataDescs();
    if (descs.IsEmpty()) {
        context_.externalCollection_ = Collection::Succeeded;
        return true;
    }

    const Span<StateTreeDataView> out =
        context_.dataViews_.View().Slice(templ_->ContextDataDescs().Size(), descs.Size());
    for (StateTreeDataView& view : out) {
        view = StateTreeDataView{};
    }

    bool collected = true;
    if (context_.collector_ == nullptr) {
        // UE ensureMsgf 문구다. 빈 view로 이어 가 필수가 있으면 아래에서 실패한다.
        Log::Error(LogStateTree, "The StateTree asset has external data, expecting "
                                 "CollectExternalData delegate to be provided.");
    } else {
        data_.collectingExternalData_ = true;
        collected = context_.collector_->CollectExternalData(context_, *templ_, descs, out);
        data_.collectingExternalData_ = false;
    }

    for (usize index = 0; collected && index < descs.Size(); ++index) {
        collected = StateTreeViewSatisfies(out[index], descs[index]);
    }

    // UE 되돌리기(SetNum(BaseIndex)): 실패면 외부 view를 남기지 않는다.
    if (!collected) {
        for (StateTreeDataView& view : out) {
            view = StateTreeDataView{};
        }
    }

    context_.externalCollection_ = collected ? Collection::Succeeded : Collection::Failed;
    return collected;
}

} // namespace rocks
