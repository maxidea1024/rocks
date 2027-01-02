#pragma once

#include "AssetSubobjectTestSupport.h"

#include <AssetTestFixtures/InlineObjectAssets.generated.h>
#include <AssetTestFixtures/InlineObjectAssets.h>
#include <Base/Compiler.h>
#include <Object/PropertyPath.h>

// 안쪽 객체 명령 시험의 장면이다(Docs/Design/RocksStrata/64-InlineObjects.ko.md). 안쪽 객체를 담는
// 에셋 하나를 연 문서에서 명령을 부른다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::inline_object_test {

using namespace rocks::asset_subobject_test;
using asset_fixture::InlineDamagePart;
using asset_fixture::InlineHealPart;
using asset_fixture::InlineHiddenPart;
using asset_fixture::InlineNestedPart;
using asset_fixture::InlineOwnerAsset;
using asset_fixture::InlinePart;
using asset_fixture::InlineSlot;
using asset_fixture::InlineStrongHealPart;

inline constexpr uint64 InlineOwnerId = 2970;
inline constexpr uint64 SecondInlineOwnerId = 2971;

struct InlineScene {
    explicit InlineScene(AssetEnv& env) noexcept : base(env) {
    }

    bool Start() noexcept {
        return base.Start() && Open("/Game/Inline", InlineOwnerId, document) &&
               Open("/Game/Inline2", SecondInlineOwnerId, second);
    }

    bool Open(StringView text, uint64 id, editor::AssetDocument*& out) noexcept {
        auto path = ParseLogicalPath(base.env.allocator, text);
        if (!path || !base.set->Create(path.Value(), IdOf<InlineOwnerAsset>(), FixedId(id)) ||
            !base.set->Save(FixedId(id), base.lock, EditorSaveOptions{})) {
            return false;
        }

        auto opened = base.editing->OpenDocument(FixedId(id));
        out = opened ? opened.Value() : nullptr;
        return out != nullptr;
    }

    ObjectRegistry& Registry() noexcept {
        return base.Registry();
    }

    ObjectAccessContext Access() const noexcept {
        return base.Access();
    }

    editor::TransactionHistory& History() noexcept {
        return base.History();
    }

    ObjectHandle Owner() noexcept {
        return base.Owner(InlineOwnerId);
    }

    editor::CommandHeader Header(uint64 transaction = 0) noexcept {
        editor::CommandHeader header;
        header.requestId = ++requests;
        header.document = document->Id();
        header.expectedRevision = editor::AnyRevision;
        header.transactionId = transaction;
        return header;
    }

    // steps의 자리에 type의 객체를 만든다(type이 0이면 비운다).
    editor::CommandResult Set(ObjectHandle target, Span<const PathStep> steps, TypeId type,
                              uint64 transaction = 0) noexcept {
        return base.commands.SetInlineObject(Header(transaction),
                                             Span<const ObjectHandle>(&target, 1),
                                             PropertyPath{.steps = steps}, type);
    }

    // 에셋의 최상위 필드 name에 T의 객체를 만들고 그 객체를 준다(실패하면 null).
    template <class T>
    ObjectHandle Make(StringView name) noexcept {
        const PathStep steps[] = {{FieldIdOf<InlineOwnerAsset>(name)}};
        return Set(Owner(), steps, IdOf<T>()).IsSuccess() ? Read(Owner(), steps) : ObjectHandle{};
    }

    // steps의 자리가 가리키는 객체다(없거나 읽지 못하면 null).
    ObjectHandle Read(ObjectHandle target, Span<const PathStep> steps) noexcept {
        FieldValue value(base.env.allocator);
        const bool read =
            PathRead(Registry(), Access(), target, PropertyPath{.steps = steps}, value).IsOk();
        return read ? value.reference : ObjectHandle{};
    }

    // parts 배열에 빈 원소를 더한다.
    bool AddElement() noexcept {
        return Edit(PathStep{FieldIdOf<InlineOwnerAsset>("parts")}, editor::ContainerOp::Add);
    }

    bool Edit(PathStep step, editor::ContainerOp op) noexcept {
        const ObjectHandle targets[] = {Owner()};
        return base.commands
            .EditContainer(Header(), targets, PropertyPath{.steps = Span<const PathStep>(&step, 1)},
                           op)
            .IsSuccess();
    }

    PathStep Element(uint32 index) noexcept {
        return PathStep{.fieldId = FieldIdOf<InlineOwnerAsset>("parts"),
                        .selector = PathSelector::Index,
                        .index = index};
    }

    // parts의 원소를 만들고 그 객체를 준다.
    template <class T>
    ObjectHandle MakeElement(uint32 index) noexcept {
        const PathStep step = Element(index);
        const Span<const PathStep> steps(&step, 1);
        return AddElement() && Set(Owner(), steps, IdOf<T>()).IsSuccess() ? Read(Owner(), steps)
                                                                          : ObjectHandle{};
    }

    usize ElementCount() noexcept {
        const PathStep step{FieldIdOf<InlineOwnerAsset>("parts")};
        auto count = PathCount(Registry(), Access(), Owner(),
                               PropertyPath{.steps = Span<const PathStep>(&step, 1)});
        return count ? count.Value() : 0;
    }

    template <class Fn>
    bool With(ObjectHandle object, Fn&& body) noexcept {
        return WithBorrow<InlinePart>(Registry(), object, Forward<Fn>(body));
    }

    // 기록 없이 object의 sibling이 target을 가리키게 한다(준비).
    bool Link(ObjectHandle object, ObjectHandle target) noexcept {
        return With(object, [&](InlinePart& value) noexcept {
            return Registry().SetReference(Access(), object, value.sibling, target).IsOk();
        });
    }

    int32 LevelOf(ObjectHandle object) noexcept {
        int32 level = -1;
        (void)With(object, [&](InlinePart& value) noexcept {
            level = value.level;
            return true;
        });
        return level;
    }

    bool SetLevel(ObjectHandle object, int32 level) noexcept {
        return With(object, [&](InlinePart& value) noexcept {
            value.level = level;
            return true;
        });
    }

    bool IsA(ObjectHandle object, TypeId type) noexcept {
        auto lease = Registry().AcquireType(Access(), object);
        return lease && lease.Value().Id() == type;
    }

    bool IsNamed(ObjectHandle object, StringView name) noexcept {
        auto found = Registry().FindChild(Access(), Owner(), name);
        return found && found.Value() == object;
    }

    SubobjectScene base;
    editor::AssetDocument* document = nullptr;
    editor::AssetDocument* second = nullptr;
    uint64 requests = 1000;
};

} // namespace rocks::inline_object_test

#endif
