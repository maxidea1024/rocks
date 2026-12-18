#include <EditorFramework/Rendering/SceneViewRegistry.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>

// 셸 장면 view 등록부다(Docs/Design/RocksStrata 37장 37.12절 2).
namespace rocks::editor {

SceneViewRegistry::SceneViewRegistry(Allocator& allocator) noexcept
    : entries_(allocator), order_(allocator), drawn_(allocator) {
}

SceneViewRegistry::~SceneViewRegistry() noexcept {
    if (entries_.Size() != 0) {
        Log::Error(LogEditorFramework,
                   "The scene view registry was destroyed with {Count} views still registered",
                   static_cast<uint64>(entries_.Size()));
    }
}

Result<SceneViewRegistration> SceneViewRegistry::Add(World& world,
                                                     SceneViewProvider& provider) noexcept {
    for (const SlotHandle slot : order_) {
        const Entry& entry = entries_[slot];
        if (entry.world == &world && entry.provider == &provider) {
            return Result<SceneViewRegistration>::Failure(ErrorCode::AlreadyExists);
        }
    }

    // 순서 칸을 먼저 늘려 둔다(슬롯을 넣은 뒤 실패해 되돌리는 길을 없앤다).
    if (auto reserved = order_.TryReserve(order_.Size() + 1); !reserved) {
        return Result<SceneViewRegistration>::Failure(reserved.Error());
    }

    if (auto reserved = drawn_.TryReserve(order_.Size() + 1); !reserved) {
        return Result<SceneViewRegistration>::Failure(reserved.Error());
    }

    auto slot = entries_.TryAdd(Entry{.world = &world, .provider = &provider});
    if (!slot) {
        return Result<SceneViewRegistration>::Failure(slot.Error());
    }

    if (auto pushed = order_.TryPushBack(slot.Value()); !pushed) {
        (void)entries_.TryRemove(slot.Value());
        return Result<SceneViewRegistration>::Failure(pushed.Error());
    }

    return Result<SceneViewRegistration>::Success(SceneViewRegistration(*this, slot.Value()));
}

uint32 SceneViewRegistry::FillViews(World& world, Span<render::ViewDesc> out) noexcept {
    uint32 filled = 0;
    for (const SlotHandle slot : order_) {
        Entry& entry = entries_[slot];
        if (entry.world != &world) {
            continue;
        }

        if (filled >= out.Size()) {
            if (!entry.overflowReported) {
                entry.overflowReported = true;
                Log::Error(LogEditorFramework,
                           "A scene view was dropped: the world already has {Count} views",
                           static_cast<uint64>(out.Size()));
            }

            continue;
        }

        if (!entry.provider->FillSceneView(out[filled], render::ViewId{slot})) {
            continue;
        }

        ++filled;
        // 등록마다 칸을 미리 잡아 두었다(Add). 같은 프레임에 같은 World를 두 번 채우면 칸이 모자랄
        // 수 있다 — 그 view는 그려지지만 알림을 받지 못한다.
        if (auto pushed = drawn_.TryPushBack(slot); !pushed) {
            Log::Error(LogEditorFramework,
                       "A scene view will not be told that it was drawn ({Error})",
                       ErrorCodeName(pushed.Error()));
        }
    }

    return filled;
}

uint32 SceneViewRegistry::ViewSource(void* user, World& world,
                                     Span<render::ViewDesc> out) noexcept {
    return static_cast<SceneViewRegistry*>(user)->FillViews(world, out);
}

void SceneViewRegistry::NotifyDrawn() noexcept {
    // 알림 안에서 토큰을 놓아도 된다 — 그동안 Remove는 목록을 건드리지 않고(칸이 밀리지 않는다)
    // 빠진 등록은 Find가 거른다.
    notifying_ = true;
    for (usize index = 0; index < drawn_.Size(); ++index) {
        if (Entry* entry = entries_.Find(drawn_[index])) {
            entry->provider->OnSceneViewDrawn();
        }
    }

    notifying_ = false;
    drawn_.Clear();
}

void SceneViewRegistry::DiscardFrame() noexcept {
    drawn_.Clear();
}

usize SceneViewRegistry::ViewCount(const World& world) const noexcept {
    usize count = 0;
    for (const SlotHandle slot : order_) {
        if (entries_[slot].world == &world) {
            ++count;
        }
    }

    return count;
}

void SceneViewRegistry::Remove(SlotHandle slot) noexcept {
    for (usize index = 0; index < order_.Size(); ++index) {
        if (order_[index] == slot) {
            (void)order_.TryRemoveAt(index);
            break;
        }
    }

    for (usize index = 0; !notifying_ && index < drawn_.Size(); ++index) {
        if (drawn_[index] == slot) {
            (void)drawn_.TryRemoveAt(index);
            break;
        }
    }

    (void)entries_.TryRemove(slot);
}

} // namespace rocks::editor
