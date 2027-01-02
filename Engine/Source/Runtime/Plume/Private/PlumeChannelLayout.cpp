#include <Plume/PlumeChannelLayout.h>

#include "PlumeLog.h"
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Plume/PlumeChannel.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

namespace {

// struct 성분을 펼칠 때의 최대 깊이다(등록표가 순환을 막지만 깊이도 묶는다).
constexpr uint32 ChannelMaxStructDepth = 16;

// 잘못된 채널이다(Error 로그와 CorruptData).
Result<SharedPtr<const PlumeChannelLayout>> ChannelInvalid(AssetId asset, StringView reason,
                                                           StringView variable) noexcept {
    Log::Error(LogPlume, "Plume channel {Channel} is invalid: {Reason} {Variable}", asset, reason,
               variable);
    return Result<SharedPtr<const PlumeChannelLayout>>::Failure(ErrorCode::CorruptData);
}

Result<void> ChannelPush(Array<PlumeChannelComponent>& components, PlumeChannelComponent component,
                         uint32 count) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        if (auto pushed = components.TryPushBack(component); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ChannelAppend(Array<PlumeChannelComponent>& components, PlumeTypeId type,
                           uint32 depth) noexcept {
    switch (type.value) {
    case PlumeTypes::Float.value:
    case PlumeTypes::Double.value:
        return ChannelPush(components, PlumeChannelComponent::Double, 1);
    case PlumeTypes::Vec2.value:
        return ChannelPush(components, PlumeChannelComponent::Double, 2);
    case PlumeTypes::Vec3.value:
    case PlumeTypes::Position.value:
        return ChannelPush(components, PlumeChannelComponent::Double, 3);
    case PlumeTypes::Vec4.value:
    case PlumeTypes::Quat.value:
        return ChannelPush(components, PlumeChannelComponent::Double, 4);
    case PlumeTypes::Color.value:
        return ChannelPush(components, PlumeChannelComponent::Float, 4);
    case PlumeTypes::Int.value:
    case PlumeTypes::Bool.value:
        return ChannelPush(components, PlumeChannelComponent::Int32, 1);
    case PlumeTypes::Id.value:
        return ChannelPush(components, PlumeChannelComponent::Int32, 2);
    case PlumeTypes::RandInfo.value:
        return ChannelPush(components, PlumeChannelComponent::Int32, 3);
    default:
        break;
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (layout->typeClass == PlumeTypeClass::Enum) {
        return ChannelPush(components, PlumeChannelComponent::Int32, 1);
    }

    if (layout->typeClass != PlumeTypeClass::Struct || depth >= ChannelMaxStructDepth) {
        // half·halfVec·matrix·객체·포트·그래프 전용(UE IsAllowedType이 빼는 것).
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PlumeStructMember& member : PlumeTypeRegistry::StructMembers(type)) {
        if (auto appended = ChannelAppend(components, member.type, depth + 1); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PlumeChannelAppendComponents(Array<PlumeChannelComponent>& components,
                                          PlumeTypeId type) noexcept {
    const usize before = components.Size();
    auto appended = ChannelAppend(components, type, 0);
    if (!appended) {
        // 줄이기는 실패하지 않는다(저장소 유지).
        static_cast<void>(components.TryResize(before));
    }

    return appended;
}

PlumeChannelLayout::PlumeChannelLayout(Allocator& allocator) noexcept : variables_(allocator) {
}

Result<SharedPtr<const PlumeChannelLayout>> PlumeChannelLayout::Make(Allocator& allocator,
                                                                     const PlumeChannel& channel,
                                                                     AssetId asset,
                                                                     NamePool& names) noexcept {
    using Out = Result<SharedPtr<const PlumeChannelLayout>>;
    auto made = SharedPtr<PlumeChannelLayout>::TryMake(allocator, allocator);
    if (!made) {
        return Out::Failure(made.Error());
    }

    PlumeChannelLayout& layout = *made.Value();
    layout.asset_ = asset;
    if (auto reserved = layout.variables_.TryReserve(channel.variables.Size()); !reserved) {
        return Out::Failure(reserved.Error());
    }

    for (const PlumeChannelVariable& stored : channel.variables) {
        if (stored.name.IsNone()) {
            return ChannelInvalid(asset, "a variable has no name", "");
        }

        auto nameText = names.Acquire(stored.name);
        if (!nameText) {
            return Out::Failure(nameText.Error());
        }

        const StringView name = nameText.Value().View();
        if (name.IsEmpty()) {
            return ChannelInvalid(asset, "a variable has no name", "");
        }

        if (layout.IndexOf(name) >= 0) {
            return ChannelInvalid(asset, "a variable name appears twice:", name);
        }

        if (stored.type.IsNone()) {
            return ChannelInvalid(asset, "a variable has no type:", name);
        }

        auto typeText = names.Acquire(stored.type);
        if (!typeText) {
            return Out::Failure(typeText.Error());
        }

        auto type = PlumeTypeRegistry::Find(typeText.Value().View());
        if (!type) {
            if (type.Error() == ErrorCode::NotFound) {
                return ChannelInvalid(asset, "a variable has an unknown type:", name);
            }

            return Out::Failure(type.Error());
        }

        auto added = layout.variables_.TryEmplaceBack(allocator);
        if (!added) {
            return Out::Failure(added.Error());
        }

        PlumeChannelLayoutVariable& variable = *added.Value();
        if (auto copied = variable.name.TryAppend(name); !copied) {
            return Out::Failure(copied.Error());
        }

        variable.type = type.Value();
        auto components = PlumeChannelAppendComponents(variable.components, variable.type);
        if (!components) {
            if (components.Error() == ErrorCode::OutOfMemory) {
                return Out::Failure(components.Error());
            }

            return ChannelInvalid(asset, "a variable type cannot be used in a channel:", name);
        }

        for (PlumeChannelComponent component : variable.components) {
            variable.elementBytes += PlumeChannelComponentBytes(component);
        }
    }

    return Out::Success(SharedPtr<const PlumeChannelLayout>(Move(made.Value())));
}

AssetId PlumeChannelLayout::Asset() const noexcept {
    return asset_;
}

Span<const PlumeChannelLayoutVariable> PlumeChannelLayout::Variables() const noexcept {
    return Span<const PlumeChannelLayoutVariable>(variables_.Data(), variables_.Size());
}

int32 PlumeChannelLayout::IndexOf(StringView name) const noexcept {
    for (usize index = 0; index < variables_.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(variables_[index].name.View(), name)) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

Result<PlumeChannelSlot> PlumeChannelLayout::Find(StringView name,
                                                  PlumeTypeId type) const noexcept {
    const int32 index = IndexOf(name);
    if (index < 0) {
        return Result<PlumeChannelSlot>::Failure(ErrorCode::NotFound);
    }

    const PlumeTypeId stored = variables_[static_cast<usize>(index)].type;
    const bool scalar = (stored == PlumeTypes::Float || stored == PlumeTypes::Double) &&
                        (type == PlumeTypes::Float || type == PlumeTypes::Double);
    if (stored != type && !scalar) {
        return Result<PlumeChannelSlot>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<PlumeChannelSlot>::Success(PlumeChannelSlot{static_cast<uint32>(index)});
}

bool PlumeChannelLayout::SameShape(const PlumeChannelLayout& other) const noexcept {
    if (variables_.Size() != other.variables_.Size()) {
        return false;
    }

    for (usize index = 0; index < variables_.Size(); ++index) {
        const PlumeChannelLayoutVariable& mine = variables_[index];
        const PlumeChannelLayoutVariable& theirs = other.variables_[index];
        if (mine.type != theirs.type || mine.components.Size() != theirs.components.Size() ||
            !EqualsIgnoringAsciiCase(mine.name.View(), theirs.name.View())) {
            return false;
        }

        for (usize component = 0; component < mine.components.Size(); ++component) {
            if (mine.components[component] != theirs.components[component]) {
                return false;
            }
        }
    }

    return true;
}

} // namespace rocks
