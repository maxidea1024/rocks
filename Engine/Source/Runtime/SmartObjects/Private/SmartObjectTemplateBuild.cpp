#include "SmartObjectDefinitionCopy.h"
#include "SmartObjectsLog.h"

#include <Base/Compiler.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <PropertyBinding/PropertyBagOverrides.h>
#include <SmartObjects/SmartObjectBehaviorDefinition.generated.h>
#include <SmartObjects/SmartObjectBuildContext.h>
#include <SmartObjects/SmartObjectConditionSchema.generated.h>
#include <SmartObjects/SmartObjectDefinition.generated.h>
#include <SmartObjects/SmartObjectDefinition.h>
#include <SmartObjects/SmartObjectSlotDefinition.generated.h>
#include <SmartObjects/SmartObjectSlotEntrance.generated.h>
#include <SmartObjects/SmartObjectSlotEntrance.h>
#include <SmartObjects/SmartObjectSlotLink.generated.h>
#include <SmartObjects/SmartObjectSlotLink.h>
#include <SmartObjects/SmartObjectSlotUserCollision.generated.h>
#include <SmartObjects/SmartObjectSlotUserCollision.h>
#include <SmartObjects/SmartObjectTemplate.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagValues.h>
#include <WorldConditions/WorldConditionQuery.h>

// 정의의 검사와 실행 사본 만들기다(Docs/Design/SmartObject 3.5·3.6절).
namespace rocks {

namespace {

using IssueKind = SmartObjectDefinitionIssue::Kind;

// 에셋 id의 글자가 넉넉히 들어가는 크기다.
constexpr usize GuidTextBytes = 64;

// handle의 T를 빌려 fn(값)을 부른다. 오류: 빌리지 못함, fn의 오류.
template <class T, class Fn>
Result<void> ReadSmartObjectAsset(ObjectRegistry& assets, const ObjectAccessContext& access,
                                  ObjectHandle handle, Fn&& fn) noexcept {
    auto borrowed = assets.Resolve<T>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const T& value = *data.Value();
    return fn(value);
}

bool IsUsableEntrance(const SmartObjectSlotEntrance& entrance) noexcept {
    return entrance.offset.IsFinite() && entrance.rotation.IsFinite() &&
           math::IsFinite(entrance.trajectoryStartHeight) &&
           math::IsFinite(entrance.trajectorySlotHeight) &&
           math::IsFinite(entrance.transitionCheckRadius) &&
           (entrance.transitionCheckRadius > 0.0f || !entrance.checkTransitionTrajectory);
}

// 정의 하나의 검사다. 데이터 잘못은 모아 두고 이어 간다.
class DefinitionCheck {
public:
    DefinitionCheck(ObjectRegistry& assets, const ObjectAccessContext& access,
                    const SmartObjectDefinition& definition,
                    Array<SmartObjectDefinitionIssue>& out) noexcept
        : assets_(assets), access_(access), definition_(definition), out_(out),
          seenObjects_(out.GetAllocator()), seenIds_(out.GetAllocator()),
          links_(out.GetAllocator()) {
    }

