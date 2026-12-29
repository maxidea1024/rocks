#include <EditorFramework/Rendering/SceneViewRegistry.h>

#include "ScenePostProcessState.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/PostProcessView.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// 셸 장면 view 등록부다(Docs/Design/RocksStrata 37장 37.12절 2).
namespace rocks::editor {

SceneViewRegistry::SceneViewRegistry(Allocator& allocator) noexcept
    : entries_(allocator), order_(allocator), drawn_(allocator), postProcessStates_(allocator) {
}

SceneViewRegistry::~SceneViewRegistry() noexcept {
    if (settings_ != nullptr) {
        (void)settings_->OnSynced().Remove(settingsSynced_);
    }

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

void SceneViewRegistry::SetContentLoadingQuery(ContentLoadingQuery query, void* user) noexcept {
    contentLoading_ = query;
    contentLoadingUser_ = user;
}

Result<void> SceneViewRegistry::FollowSettings(config::ConfigContext& settings) noexcept {
    if (settings_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto handle =
        settings.OnSynced().TryAddLambda([this](const config::SyncChanges& changes) noexcept {
            if (!changes.variables.IsEmpty() || !changes.settings.IsEmpty()) {
                NotifyContentChanged();
            }
        });
    if (!handle) {
        return Result<void>::Failure(handle.Error());
    }

    settings_ = &settings;
    settingsSynced_ = handle.Value();
    return Result<void>::Success();
}

bool SceneViewRegistry::HasPostProcessChanged(World& world) noexcept {
    for (const UniquePtr<ScenePostProcessState>& state : postProcessStates_) {
        if (state->Owner() == &world) {
            return state->Update(world);
        }
    }

    Allocator& allocator = postProcessStates_.GetAllocator();
    auto made = UniquePtr<ScenePostProcessState>::TryMake(allocator, allocator, world);
    if (!made) {
        return true;
    }

    ScenePostProcessState& state = *made.Value();
    if (!postProcessStates_.TryPushBack(Move(made.Value()))) {
        return true;
    }

    return state.Update(world);
}

void SceneViewRegistry::ForgetPostProcess(const World* world) noexcept {
    for (const SlotHandle slot : order_) {
        if (entries_[slot].world == world) {
            return;
        }
    }

    for (usize index = 0; index < postProcessStates_.Size(); ++index) {
        if (postProcessStates_[index]->Owner() == world) {
            (void)postProcessStates_.TryRemoveAt(index);
            return;
        }
    }
}

void SceneViewRegistry::ApplyPostProcess(World& world, Entry& entry,
                                         render::ViewDesc& view) noexcept {
    const Result<uint32> applied = ApplyWorldPostProcessToView(
        world, order_.GetAllocator(), entry.provider->CameraPostProcessLayers(), view);
    const ErrorCode error = applied ? ErrorCode::None : applied.Error();
    if (error == entry.postProcessError) {
        return;
    }

    entry.postProcessError = error;
    if (error != ErrorCode::None) {
        Log::Error(
            LogEditorFramework,
            "Post process volumes could not be blended into a scene view ({Error}); the view "
            "draws without them",
            ErrorCodeName(error));
    }
}

uint32 SceneViewRegistry::FillViews(World& world, Span<render::ViewDesc> out) noexcept {
    if (HasPostProcessChanged(world)) {
        for (const SlotHandle slot : order_) {
            if (entries_[slot].world == &world) {
                entries_[slot].provider->OnSceneChanged();
            }
        }
    }

    // 로드 질의는 대기 중인 등록이 처음 나올 때 한 번 부른다(37.16절 STD236 — BuildFrame 안이라
    // 이번 프레임에 준비된 인스턴스가 이미 실렸다).
    bool loadingAsked = false;
    bool loading = false;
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

        ApplyPostProcess(world, entry, out[filled]);
        if (entry.awaitingContent) {
            if (!loadingAsked) {
                loadingAsked = true;
                loading = contentLoading_ != nullptr && contentLoading_(contentLoadingUser_);
            }

            // 빈 화면으로 정한 노출이 밝은 장면을 자르지 않게 노출 전 배율을 1로 둔다. Fixed인
            // 동안에는 readback이 없어 그 뒤 첫 프레임도 새 view처럼 1에서
            // 시작한다(Renderer 51.4.1절).
            out[filled].preExposureMode = render::PreExposureMode::Fixed;
            out[filled].preExposure = 1.0f;
            entry.contentCutFilled = !loading;
            if (!loading) {
                out[filled].cut = true;
            }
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
    auto* registry = static_cast<SceneViewRegistry*>(user);
    // 연결이 부르는 World는 렌더 장면 subsystem을 가진다(없거나 장면 id가 아직 비었으면 바뀜
    // 마커가 닿지 않을 뿐이다 — 빈 id는 관리용 장면이라 적지 않는다).
    auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (scene != nullptr && scene->SceneId() != render::RenderSceneId{}) {
        registry->NoteScene(world, scene->SceneId());
    }

    const uint32 filled = registry->FillViews(world, out);
    if (scene != nullptr) {
        registry->KeepUndrawnViews(world, *scene);
    }

    return filled;
}

void SceneViewRegistry::KeepUndrawnViews(const World& world, RenderSceneSubsystem& scene) noexcept {
    for (const SlotHandle slot : order_) {
        if (entries_[slot].world == &world && !IsDrawnThisFrame(slot)) {
            // 그린 적이 없는 view는 장면이 몰라 아무 일도 없다.
            scene.KeepLodView(render::ViewId{slot});
        }
    }
}

Result<void> SceneViewRegistry::DrawViewElements(const render::ViewDesc& view,
                                                 SceneViewElements& out) noexcept {
    // 이번 프레임에 채운 view만 공급자에 묻는다(다른 프레임·다른 등록의 id는 모른다).
    if (!IsDrawnThisFrame(view.id.slot)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Entry* entry = entries_.Find(view.id.slot);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return entry->provider->DrawSceneViewElements(view, out);
}

Result<void> SceneViewRegistry::CollectPicks(const render::ViewDesc& view,
                                             Array<render::EditorPickRequest>& out) noexcept {
    // 요청은 그 프레임의 view 카메라로 판정하므로 이번 프레임에 채운 view만 묻는다(42.9절 3).
    if (!IsDrawnThisFrame(view.id.slot)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Entry* entry = entries_.Find(view.id.slot);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const usize before = out.Size();
    if (auto collected = entry->provider->CollectEditorPicks(view, out); !collected) {
        // 반쯤 더한 요청을 남기지 않는다(그 view의 요청은 이번 프레임에 모두 빠진다).
        // 줄이기는 실패하지 않는다.
        (void)out.TryResize(before);
        return collected;
    }

    for (usize index = before; index < out.Size(); ++index) {
        out[index].view = view.id;
    }

    return Result<void>::Success();
}

void SceneViewRegistry::DeliverPickResult(const render::EditorPickResult& result) noexcept {
    Entry* entry = entries_.Find(result.view.slot);
    if (entry == nullptr) {
        // 결과가 오기 전에 viewport가 닫혔거나 레벨이 바뀌어 등록이 풀렸다.
        Log::Debug(LogEditorFramework,
                   "A picking result for request {Request} was dropped: its scene view is no "
                   "longer registered",
                   result.request);
        return;
    }

    entry->provider->OnEditorPickResult(result);
}

void SceneViewRegistry::NotifyPickResultLost() noexcept {
    for (const SlotHandle slot : order_) {
        entries_[slot].provider->OnEditorPickResultLost();
    }
}

Result<void> SceneViewRegistry::NotePickFrame(render::RenderSceneId scene, uint64 frame) noexcept {
    for (const SlotHandle slot : drawn_) {
        const Entry& entry = entries_[slot];
        if (!entry.sceneNoted || entry.scene != scene) {
            continue;
        }

        if (auto* subsystem = entry.world->GetSubsystem<RenderSceneSubsystem>();
            subsystem != nullptr) {
            return subsystem->NoteEditorPickFrame(frame);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void SceneViewRegistry::NoteScene(const World& world, render::RenderSceneId scene) noexcept {
    for (const SlotHandle slot : order_) {
        Entry& entry = entries_[slot];
        if (entry.world == &world) {
            entry.scene = scene;
            entry.sceneNoted = true;
        }
    }
}

void SceneViewRegistry::NotifySceneChanged(render::RenderSceneId scene) noexcept {
    for (const SlotHandle slot : order_) {
        const Entry& entry = entries_[slot];
        if (!entry.sceneNoted || entry.scene != scene || IsDrawnThisFrame(slot)) {
            continue;
        }

        entry.provider->OnSceneChanged();
    }
}

void SceneViewRegistry::NotifyViewUnsettled(render::ViewId view) noexcept {
    if (Entry* const entry = entries_.Find(view.slot)) {
        entry->provider->OnSceneChanged();
    }
}

void SceneViewRegistry::NotifyContentChanged() noexcept {
    for (const SlotHandle slot : order_) {
        entries_[slot].provider->OnSceneChanged();
    }
}

void SceneViewRegistry::NotifyWorldFrame() noexcept {
    for (const SlotHandle slot : order_) {
        entries_[slot].provider->OnWorldFrameStarting();
    }
}

bool SceneViewRegistry::IsDrawnThisFrame(SlotHandle slot) const noexcept {
    for (const SlotHandle drawn : drawn_) {
        if (drawn == slot) {
            return true;
        }
    }

    return false;
}

void SceneViewRegistry::NotifyDrawn() noexcept {
    // 알림 안에서 토큰을 놓아도 된다 — 그동안 Remove는 목록을 건드리지 않고(칸이 밀리지 않는다)
    // 빠진 등록은 Find가 거른다.
    notifying_ = true;
    for (usize index = 0; index < drawn_.Size(); ++index) {
        if (Entry* entry = entries_.Find(drawn_[index])) {
            // 내용 대기 cut이 그려졌다(37.16절 STD236 — 알림 안에서 토큰을 놓을 수 있어 먼저
            // 적는다).
            if (entry->contentCutFilled) {
                entry->contentCutFilled = false;
                entry->awaitingContent = false;
            }

            entry->provider->OnSceneViewDrawn();
        }
    }

    notifying_ = false;
    drawn_.Clear();
}

void SceneViewRegistry::DiscardFrame() noexcept {
    // 버린 프레임의 cut은 그려지지 않았다 — 대기가 남아 다음 프레임에 다시 켠다(37.16절 STD236).
    for (const SlotHandle slot : drawn_) {
        if (Entry* entry = entries_.Find(slot)) {
            entry->contentCutFilled = false;
        }
    }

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

    const Entry* removed = entries_.Find(slot);
    const World* world = removed != nullptr ? removed->world : nullptr;
    (void)entries_.TryRemove(slot);
    ForgetPostProcess(world);
}

} // namespace rocks::editor
