#include "../AiLog.h"
#include "BlackboardKeyRules.h"

#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

// blackboard 실행 사본이다(UE UBlackboardData 키 함수 — Docs/Design/AiRuntime 2.4절).
namespace rocks {

namespace {

// 로그에 쓸 에셋 이름이다(없으면 "None", 이름 없는 객체는 "(unnamed blackboard)"). 할당이
// 실패하면 빈 문자열이다(로그만 짧아진다).
class BlackboardAssetLabel {
public:
    BlackboardAssetLabel(ObjectRegistry& assets, const ObjectAccessContext& access,
                         ObjectHandle asset, Allocator& allocator) noexcept
        : text_(allocator) {
        if (asset.IsNull()) {
            (void)text_.TryAppend("None");
            return;
        }

        auto name = assets.GetName(access, asset, text_);
        if (!name || text_.IsEmpty()) {
            (void)text_.TryAppend("(unnamed blackboard)");
        }
    }

    StringView View() const noexcept {
        return text_.View();
    }

private:
    String text_;
};

// 값 배치 정렬 순서다: 정렬이 큰 것, 같으면 크기가 큰 것, 같으면 번호가 작은 것이 먼저다.
bool BlackboardValuePlacedBefore(const BlackboardLayoutKey& left, BlackboardKey leftId,
                                 const BlackboardLayoutKey& right, BlackboardKey rightId) noexcept {
    const usize leftAlignment = blackboard::ValueAlignment(left.type);
    const usize rightAlignment = blackboard::ValueAlignment(right.type);
    if (leftAlignment != rightAlignment) {
        return leftAlignment > rightAlignment;
    }

    const usize leftSize = blackboard::ValueSize(left.type);
    const usize rightSize = blackboard::ValueSize(right.type);
    if (leftSize != rightSize) {
        return leftSize > rightSize;
    }

    return leftId < rightId;
}

} // namespace

// BlackboardLayout을 채운다(BlackboardLayout의 friend — 모듈 안에서만 쓴다).
class BlackboardLayoutBuilder {
public:
    static Result<SharedPtr<const BlackboardLayout>> Build(ObjectRegistry& assets,
                                                           const ObjectAccessContext& access,
                                                           ObjectHandle blackboard,
                                                           Allocator& allocator) noexcept;

private:
    static Result<void> CollectChain(ObjectRegistry& assets, const ObjectAccessContext& access,
                                     ObjectHandle blackboard, BlackboardLayout& layout) noexcept;
    static Result<void> CopyKeys(ObjectRegistry& assets, const ObjectAccessContext& access,
                                 BlackboardLayout& layout) noexcept;
    static Result<void> CheckDuplicates(ObjectRegistry& assets, const ObjectAccessContext& access,
                                        const BlackboardLayout& layout) noexcept;
    static Result<void> PlaceValues(BlackboardLayout& layout) noexcept;
};

Result<void> BlackboardLayoutBuilder::CollectChain(ObjectRegistry& assets,
                                                   const ObjectAccessContext& access,
                                                   ObjectHandle blackboard,
                                                   BlackboardLayout& layout) noexcept {
    ObjectHandle current = blackboard;
    while (!current.IsNull()) {
        for (usize index = 0; index < layout.chain_.Size(); ++index) {
            if (layout.chain_[index] == current) {
                const BlackboardAssetLabel label(assets, access, current,
                                                 layout.keys_.GetAllocator());
                Log::Error(LogBlackboard,
                           "Blackboard asset ({Asset}) has a cycle in its parent chain",
                           label.View());
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        if (layout.chain_.Size() >= MaxBlackboardParentDepth) {
            const BlackboardAssetLabel label(assets, access, blackboard,
                                             layout.keys_.GetAllocator());
            Log::Error(
                LogBlackboard,
                "Blackboard asset ({Asset}) has more than {Limit} assets in its parent chain",
                label.View(), MaxBlackboardParentDepth);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto borrowed = assets.Resolve<BlackboardData>(access, current);
        if (!borrowed) {
            Log::Error(LogBlackboard,
                       "Blackboard asset in the parent chain can't be borrowed ({Code})",
                       ErrorCodeName(borrowed.Error()));
            return Result<void>::Failure(borrowed.Error());
        }

        auto data = borrowed.Value().Get();
        if (!data) {
            Log::Error(LogBlackboard,
                       "Blackboard asset in the parent chain can't be borrowed ({Code})",
                       ErrorCodeName(data.Error()));
            return Result<void>::Failure(data.Error());
        }

        auto pushed = layout.chain_.TryPushBack(current);
        if (!pushed) {
            return pushed;
        }

        current = data.Value()->parent.Handle();
    }

    return Result<void>::Success();
}

Result<void> BlackboardLayoutBuilder::CopyKeys(ObjectRegistry& assets,
                                               const ObjectAccessContext& access,
                                               BlackboardLayout& layout) noexcept {
    // 뿌리부터 번호를 준다(UE FirstKeyID = Parent->GetNumKeys()).
    for (usize level = layout.chain_.Size(); level-- > 0;) {
        const ObjectHandle asset = layout.chain_[level];
        auto borrowed = assets.Resolve<BlackboardData>(access, asset);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto data = borrowed.Value().Get();
        if (!data) {
            return Result<void>::Failure(data.Error());
        }

        const Array<BlackboardEntry>& entries = data.Value()->keys;
        if (layout.keys_.Size() + entries.Size() > MaxBlackboardKeys) {
            const BlackboardAssetLabel label(assets, access, layout.chain_[0],
                                             layout.keys_.GetAllocator());
            Log::Error(LogBlackboard, "Blackboard asset ({Asset}) has more than {Limit} keys",
                       label.View(), MaxBlackboardKeys);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        layout.chainFirst_[level] = static_cast<BlackboardKey>(layout.keys_.Size());
        layout.chainCount_[level] = static_cast<uint32>(entries.Size());
        auto reserved = layout.keys_.TryReserve(layout.keys_.Size() + entries.Size());
        if (!reserved) {
            return reserved;
        }

        for (const BlackboardEntry& entry : entries) {
            // Struct 값은 복사로 만들고 쓴다(2.11.1절 — copy 연산이 없는 struct는 받지 않는다).
            if (entry.keyType.kind == BlackboardKeyKind::Struct &&
                !entry.keyType.structDefault.IsEmpty() &&
                !entry.keyType.structDefault.Type().StructOps().copy) {
                const BlackboardAssetLabel label(assets, access, asset,
                                                 layout.keys_.GetAllocator());
                String keyText(layout.keys_.GetAllocator());
                (void)blackboard::AppendNameText(assets.Names(), entry.entryName, keyText);
                Log::Error(LogBlackboard,
                           "Blackboard asset ({Asset}) key ({Key}) holds struct ({Struct}) that "
                           "can't be copied",
                           label.View(), keyText.View(), entry.keyType.structDefault.Type().Name());
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            auto added = layout.keys_.TryEmplaceBack(layout.keys_.GetAllocator());
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            BlackboardLayoutKey& key = *added.Value();
            key.name = entry.entryName;
            key.instanceSynced = entry.instanceSynced;
            auto copied = key.type.TryCopyFrom(entry.keyType);
            if (!copied) {
                return copied;
            }

            layout.hasSynchronizedKeys_ = layout.hasSynchronizedKeys_ || entry.instanceSynced;
        }
    }

    return Result<void>::Success();
}

Result<void> BlackboardLayoutBuilder::CheckDuplicates(ObjectRegistry& assets,
                                                      const ObjectAccessContext& access,
                                                      const BlackboardLayout& layout) noexcept {
    // UE IsValid: 에셋 key 이름이 부모 사슬에 있으면 무효다. Rocks는 사슬의 모든 에셋을 본다.
    for (usize level = 0; level < layout.chain_.Size(); ++level) {
        const usize first = layout.chainFirst_[level];
        const usize count = layout.chainCount_[level];
        for (usize index = first; index < first + count; ++index) {
            const Name name = layout.keys_[index].name;
            for (usize parent = level + 1; parent < layout.chain_.Size(); ++parent) {
                const usize parentFirst = layout.chainFirst_[parent];
                const usize parentCount = layout.chainCount_[parent];
                for (usize other = parentFirst; other < parentFirst + parentCount; ++other) {
                    if (!(layout.keys_[other].name == name)) {
                        continue;
                    }

                    const BlackboardAssetLabel label(assets, access, layout.chain_[level],
                                                     layout.keys_.GetAllocator());
                    String keyText(layout.keys_.GetAllocator());
                    (void)blackboard::AppendNameText(assets.Names(), name, keyText);
                    Log::Error(
                        LogBlackboard,
                        "Blackboard asset ({Asset}) has duplicated key ({Key}) in parent chain!",
                        label.View(), keyText.View());
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> BlackboardLayoutBuilder::PlaceValues(BlackboardLayout& layout) noexcept {
    const usize count = layout.keys_.Size();
    Array<BlackboardKey> order(layout.keys_.GetAllocator());
    auto reserved = order.TryReserve(count);
    if (!reserved) {
        return reserved;
    }

    // 삽입 정렬이다(key 수가 작고 순서가 정해져 있다).
    for (usize index = 0; index < count; ++index) {
        const BlackboardKey id = static_cast<BlackboardKey>(index);
        usize position = order.Size();
        while (position > 0 &&
               BlackboardValuePlacedBefore(layout.keys_[id], id, layout.keys_[order[position - 1]],
                                           order[position - 1])) {
            --position;
        }

        auto inserted = order.TryInsert(id, position);
        if (!inserted) {
            return inserted;
        }
    }

    usize offset = 0;
    usize alignment = 1;
    for (const BlackboardKey id : order) {
        BlackboardLayoutKey& key = layout.keys_[id];
        const usize keyAlignment = blackboard::ValueAlignment(key.type);
        offset = (offset + keyAlignment - 1) / keyAlignment * keyAlignment;
        key.offset = static_cast<uint32>(offset);
        offset += blackboard::ValueSize(key.type);
        alignment = keyAlignment > alignment ? keyAlignment : alignment;
    }

    layout.valueBytes_ = offset;
    layout.valueAlignment_ = alignment;
    return Result<void>::Success();
}

Result<SharedPtr<const BlackboardLayout>>
BlackboardLayoutBuilder::Build(ObjectRegistry& assets, const ObjectAccessContext& access,
                               ObjectHandle blackboard, Allocator& allocator) noexcept {
    using Output = Result<SharedPtr<const BlackboardLayout>>;
    if (blackboard.IsNull()) {
        Log::Error(LogBlackboard, "Blackboard layout requested for a null blackboard asset");
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<BlackboardLayout>::TryMake(allocator, allocator);
    if (!made) {
        return Output::Failure(made.Error());
    }

    BlackboardLayout& layout = *made.Value();
    auto built = CollectChain(assets, access, blackboard, layout);
    if (built) {
        built = CopyKeys(assets, access, layout);
    }

    if (built) {
        built = CheckDuplicates(assets, access, layout);
    }

    if (built) {
        built = PlaceValues(layout);
    }

    const BlackboardAssetLabel label(assets, access, blackboard, allocator);
    if (built) {
        layout.names_ = assets.Names();
        built = layout.assetName_.TryAssign(label.View());
    }

    if (!built) {
        // UE InitializeBlackboard의 거부 로그다(원인 로그 뒤).
        Log::Error(LogBlackboard, "Blackboard asset ({Asset}) has errors and can't be used!",
                   label.View());
        return Output::Failure(built.Error());
    }

    return Output::Success(SharedPtr<const BlackboardLayout>(Move(made.Value())));
}

Result<SharedPtr<const BlackboardLayout>> BuildBlackboardLayout(ObjectRegistry& assets,
                                                                const ObjectAccessContext& access,
                                                                ObjectHandle blackboard,
                                                                Allocator& allocator) noexcept {
    return BlackboardLayoutBuilder::Build(assets, access, blackboard, allocator);
}

BlackboardKey BlackboardLayout::KeyId(Name name) const noexcept {
    if (name.IsNone()) {
        return InvalidBlackboardKey;
    }

    // 자식 에셋 key부터 사슬을 따라 찾는다(UE InternalGetKeyID(CheckParentKeys)).
    for (usize level = 0; level < chain_.Size(); ++level) {
        const usize first = chainFirst_[level];
        for (usize index = first; index < first + chainCount_[level]; ++index) {
            if (keys_[index].name == name) {
                return static_cast<BlackboardKey>(index);
            }
        }
    }

    return InvalidBlackboardKey;
}

BlackboardKey BlackboardLayout::KeyIdByText(StringView name) const noexcept {
    if (names_ == nullptr || name.IsEmpty()) {
        return InvalidBlackboardKey;
    }

    auto found = names_->TryFind(name);
    return found ? KeyId(found.Value()) : InvalidBlackboardKey;
}

Name BlackboardLayout::KeyName(BlackboardKey key) const noexcept {
    return key < keys_.Size() ? keys_[key].name : Name{};
}

const BlackboardKeyType* BlackboardLayout::KeyType(BlackboardKey key) const noexcept {
    return key < keys_.Size() ? &keys_[key].type : nullptr;
}

const BlackboardLayoutKey* BlackboardLayout::Key(BlackboardKey key) const noexcept {
    return key < keys_.Size() ? &keys_[key] : nullptr;
}

bool BlackboardLayout::IsKeyInstanceSynced(BlackboardKey key) const noexcept {
    return key < keys_.Size() && keys_[key].instanceSynced;
}

BlackboardKey BlackboardLayout::ChainFirstKey(usize index) const noexcept {
    return index < chain_.Size() ? chainFirst_[index] : InvalidBlackboardKey;
}

uint32 BlackboardLayout::ChainKeyCount(usize index) const noexcept {
    return index < chain_.Size() ? chainCount_[index] : 0;
}

bool BlackboardLayout::IsChildOf(ObjectHandle asset) const noexcept {
    for (usize index = 1; index < chain_.Size(); ++index) {
        if (chain_[index] == asset) {
            return true;
        }
    }

    return false;
}

bool BlackboardLayout::IsRelatedTo(const BlackboardLayout& other) const noexcept {
    // UE: this == other || IsChildOf(other) || other.IsChildOf(this) ||
    //     (Parent && other.Parent && Parent->IsRelatedTo(*other.Parent)) — 부모 쌍을 차례로 본다.
    usize mine = 0;
    usize theirs = 0;
    while (mine < chain_.Size() && theirs < other.chain_.Size()) {
        const ObjectHandle left = chain_[mine];
        const ObjectHandle right = other.chain_[theirs];
        if (left == right) {
            return true;
        }

        for (usize index = mine + 1; index < chain_.Size(); ++index) {
            if (chain_[index] == right) {
                return true;
            }
        }

        for (usize index = theirs + 1; index < other.chain_.Size(); ++index) {
            if (other.chain_[index] == left) {
                return true;
            }
        }

        ++mine;
        ++theirs;
    }

    return false;
}

} // namespace rocks