    Result<void> Run() noexcept {
        if (auto checked = CheckParameters(); !checked) {
            return checked;
        }

        const Span<const ObjectHandle> slots = definition_.slots.View();
        if (slots.IsEmpty()) {
            if (auto added = Add(IssueKind::NoSlots); !added) {
                return added;
            }
        }

        if (slots.Size() > SmartObjectMaxSlots) {
            // 자리마다 볼 뜻이 없다.
            return Add(IssueKind::TooManySlots);
        }

        if (auto checked =
                CheckCommon(definition_.defaultBehaviors.View(), definition_.userTagFilter,
                            definition_.preconditions, SmartObjectDefinitionIssue::NoSlot);
            !checked) {
            return checked;
        }

        for (usize index = 0; index < slots.Size(); ++index) {
            if (auto checked = CheckSlot(slots[index], static_cast<uint32>(index)); !checked) {
                return checked;
            }
        }

        // 뒤의 자리로 이어질 수 있으므로 id를 모두 본 다음이다.
        for (const LinkToCheck& link : links_) {
            if (link.target == Guid{} || !seenIds_.Contains(link.target)) {
                if (auto added = Add(IssueKind::UnknownLinkedSlot, link.slot, link.item); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

private:
    struct LinkToCheck {
        Guid target;
        uint32 slot = 0;
        uint32 item = 0;
    };

    Result<void> Add(IssueKind kind, uint32 slot = SmartObjectDefinitionIssue::NoSlot,
                     uint32 item = 0) noexcept {
        return out_.TryPushBack(SmartObjectDefinitionIssue{kind, slot, item});
    }

    // 실행 사본은 World마다가 아니라 에셋마다 나누므로 World의 객체를 가리키는 값을 담지 못한다.
    Result<void> CheckParameters() noexcept {
        const Span<const PropertyBagPropertyDesc> descs = definition_.parameters.Descs();
        for (usize index = 0; index < descs.Size(); ++index) {
            bool worldObject = descs[index].valueType == PropertyBagPropertyType::Object;
            if (descs[index].valueType == PropertyBagPropertyType::Struct) {
                auto type =
                    assets_.Types().AcquireValueType(descs[index].valueTypeId, TypeKind::Struct);
                if (!type) {
                    return Result<void>::Failure(type.Error());
                }

                worldObject = type.Value().Struct().ContainsWeakReference();
            }

            if (worldObject) {
                if (auto added =
                        Add(IssueKind::UnsupportedParameter, SmartObjectDefinitionIssue::NoSlot,
                            static_cast<uint32>(index));
                    !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    // 객체와 자리에 같이 있는 칸이다.
    Result<void> CheckCommon(Span<const ObjectHandle> behaviors, const tags::TagQuery& filter,
                             const WorldConditionQuery& conditions, uint32 slot) noexcept {
        for (usize item = 0; item < behaviors.Size(); ++item) {
            if (behaviors[item].IsNull()) {
                if (auto added = Add(IssueKind::EmptyBehavior, slot, static_cast<uint32>(item));
                    !added) {
                    return added;
                }
            }
        }

        if (!tags::IsWellFormed(filter)) {
            if (auto added = Add(IssueKind::MalformedUserTagFilter, slot); !added) {
                return added;
            }
        }

        if (!conditions.conditions.IsEmpty() && definition_.conditionSchema.Handle().IsNull()) {
            return Add(IssueKind::MissingConditionSchema, slot);
        }

        return Result<void>::Success();
    }

    Result<void> CheckSlot(ObjectHandle handle, uint32 index) noexcept {
        if (handle.IsNull()) {
            return Add(IssueKind::EmptySlot, index);
        }

        auto object = seenObjects_.Add(handle);
        if (!object) {
            return Result<void>::Failure(object.Error());
        }

        if (object.Value() == InsertOutcome::AlreadyPresent) {
            return Add(IssueKind::RepeatedSlot, index);
        }

        bool opened = false;
        auto checked = ReadSmartObjectAsset<SmartObjectSlotDefinition>(
            assets_, access_, handle, [&](const SmartObjectSlotDefinition& slot) noexcept {
                opened = true;
                return CheckSlotValues(slot, index);
            });
        if (!checked && !opened) {
            // 파괴된 객체처럼 읽지 못하는 자리도 데이터의 잘못이다.
            return Add(IssueKind::UnreadableSlot, index);
        }

        return checked;
    }

    Result<void> CheckSlotValues(const SmartObjectSlotDefinition& slot, uint32 index) noexcept {
        auto id = seenIds_.Add(slot.id);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (slot.id == Guid{} || id.Value() == InsertOutcome::AlreadyPresent) {
            if (auto added = Add(IssueKind::InvalidSlotId, index); !added) {
                return added;
            }
        }

        if (!slot.offset.IsFinite() || !slot.rotation.IsFinite()) {
            if (auto added = Add(IssueKind::InvalidSlotTransform, index); !added) {
                return added;
            }
        }

        if (slot.behaviors.IsEmpty() && definition_.defaultBehaviors.IsEmpty()) {
            if (auto added = Add(IssueKind::MissingBehavior, index); !added) {
                return added;
            }
        }

        for (usize item = 0; item < slot.definitionData.Size(); ++item) {
            if (auto checked =
                    CheckSlotData(slot.definitionData[item], index, static_cast<uint32>(item));
                !checked) {
                return checked;
            }
        }

        return CheckCommon(slot.behaviors.View(), slot.userTagFilter, slot.selectionConditions,
                           index);
    }

    Result<void> CheckSlotData(const InstancedStruct<>& data, uint32 slot, uint32 item) noexcept {
        const auto* const entrance = data.GetAs<SmartObjectSlotEntrance>();
        if (entrance != nullptr && !IsUsableEntrance(*entrance)) {
            return Add(IssueKind::InvalidEntrance, slot, item);
        }

        const auto* const collision = data.GetAs<SmartObjectSlotUserCollision>();
        if (collision != nullptr && !collision->useUserCapsuleSize &&
            !collision->capsule.IsValid()) {
            return Add(IssueKind::InvalidUserCollision, slot, item);
        }

        const auto* const link = data.GetAs<SmartObjectSlotLink>();
        return link == nullptr ? Result<void>::Success()
                               : links_.TryPushBack(LinkToCheck{link->linkedSlotId, slot, item});
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    const SmartObjectDefinition& definition_;
    Array<SmartObjectDefinitionIssue>& out_;
    HashSet<ObjectHandle> seenObjects_;
    HashSet<Guid> seenIds_;
    Array<LinkToCheck> links_;
};

Result<void> CheckDefinition(ObjectRegistry& assets, const ObjectAccessContext& access,
                             ObjectHandle definition,
                             Array<SmartObjectDefinitionIssue>& out) noexcept {
    return ReadSmartObjectAsset<SmartObjectDefinition>(
        assets, access, definition, [&](const SmartObjectDefinition& data) noexcept {
            DefinitionCheck check(assets, access, data, out);
            return check.Run();
        });
}

// binding이 있으면 parameters의 값을 넣은 사본을 copy에 만들고, 실행 사본이 읽을 정의를 검사한다.
// 읽을 정의를 돌려준다.
Result<ObjectHandle> PrepareDefinition(ObjectRegistry& assets, const ObjectAccessContext& access,
                                       ObjectHandle definition, bool bound,
                                       const PropertyBag& parameters,
                                       SmartObjectDefinitionCopy& copy,
                                       Array<SmartObjectDefinitionIssue>& out) noexcept {
    using Output = Result<ObjectHandle>;
    ObjectHandle source = definition;
    if (bound) {
        if (auto made = copy.Make(definition, parameters, out); !made) {
            if (made.Error() == ErrorCode::OutOfMemory) {
                return Output::Failure(made.Error());
            }

            // 파괴된 자리가 있는 정의는 복제할 수 없다. 까닭은 원래 정의의 검사가 안다.
            const usize found = out.Size();
            auto checked = CheckDefinition(assets, access, definition, out);
            return checked && out.Size() != found ? Output::Success(definition)
                                                  : Output::Failure(made.Error());
        }

        source = copy.Definition();
    }

    auto checked = CheckDefinition(assets, access, source, out);
    return checked ? Output::Success(source) : Output::Failure(checked.Error());
}

} // namespace

// 정의 하나의 실행 사본을 만드는 동안의 상태다. 검사를 마친 정의만 받는다.
class SmartObjectTemplateBuilder {
public:
    SmartObjectTemplateBuilder(ObjectRegistry& assets, const ObjectAccessContext& access,
                               const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : assets_(assets), access_(access), dictionary_(dictionary), allocator_(allocator),
          context_(assets, access, allocator), copy_(assets, access, allocator) {
    }

    Result<SharedPtr<const SmartObjectTemplate>> Build(ObjectHandle handle,
                                                       const PropertyBag* parameters) noexcept;

private:
    using BehaviorList = Array<SmartObjectTemplate::Behavior>;

    Result<void> NameOutput(ObjectHandle handle) noexcept;
    // 매개변수 값을 정한다. bound는 binding이 있는지다.
    Result<void> SetParameters(ObjectHandle handle, const PropertyBag* parameters,
                               bool& bound) noexcept;
    // 검사를 마친, 실행 사본이 읽을 정의다.
    Result<ObjectHandle> Validate(ObjectHandle handle, bool bound) noexcept;
    void WarnUnknownTags(uint32 count) noexcept;
    Result<void> ReadTags(const tags::TagSet& source, tags::TagIdSet& out) noexcept;
    Result<void> CopyTagQuery(const tags::TagQuery& source, tags::TagQuery& out) noexcept;
    // slot은 자리 번호이고, 객체 단위의 칸이면 NoSlot이다.
    Result<void> CopyDefinitionData(const Array<InstancedStruct<>>& source,
                                    Array<InstancedStruct<>>& out, uint32 slot) noexcept;
    Result<void> AddBehaviors(Span<const ObjectHandle> handles, BehaviorList& out,
                              uint32 slot) noexcept;
    Result<void> AddBehavior(ObjectHandle handle, BehaviorList& out, uint32 slot,
                             usize item) noexcept;
    Result<SharedPtr<const WorldConditionTemplate>> MakeConditions(const WorldConditionQuery& query,
                                                                   ObjectHandle schema) noexcept;
    Result<void> AddSlot(const SmartObjectDefinition& definition, ObjectHandle handle,
                         uint32 index) noexcept;
    // 자리마다 definitionData를 형식별 목록으로 모은다. 모든 자리를 넣은 다음에 부른다.
    Result<void> ListSlotData() noexcept;
    Result<void> ListData(const InstancedStruct<>& data, const HashMap<Guid, uint16>& numbers,
                          SmartObjectTemplate::Slot& slot) noexcept;
    Result<void> FillObject(const SmartObjectDefinition& definition) noexcept;

    // 데이터의 잘못(code)이면 첫 오류로 적고 이어 가게 한다. 한 번에 모두 알리려고다(3.6절).
    // 메모리가 없으면 그대로 실패다.
    Result<void> Note(ErrorCode code) noexcept {
        if (code == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(code);
        }

        if (firstError_ == ErrorCode::None) {
            firstError_ = code;
        }

        return Result<void>::Success();
    }

    // slot의 item번째 part(형식 type)를 쓸 수 없다. 메모리가 없는 것은 데이터의 잘못이 아니므로
    // 로그 없이 실패다.
    Result<void> Report(StringView part, StringView type, uint32 slot, usize item,
                        ErrorCode code) noexcept {
        if (code == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(code);
        }

        if (slot == SmartObjectDefinitionIssue::NoSlot) {
            Log::Error(LogSmartObjects,
                       "Smart Object ({Asset}): {Part} ({Type}) can't be used: {Error} (entry "
                       "{Item})",
                       output_->Name(), part, type, ErrorCodeName(code), item);
        } else {
            Log::Error(LogSmartObjects,
                       "Smart Object ({Asset}): {Part} ({Type}) can't be used: {Error} (slot "
                       "{Slot}, entry {Item})",
                       output_->Name(), part, type, ErrorCodeName(code), slot, item);
        }

        return Note(code);
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    const tags::TagDictionary& dictionary_;
    Allocator& allocator_;
    SmartObjectBuildContext context_;
    SmartObjectDefinitionCopy copy_;
    SmartObjectTemplate* output_ = nullptr;
    ErrorCode firstError_ = ErrorCode::None;
    bool layoutFailed_ = false;
};

// 패키지의 대표 에셋은 이름이 비어 있으므로 에셋 id로 부른다.
Result<void> SmartObjectTemplateBuilder::NameOutput(ObjectHandle handle) noexcept {
    if (auto named = assets_.GetName(access_, handle, output_->name_); !named) {
        return named;
    }

    if (!output_->name_.IsEmpty()) {
        return Result<void>::Success();
    }

    return ReadSmartObjectAsset<SmartObjectDefinition>(
        assets_, access_, handle, [&](const SmartObjectDefinition& definition) noexcept {
            StringBuilder<GuidTextBytes> text(allocator_);
            if (auto formatted = text.TryAppendFormat("{}", definition.Id()); !formatted) {
                return formatted;
            }

            return output_->name_.TryAssign(text.View());
        });
}

Result<void> SmartObjectTemplateBuilder::SetParameters(ObjectHandle handle,
                                                       const PropertyBag* parameters,
                                                       bool& bound) noexcept {
    return ReadSmartObjectAsset<SmartObjectDefinition>(
        assets_, access_, handle, [&](const SmartObjectDefinition& definition) noexcept {
            bound = !definition.parameterBindings.IsEmpty();
            const PropertyBag none;
            Array<Guid> skipped(allocator_);
            auto merged = PropertyBagOverrides::Merge(parameters != nullptr ? *parameters : none,
                                                      definition.parameters, skipped, allocator_);
            if (!merged) {
                return Result<void>::Failure(merged.Error());
            }

            output_->parameters_ = Move(merged.Value());
            for (const Guid& id : skipped) {
                Log::Warning(LogSmartObjects,
                             "Smart Object ({Asset}) parameter {Id} does not match the given "
                             "values. The default value is used",
                             output_->Name(), id);
            }

            return Result<void>::Success();
        });
}

Result<ObjectHandle> SmartObjectTemplateBuilder::Validate(ObjectHandle handle,
                                                          bool bound) noexcept {
    using Output = Result<ObjectHandle>;
    Array<SmartObjectDefinitionIssue> issues(allocator_);
    auto source =
        PrepareDefinition(assets_, access_, handle, bound, output_->parameters_, copy_, issues);
    ErrorCode error = ErrorCode::None;
    for (const SmartObjectDefinitionIssue& issue : issues) {
        if (issue.slot == SmartObjectDefinitionIssue::NoSlot) {
            Log::Error(LogSmartObjects, "Smart Object ({Asset}): {Problem} (entry {Item})",
                       output_->Name(), DescribeSmartObjectIssue(issue.kind), issue.item);
        } else {
            Log::Error(
                LogSmartObjects, "Smart Object ({Asset}): {Problem} (slot {Slot}, entry {Item})",
                output_->Name(), DescribeSmartObjectIssue(issue.kind), issue.slot, issue.item);
        }

        if (error == ErrorCode::None) {
            error = issue.kind == IssueKind::TooManySlots ? ErrorCode::CapacityExceeded
                                                          : ErrorCode::InvalidArgument;
        }
    }

    // 준비하지 못했어도 그때까지 찾은 잘못은 알렸다.
    return !source || error == ErrorCode::None ? Move(source) : Output::Failure(error);
}

void SmartObjectTemplateBuilder::WarnUnknownTags(uint32 count) noexcept {
    if (count != 0) {
        Log::Warning(LogSmartObjects,
                     "Smart Object ({Asset}) uses {Count} tags that are not in the tag dictionary",
                     output_->Name(), count);
    }
}

Result<void> SmartObjectTemplateBuilder::ReadTags(const tags::TagSet& source,
                                                  tags::TagIdSet& out) noexcept {
    auto unknown = tags::TryToTagIdSet(dictionary_, source, out);
    if (!unknown) {
        return Result<void>::Failure(unknown.Error());
    }

    WarnUnknownTags(unknown.Value());
    return Result<void>::Success();
}

// 질의는 저장 값 그대로 쓴다. 사전에 없는 태그는 아무도 갖지 않은 태그라, 지운 태그로 만든
// AllTagsMatch는 아무도 통과시키지 않고 NoTagsMatch는 모두 통과시킨다. 그래서 알린다.
Result<void> SmartObjectTemplateBuilder::CopyTagQuery(const tags::TagQuery& source,
                                                      tags::TagQuery& out) noexcept {
    uint32 unknown = 0;
    for (const tags::Tag& tag : source.tags) {
        unknown += tags::Resolve(dictionary_, tag).IsValid() ? 0u : 1u;
    }

    WarnUnknownTags(unknown);
    if (auto copied = out.expressions.TryAppend(source.expressions.View()); !copied) {
        return copied;
    }

    return out.tags.TryAppend(source.tags.View());
}

Result<void> SmartObjectTemplateBuilder::CopyDefinitionData(const Array<InstancedStruct<>>& source,
                                                            Array<InstancedStruct<>>& out,
                                                            uint32 slot) noexcept {
    if (auto reserved = out.TryReserve(source.Size()); !reserved) {
        return reserved;
    }

    for (usize item = 0; item < source.Size(); ++item) {
        // 빈 칸은 뜻이 없으므로 옮기지 않는다.
        const InstancedStruct<>& value = source[item];
        if (value.IsEmpty()) {
            continue;
        }

        auto cloned = value.TryClone(allocator_);
        if (!cloned) {
            if (auto reported =
                    Report("definition data", value.Type().Name(), slot, item, cloned.Error());
                !reported) {
                return reported;
            }

            continue;
        }

        if (auto pushed = out.TryPushBack(Move(cloned.Value())); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> SmartObjectTemplateBuilder::AddBehaviors(Span<const ObjectHandle> handles,
                                                      BehaviorList& out, uint32 slot) noexcept {
    if (auto reserved = out.TryReserve(handles.Size()); !reserved) {
        return reserved;
    }

    for (usize item = 0; item < handles.Size(); ++item) {
        if (auto added = AddBehavior(handles[item], out, slot, item); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SmartObjectTemplateBuilder::AddBehavior(ObjectHandle handle, BehaviorList& out,
                                                     uint32 slot, usize item) noexcept {
    auto type = assets_.AcquireType(access_, handle);
    if (!type) {
        return Report("behavior", "unknown type", slot, item, type.Error());
    }

    SmartObjectTemplate::Behavior entry;
    entry.type = Move(type.Value());
    auto read = ReadSmartObjectAsset<SmartObjectBehaviorDefinition>(
        assets_, access_, handle, [&](const SmartObjectBehaviorDefinition& source) noexcept {
            auto made = source.CreateRuntimeBehavior(context_);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (made.Value().Get() == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            entry.behavior = Move(made.Value());
            return Result<void>::Success();
        });
    if (!read) {
        return Report("behavior", entry.type.Name(), slot, item, read.Error());
    }

    return out.TryPushBack(Move(entry));
}

Result<SharedPtr<const WorldConditionTemplate>>
SmartObjectTemplateBuilder::MakeConditions(const WorldConditionQuery& query,
                                           ObjectHandle schema) noexcept {
    SharedPtr<const WorldConditionTemplate> made;
    // 스키마를 읽거나 layout을 만들지 못한 까닭은 처음에 알렸다.
    if (query.conditions.IsEmpty() || layoutFailed_) {
        return Result<SharedPtr<const WorldConditionTemplate>>::Success(Move(made));
    }

    bool opened = false;
    auto read = ReadSmartObjectAsset<SmartObjectConditionSchema>(
        assets_, access_, schema, [&](const SmartObjectConditionSchema& data) noexcept {
            opened = true;
            // 조건이 처음 나올 때 만들고 모든 식이 나눈다.
            if (output_->conditionLayout_.Get() == nullptr) {
                auto layout = WorldConditionContextLayout::Make(assets_.Types(), data,
                                                                output_->Name(), allocator_);
                if (!layout) {
                    layoutFailed_ = true;
                    return Result<void>::Failure(layout.Error());
                }

                output_->conditionLayout_ = Move(layout.Value());
            }

            auto built =
                BuildWorldConditionTemplate(assets_, access_, query, data,
                                            output_->conditionLayout_, output_->Name(), allocator_);
            if (!built) {
                return Result<void>::Failure(built.Error());
            }

            made = Move(built.Value());
            return Result<void>::Success();
        });
    if (!read) {
        // 읽은 뒤의 잘못은 layout과 조건 식 만들기가 알렸다.
        layoutFailed_ |= !opened;
        auto noted = opened ? Note(read.Error())
                            : Report("condition schema", "unknown type",
                                     SmartObjectDefinitionIssue::NoSlot, 0, read.Error());
        if (!noted) {
            return Result<SharedPtr<const WorldConditionTemplate>>::Failure(noted.Error());
        }
    }

    return Result<SharedPtr<const WorldConditionTemplate>>::Success(Move(made));
}

Result<void> SmartObjectTemplateBuilder::AddSlot(const SmartObjectDefinition& definition,
                                                 ObjectHandle handle, uint32 index) noexcept {
    return ReadSmartObjectAsset<SmartObjectSlotDefinition>(
        assets_, access_, handle, [&](const SmartObjectSlotDefinition& source) noexcept {
            SmartObjectTemplate::Slot slot(dictionary_, allocator_);
            slot.id = source.id;
            slot.local = Transform(source.rotation.ToQuaternion(), source.offset, Vec3d::One());
            slot.enabled = source.enabled;
#if ROCKS_WITH_EDITOR_DATA
            slot.mark =
                SmartObjectTemplate::Mark{source.debugColor, source.debugShape, source.debugSize};
            // 그림만의 잘못이다. 정의는 쓸 수 있다.
            if (!math::IsFinite(source.debugSize) || source.debugSize <= 0.0f) {
                Log::Warning(LogSmartObjects,
                             "Smart object definition {Definition} slot {Slot} has debug size "
                             "{Size}; the default size is drawn",
                             output_->Name(), index, source.debugSize);
                slot.mark.size = SmartObjectSlotDefinition::DefaultDebugSize;
            }
#endif
            if (auto read = ReadTags(source.activityTags, slot.ownActivityTags); !read) {
                return read;
            }

            if (auto read = ReadTags(source.runtimeTags, slot.runtimeTags); !read) {
                return read;
            }

            // 합친 활동 태그다(3.4절). 자리에 태그를 적었는지로 정한다. 적은 태그가 모두 사전에
            // 없어도 객체의 태그를 물려받지 않는다.
            const bool combine =
                definition.activityTagsMergingPolicy == SmartObjectTagMergingPolicy::Combine;
            if (combine || source.activityTags.tags.IsEmpty()) {
                for (const tags::TagId tag : output_->activityTags_.Tags()) {
                    if (auto added = slot.activityTags.TryAdd(tag); !added) {
                        return Result<void>::Failure(added.Error());
                    }
                }
            }

            for (const tags::TagId tag : slot.ownActivityTags.Tags()) {
                if (auto added = slot.activityTags.TryAdd(tag); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }

            if (auto copied = CopyTagQuery(source.userTagFilter, slot.userTagFilter); !copied) {
                return copied;
            }

            auto conditions =
                MakeConditions(source.selectionConditions, definition.conditionSchema.Handle());
            if (!conditions) {
                return Result<void>::Failure(conditions.Error());
            }

            slot.selectionConditions = Move(conditions.Value());
            if (auto added = AddBehaviors(source.behaviors.View(), slot.behaviors, index); !added) {
                return added;
            }

            if (auto copied = CopyDefinitionData(source.definitionData, slot.definitionData, index);
                !copied) {
                return copied;
            }

            output_->localBounds_ =
                output_->localBounds_.ExpandedToInclude(source.offset - SmartObjectSlotExtent)
                    .ExpandedToInclude(source.offset + SmartObjectSlotExtent);
            return output_->slots_.TryPushBack(Move(slot));
        });
}

Result<void> SmartObjectTemplateBuilder::ListSlotData() noexcept {
    HashMap<Guid, uint16> numbers(allocator_);
    for (usize index = 0; index < output_->slots_.Size(); ++index) {
        if (auto added = numbers.Insert(output_->slots_[index].id, static_cast<uint16>(index));
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (SmartObjectTemplate::Slot& slot : output_->slots_) {
        for (const InstancedStruct<>& data : slot.definitionData) {
            if (auto listed = ListData(data, numbers, slot); !listed) {
                return listed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SmartObjectTemplateBuilder::ListData(const InstancedStruct<>& data,
                                                  const HashMap<Guid, uint16>& numbers,
                                                  SmartObjectTemplate::Slot& slot) noexcept {
    // 담긴 값은 따로 할당된 블록이라 목록이나 자리가 옮겨져도 주소가 그대로다.
    if (const auto* const entrance = data.GetAs<SmartObjectSlotEntrance>()) {
        return slot.entrances.TryPushBack(entrance);
    }

    if (const auto* const collision = data.GetAs<SmartObjectSlotUserCollision>()) {
        return slot.userCollisions.TryPushBack(collision);
    }

    const auto* const link = data.GetAs<SmartObjectSlotLink>();
    if (link == nullptr) {
        return Result<void>::Success();
    }

    // 정의에 있는 id인지는 검사가 봤다.
    SmartObjectTemplate::Link entry;
    entry.tag = tags::Resolve(dictionary_, link->tag);
    entry.slot = *numbers.Find(link->linkedSlotId);
    WarnUnknownTags(link->tag != tags::Tag{} && !entry.tag.IsValid() ? 1u : 0u);
    return slot.links.TryPushBack(entry);
}

Result<void>
SmartObjectTemplateBuilder::FillObject(const SmartObjectDefinition& definition) noexcept {
    output_->userTagsFilteringPolicy_ = definition.userTagsFilteringPolicy;
    if (auto read = ReadTags(definition.activityTags, output_->activityTags_); !read) {
        return read;
    }

    if (auto copied = CopyTagQuery(definition.userTagFilter, output_->userTagFilter_); !copied) {
        return copied;
    }

    auto conditions = MakeConditions(definition.preconditions, definition.conditionSchema.Handle());
    if (!conditions) {
        return Result<void>::Failure(conditions.Error());
    }

    output_->preconditions_ = Move(conditions.Value());
    if (auto added = AddBehaviors(definition.defaultBehaviors.View(), output_->defaultBehaviors_,
                                  SmartObjectDefinitionIssue::NoSlot);
        !added) {
        return added;
    }

    if (auto copied = CopyDefinitionData(definition.definitionData, output_->definitionData_,
                                         SmartObjectDefinitionIssue::NoSlot);
        !copied) {
        return copied;
    }

    if (auto reserved = output_->slots_.TryReserve(definition.slots.Size()); !reserved) {
        return reserved;
    }

    // 상자는 객체 원점에서 시작한다(3.5절).
    const Span<const ObjectHandle> slots = definition.slots.View();
    for (usize index = 0; index < slots.Size(); ++index) {
        if (auto added = AddSlot(definition, slots[index], static_cast<uint32>(index)); !added) {
            return added;
        }
    }

    return ListSlotData();
}

Result<SharedPtr<const SmartObjectTemplate>>
SmartObjectTemplateBuilder::Build(ObjectHandle handle, const PropertyBag* parameters) noexcept {
    using Made = Result<SharedPtr<const SmartObjectTemplate>>;
    auto made = SharedPtr<SmartObjectTemplate>::TryMake(allocator_, dictionary_, allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    output_ = made.Value().Get();
    if (auto named = NameOutput(handle); !named) {
        return Made::Failure(named.Error());
    }

    context_.definitionName_ = output_->Name();
    bool bound = false;
    if (auto set = SetParameters(handle, parameters, bound); !set) {
        return Made::Failure(set.Error());
    }

    auto source = Validate(handle, bound);
    if (!source) {
        return Made::Failure(source.Error());
    }

    auto filled = ReadSmartObjectAsset<SmartObjectDefinition>(
        assets_, access_, source.Value(),
        [&](const SmartObjectDefinition& definition) noexcept { return FillObject(definition); });
    if (!filled) {
        return Made::Failure(filled.Error());
    }

    if (firstError_ != ErrorCode::None) {
        return Made::Failure(firstError_);
    }

    return Made::Success(Move(made.Value()));
}

Result<void> ValidateSmartObjectDefinition(ObjectRegistry& assets,
                                           const ObjectAccessContext& access,
                                           ObjectHandle definition,
                                           Array<SmartObjectDefinitionIssue>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    PropertyBag parameters;
    bool bound = false;
    auto read = ReadSmartObjectAsset<SmartObjectDefinition>(
        assets, access, definition, [&](const SmartObjectDefinition& data) noexcept {
            bound = !data.parameterBindings.IsEmpty();
            auto cloned = data.parameters.TryClone(allocator);
            if (!cloned) {
                return Result<void>::Failure(cloned.Error());
            }

            parameters = Move(cloned.Value());
            return Result<void>::Success();
        });
    if (!read) {
        return read;
    }

    SmartObjectDefinitionCopy copy(assets, access, allocator);
    auto prepared = PrepareDefinition(assets, access, definition, bound, parameters, copy, out);
    return prepared ? Result<void>::Success() : Result<void>::Failure(prepared.Error());
}

Result<SharedPtr<const SmartObjectTemplate>>
BuildSmartObjectTemplate(ObjectRegistry& assets, const ObjectAccessContext& access,
                         ObjectHandle definition, const tags::TagDictionary& dictionary,
                         Allocator& allocator, const PropertyBag* parameters) noexcept {
    SmartObjectTemplateBuilder builder(assets, access, dictionary, allocator);
    return builder.Build(definition, parameters);
}

} // namespace rocks
