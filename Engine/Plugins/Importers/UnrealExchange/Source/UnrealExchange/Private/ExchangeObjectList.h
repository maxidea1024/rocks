#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRegistry.h>

// 에셋이 가진 하위 객체의 목록(IkRig의 솔버, PoseRetarget의 step)을 임포트한 것으로 바꾼다
// (Docs/Design/UnrealExchange 25.6절). UnrealExchange 모듈 안에서만 쓴다.
namespace rocks::exchange_detail {

// 목록에 둘 객체 하나다. name은 새로 만들 때의 이름이다. 겹치면 뒤에 _1부터 붙인다.
struct ExchangeListedObject {
    TypeId type;
    StringView name;
};

// 같은 자리에 같은 종류의 객체가 있으면 그 객체를 다시 쓴다. 그래서 바뀌지 않은 에셋을 다시
// 임포트하면 파일도 같다. 남은 옛 객체는 지운다.
//
//   ExchangeObjectWriter writer{registry, access, allocator};
//   Array<ObjectHandle> steps(allocator);
//   auto placed = writer.Place(asset, &PoseRetarget::steps, wanted, steps);
//   // steps[i]는 wanted[i]의 객체다.
struct ExchangeObjectWriter {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    Allocator& allocator;

    // handle의 객체를 function(T&) -> Result<void>로 고친다.
    template <class T, class Function>
    Result<void> With(ObjectHandle handle, Function&& function) noexcept {
        auto borrowed = registry.ResolveForWrite<T>(access, handle);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? function(*value.Value()) : Result<void>::Failure(value.Error());
    }

    // owner의 목록 list를 wanted의 객체로 바꾸고 out 뒤에 그 handle을 더한다. owner 바로 안의
    // Item은 목록에 없던 것도 지운다(편집하다 목록에서만 뺀 객체가 파일에 남지 않게 한다). 오류:
    // owner가 Owner가 아니거나 쓸 수 없음, Registry 오류, OutOfMemory. 실패하면 일부만 바뀐 상태로
    // 남을 수 있다.
    template <class Owner, class Item>
    Result<void> Place(ObjectHandle owner, ObjectRefArray<Item> Owner::* list,
                       Span<const ExchangeListedObject> wanted, Array<ObjectHandle>& out) noexcept {
        Array<ObjectHandle> old(allocator);
        if (auto read = With<Owner>(owner,
                                    [&](Owner& value) noexcept -> Result<void> {
                                        return old.TryAppend((value.*list).View());
                                    });
            !read) {
            return read;
        }

        Array<ObjectHandle> kept(allocator);
        const usize first = out.Size();
        for (usize index = 0; index < wanted.Size(); ++index) {
            const bool reused = index < old.Size() && !Contains(kept.View(), old[index]) &&
                                CanReuse(owner, old[index], wanted[index].type);
            const ObjectHandle handle = reused ? old[index] : ObjectHandle{};
            if (auto pushed = out.TryPushBack(handle); !pushed) {
                return pushed;
            }

            if (reused) {
                if (auto pushed = kept.TryPushBack(handle); !pushed) {
                    return pushed;
                }
            }
        }

        // 지울 객체의 이름을 새 객체가 쓸 수 있게 먼저 떼고 지운다.
        if (auto detached = Assign(owner, list, kept.View()); !detached) {
            return detached;
        }

        Array<ObjectHandle> inners(allocator);
        if (auto collected = registry.CollectInners(access, owner, InnerOrder::Direct, inners);
            !collected) {
            return collected;
        }

        for (const ObjectHandle handle : inners) {
            if (Contains(kept.View(), handle) || !registry.Resolve<Item>(access, handle)) {
                continue;
            }

            if (auto discarded = registry.Discard(access, handle); !discarded) {
                return discarded;
            }
        }

        // 목록에 넣을 때까지 새 객체를 붙들어 둔다.
        Array<RootRef<Item>> created(allocator);
        for (usize index = 0; index < wanted.Size(); ++index) {
            if (!out[first + index].IsNull()) {
                continue;
            }

            auto made = Create<Item>(owner, wanted[index]);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            out[first + index] = made.Value().Handle();
            if (auto pushed = created.TryPushBack(Move(made.Value())); !pushed) {
                return pushed;
            }
        }

        return Assign(owner, list, out.View().Slice(first, wanted.Size()));
    }

private:
    static bool Contains(Span<const ObjectHandle> handles, ObjectHandle handle) noexcept {
        for (const ObjectHandle item : handles) {
            if (item == handle) {
                return true;
            }
        }

        return false;
    }

    // handle이 owner 안의 type 객체면 참이다.
    bool CanReuse(ObjectHandle owner, ObjectHandle handle, TypeId type) noexcept {
        auto actual = registry.AcquireType(access, handle);
        auto outer = registry.GetOuter(access, handle);
        return actual && outer && outer.Value() == owner && actual.Value().Id() == type;
    }

    template <class Item>
    Result<RootRef<Item>> Create(ObjectHandle owner, const ExchangeListedObject& wanted) noexcept {
        using Out = Result<RootRef<Item>>;
        StringBuilder<48> name(allocator);
        for (uint32 number = 0;; ++number) {
            name.Clear();
            auto made = number == 0 ? name.TryAppend(wanted.name)
                                    : name.TryAppendFormat("{}_{}", wanted.name, number);
            if (!made) {
                return Out::Failure(made.Error());
            }

            auto taken = registry.IsNameTaken(access, owner, name.View());
            if (!taken) {
                return Out::Failure(taken.Error());
            }

            if (!taken.Value()) {
                return registry.NewObject<Item>(access, wanted.type, owner, name.View());
            }
        }
    }

    template <class Owner, class Item>
    Result<void> Assign(ObjectHandle owner, ObjectRefArray<Item> Owner::* list,
                        Span<const ObjectHandle> handles) noexcept {
        return With<Owner>(owner, [&](Owner& value) noexcept -> Result<void> {
            return registry.AssignReferences(access, owner, value.*list, handles);
        });
    }
};

} // namespace rocks::exchange_detail
