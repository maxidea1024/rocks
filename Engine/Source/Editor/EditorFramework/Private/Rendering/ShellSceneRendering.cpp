#include <EditorFramework/Rendering/ShellSceneRendering.h>

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/EditorViewSettings.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <Platform/Thread.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/TextureStreamingSettings.h>
#include <Renderer/RendererSettings.h>
#include <UiRender/LaneUiRenderer.h>
#include <WorldIntegration/Rendering/RenderSceneCaches.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>
#include <WorldIntegration/Rendering/SceneLoadsInFlight.h>

namespace rocks::editor {

namespace {

// 시험 장면 id다(세션은 연결이 주지 않는 값 — 37.10절 2).
constexpr render::RenderSceneId ShellTestSceneId{ShellSceneTestSession, 1, 0};
// 시험 view id다(장면 하나에 view 하나).
constexpr SlotHandle ShellTestViewSlot{0, 1};
// 시험 안개 밀도다(렌더 41.6c절 시험 장면 — Sandbox SceneLaneFog와 같다).
constexpr float ShellTestFogDensity = 2.0e-3f;

// 프레임에 실을 일이 있는가다: 장면 제거, view가 있는 packet, 바뀜이 있는 packet(37.13절 4), 지형
// grass map(Renderer 55.7절)이나 표면 물리 재질(MaterialSystem 21.6절)이나 render target
// 그리기(RenderTargetTexture 7.4절) 요청이 있는 packet(view가 없어도 그린다), 가상 텍스처의 미리
// 부르기가 있는 packet(한 번만 싣는다).
bool CarriesSceneWork(Span<const render::RendererFramePacket> packets,
                      Span<const render::RenderSceneId> removed) noexcept {
    if (!removed.IsEmpty()) {
        return true;
    }

    for (const render::RendererFramePacket& packet : packets) {
        if (!packet.views.IsEmpty() || !packet.terrainGrassMaps.IsEmpty() ||
            !packet.surfaceMaterialTraces.IsEmpty() || !packet.targetDraws.requests.IsEmpty() ||
            render::HasSceneChanges(packet.changes) || render::HasSceneRequests(packet.changes)) {
            return true;
        }
    }

    return false;
}

// source를 arena에 옮긴다(이 프레임 동안 유효하다). 오류: 할당 실패.
template <class T>
Result<Span<const T>> CopyToArena(FrameArena& arena, Span<const T> source) noexcept {
    auto copied = arena.TryNewArray<T>(source.Size());
    if (!copied) {
        return Result<Span<const T>>::Failure(copied.Error());
    }

    for (usize index = 0; index < source.Size(); ++index) {
        copied.Value()[index] = source[index];
    }

    return Result<Span<const T>>::Success(Span<const T>(copied.Value().Data(), source.Size()));
}

} // namespace

ShellSceneRendering::ShellSceneRendering(Allocator& allocator, render::RenderLane& lane,
                                         graphics::Device& device,
                                         render::SceneLaneRenderer& laneRenderer,
                                         ui::LaneUiRenderer& ui) noexcept
    : lane_(lane), device_(device), scenes_(lane, laneRenderer), ui_(ui), notices_(allocator),
      heldPicks_(allocator), targets_(allocator), views_(allocator), viewElements_(allocator),
      unsettledViews_(allocator), viewPicks_(allocator), pickResult_(allocator) {
    // 레벨 내용이 처음 준비된 프레임에 view cut을 건다(37.16절 STD236).
    views_.SetContentLoadingQuery(&ShellSceneRendering::ContentLoading, this);
}

ShellSceneRendering::~ShellSceneRendering() noexcept {
    if (connection_ != nullptr) {
        // 재료가 연결을 부수기 전에 떼야 한다(STD201 — 여기서는 포인터만 놓는다).
        Log::Error(LogEditorFramework,
                   "The shell scene rendering closed while a render scene connection was attached");
        AttachConnection(nullptr, nullptr, nullptr);
    }

    if (targets_.IsEmpty()) {
        return;
    }

    // 패널이 놓지 않은 타깃이다(STD200 — 패널은 닫힐 때 놓는다).
    Log::Warning(LogEditorFramework,
                 "{Count} scene render targets were still held when the shell scene rendering "
                 "closed",
                 targets_.Size());
    for (const ui::UiTextureId target : targets_) {
        ui_.ReleaseTexture(target);
    }

    targets_.Clear();
}

Result<ui::UiTextureId> ShellSceneRendering::CreateRenderTarget(uint32 width,
                                                                uint32 height) noexcept {
    if (width == 0 || height == 0) {
        return Result<ui::UiTextureId>::Failure(ErrorCode::InvalidArgument);
    }

    // 자리를 먼저 잡는다(만든 뒤 넣지 못해 놓치는 타깃이 없게).
    if (auto reserved = targets_.TryEnsureCapacity(targets_.Size() + 1); !reserved) {
        return Result<ui::UiTextureId>::Failure(reserved.Error());
    }

    ui::UiTextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = ui::UiTextureFormat::Rgba8Srgb;
    desc.usage = ui::UiTextureUsage::RenderTarget;
    desc.sampling = ui::UiTextureSampling::Image;
    auto created = ui_.CreateTexture(desc, Span<const uint8>());
    if (!created) {
        return created;
    }

    (void)targets_.TryPushBack(created.Value());
    return created;
}

Result<void> ShellSceneRendering::ResizeRenderTarget(ui::UiTextureId target, uint32 width,
                                                     uint32 height) noexcept {
    if (!IsOwnTarget(target) || width == 0 || height == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ui_.ResizeRenderTarget(target, width, height);
}

void ShellSceneRendering::ReleaseRenderTarget(ui::UiTextureId target) noexcept {
    for (usize index = 0; index < targets_.Size(); ++index) {
        if (targets_[index] != target) {
            continue;
        }

        ui_.ReleaseTexture(target);
        (void)targets_.TryRemoveAt(index);
        // 대기한 시험 프레임이 이 타깃을 가리키면 보내지 않는다(놓은 handle을 그리지 않게).
        if (testFramePending_ && testFrame_.target == target) {
            testFramePending_ = false;
        }

        return;
    }
}

IntVec2 ShellSceneRendering::RenderTargetSize(ui::UiTextureId target) const noexcept {
    if (!IsOwnTarget(target)) {
        return IntVec2();
    }

    auto described = ui_.DescribeTexture(target);
    return described ? IntVec2(static_cast<int32>(described.Value().width),
                               static_cast<int32>(described.Value().height))
                     : IntVec2();
}

render::RenderHandle
ShellSceneRendering::RenderTargetHandle(ui::UiTextureId target) const noexcept {
    return IsOwnTarget(target) ? ui_.HandleOf(target) : render::RenderHandle{};
}

Result<ui::UiTextureId> ShellSceneRendering::ShareTexture(render::RenderHandle handle, uint32 width,
                                                          uint32 height) noexcept {
    return ui_.RegisterExternalTexture(handle, width, height);
}

void ShellSceneRendering::ReleaseSharedTexture(ui::UiTextureId texture) noexcept {
    ui_.ReleaseTexture(texture);
}

void ShellSceneRendering::NoteTargetDrawn(ui::UiTextureId target) noexcept {
    if (IsOwnTarget(target)) {
        ui_.NoteTextureContentChanged(target);
    }
}

Result<void> ShellSceneRendering::CaptureRenderTarget(ui::UiTextureId target,
                                                      Array<uint8>& rgba) noexcept {
    if (!IsOwnTarget(target)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto capture = ui_.RequestCapture(target);
    if (!capture) {
        return Result<void>::Failure(capture.Error());
    }

    if (auto waited = ui_.WaitCapture(capture.Value()); !waited) {
        return waited;
    }

    return ui_.TakeCapture(capture.Value(), rgba);
}

void ShellSceneRendering::BeginWorldFrame() noexcept {
    views_.NotifyWorldFrame();
}

void ShellSceneRendering::Frame() noexcept {
    inFrame_ = true;
    ROCKS_ON_SCOPE_EXIT {
        inFrame_ = false;
    };
    TakeNotices();
    // picking 결과로 바뀐 선택(외곽선 표시)이 이번 프레임 packet에 실리도록 프레임을 짓기 전에
    // 넘긴다(42.9절 3).
    DeliverPickResults();
    UpdateConnection();
    SendFrame(true);
}

void ShellSceneRendering::SetAssetUpdate(AssetUpdate update, ContentQuery content) noexcept {
    assetUpdate_ = Move(update);
    contentQuery_ = Move(content);
}

ShellSceneContent ShellSceneRendering::Content() const noexcept {
    return contentQuery_.IsBound() ? contentQuery_.Execute() : ShellSceneContent::Current;
}

void ShellSceneRendering::Advance() noexcept {
    if (inFrame_) {
        Log::Error(LogEditorFramework,
                   "The shell scene rendering was asked to advance from inside a frame; the "
                   "request is ignored");
        return;
    }

    if (connection_ == nullptr) {
        return;
    }

    inFrame_ = true;
    ROCKS_ON_SCOPE_EXIT {
        inFrame_ = false;
    };
    if (assetUpdate_.IsBound()) {
        assetUpdate_.Execute();
    }

    TakeNotices();
    UpdateConnection();
    // 시험 일은 다음 Frame의 것이다.
    const bool testFrame = testFramePending_;
    const bool testRemove = testRemovePending_;
    testFramePending_ = false;
    testRemovePending_ = false;
    SendFrame(false);
    testFramePending_ = testFrame;
    testRemovePending_ = testRemove;
    const Result<void> idle = lane_.WaitFramesIdle();
    if (!idle && idle.Error() != reportedIdleError_) {
        Log::Error(LogEditorFramework,
                   "The render lane did not finish the scene frame outside the frame loop "
                   "({Error})",
                   ErrorCodeName(idle.Error()));
    }

    reportedIdleError_ = idle ? ErrorCode::None : idle.Error();
    TakeNotices();
    UpdateConnection();
    if (PendingContentCount() != 0) {
        // 파일 읽기, 쿠킹, 셰이더 컴파일은 다른 스레드가 한다. 부르는 쪽이 되풀이하므로 여기서
        // 오래 기다리지 않는다.
        platform::SleepFor(1);
    }
}

void ShellSceneRendering::StopConnection() noexcept {
    if (connection_ == nullptr) {
        return;
    }

    TakeNotices();
    DeliverPickResults();
    UpdateConnection();
    connection_->Stop();
    SendFrame(true);
    auto marker = lane_.PostMarker();
    if (!marker) {
        // lane이 이미 멈췄으면(ShuttingDown) 그 뒤로 렌더 작업이 없으므로 기다릴 것도 없다.
        if (marker.Error() == ErrorCode::ShuttingDown) {
            return;
        }

        // 표지를 게시하지 못했다. 장면을 읽는 것은 프레임이므로 낸 프레임이 끝나기를 기다린다.
        Log::Error(LogEditorFramework,
                   "The render lane could not be asked to finish the scene removal ({Error}); "
                   "waiting for its frames instead",
                   ErrorCodeName(marker.Error()));
        (void)lane_.WaitFramesIdle();
        return;
    }

    // lane이 오래 멈춰 있어도 끝까지 기다린다. 돌아온 뒤 부르는 쪽이 장면 자원을 놓는다.
    if (auto waited = lane_.WaitMarker(marker.Value()); !waited) {
        Log::Error(LogEditorFramework, "The scene removal could not be waited for ({Error})",
                   ErrorCodeName(waited.Error()));
        return;
    }

    // 제거가 끝난 자원을 놓는다.
    TakeNotices();
    UpdateConnection();
    if (const uint32 pending = connection_->PendingReleases(); pending != 0) {
        Log::Error(LogEditorFramework,
                   "{Count} scene resource(s) are still held by the renderer when the scene "
                   "connection stops",
                   pending);
    }
}

void ShellSceneRendering::SendFrame(bool withViews) noexcept {
    // 보낼 것이 없으면 프레임 slot을 잡지 않는다(STD202).
    const bool connectionWork = HasConnectionWork();
    if (!connectionWork) {
        // 연결 일이 없어진 동안의 오류는 끝난 것으로 본다(다시 나면 새로 남긴다).
        reportedConnectionError_ = ErrorCode::None;
    }

    // 새 셰이더는 프레임이 있어야 채택된다. 그릴 장면이 없어도(평면 미리보기만 보일 때) 하나
    // 보낸다. 순번을 먼저 읽으므로 그 뒤에 만든 것은 다음 프레임이 맡는다.
    const uint64 shaderRevision =
        connection_ != nullptr ? connection_->ShaderLibraryRevision() : sentShaderRevision_;
    // 창이 있으면 UI 프레임이 새 셰이더 묶음을 채택하지만, 프레임 루프 밖에서는 이 프레임뿐이다.
    const bool adoption =
        shaderRevision != sentShaderRevision_ || (!withViews && IsWaitingForShaders());
    if (!connectionWork && !testFramePending_ && !testRemovePending_ && !adoption) {
        return;
    }

    const uint64 framesBefore = framesSubmitted_;
    const Result<void> submitted = SubmitPending(connectionWork, withViews, adoption);
    if (framesSubmitted_ != framesBefore) {
        sentShaderRevision_ = shaderRevision;
    }

    testFramePending_ = false;
    testRemovePending_ = false;
    if (submitted) {
        reportedFrameError_ = ErrorCode::None;
        return;
    }

    if (submitted.Error() != reportedFrameError_) {
        reportedFrameError_ = submitted.Error();
        Log::Error(LogEditorFramework, "The shell scene frame could not be submitted ({Error})",
                   ErrorCodeName(submitted.Error()));
    }
}

void ShellSceneRendering::AttachConnection(RenderSceneConnection* connection,
                                           RenderSceneCaches* caches,
                                           TextureRenderCache* textures) noexcept {
    const bool all = connection != nullptr && caches != nullptr && textures != nullptr;
    const bool none = connection == nullptr && caches == nullptr && textures == nullptr;
    if (!all && !none) {
        Log::Error(LogEditorFramework,
                   "The render scene connection was attached without its caches; it is detached");
    }

    connection_ = all ? connection : nullptr;
    caches_ = all ? caches : nullptr;
    textures_ = all ? textures : nullptr;
    committedWorlds_ = 0;
    shadersWaiting_ = false;
    sentShaderRevision_ = 0;
    reportedConnectionError_ = ErrorCode::None;
    reportedFrameError_ = ErrorCode::None;
    // 떼면 이번 프레임 목록도 비운다(채운 공급자에 알리지 않는다).
    views_.DiscardFrame();
}

Result<void> ShellSceneRendering::SubmitTestFrame(const ShellSceneTestFrame& frame) noexcept {
    if (!IsOwnTarget(frame.target)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (testFramePending_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    testFrame_ = frame;
    testFramePending_ = true;
    return Result<void>::Success();
}

void ShellSceneRendering::RemoveTestScene() noexcept {
    // 렌더러에 들어간 적 없는 장면은 뺄 것이 없다. 대기한 시험 프레임은 보내지 않는다.
    testFramePending_ = false;
    testRemovePending_ = testSceneLive_;
}

bool ShellSceneRendering::IsOwnTarget(ui::UiTextureId target) const noexcept {
    for (const ui::UiTextureId own : targets_) {
        if (own == target) {
            return true;
        }
    }

    return false;
}

void ShellSceneRendering::TakeNotices() noexcept {
    // 통지는 큐 하나라 연결이 없어도·건너뛰는 프레임에도 모두 거둔다(UI 프레임마다
    // FrameCompleted가 쌓인다 — 37.13절 4).
    notices_.Clear();
    auto taken = lane_.Notices().TakeAll(notices_);
    if (taken) {
        reportedNoticeError_ = ErrorCode::None;
        for (const render::RenderNotice& notice : notices_) {
            if (notice.kind != render::RenderNoticeKind::ReadbackReady ||
                notice.value != render::EditorPickReadbackTag) {
                continue;
            }

            if (auto held = heldPicks_.TryPushBack(notice); !held) {
                // 답을 둘 곳이 없다. lane에 쌓이지 않게 꺼내 버린다.
                if (notice.error == ErrorCode::None) {
                    (void)lane_.TakeReadback(notice.frame);
                }

                LosePickResult(held.Error());
            }
        }

        return;
    }

    // 실패하면 큐는 그대로다(다음 프레임에 다시 거둔다 — 이번 프레임에는 나누지 않는다).
    notices_.Clear();
    if (taken.Error() != reportedNoticeError_) {
        reportedNoticeError_ = taken.Error();
        Log::Error(LogEditorFramework, "The render lane notices could not be taken ({Error})",
                   ErrorCodeName(taken.Error()));
    }
}

void ShellSceneRendering::UpdateConnection() noexcept {
    if (connection_ == nullptr) {
        return;
    }

    (void)textures_->HandleNotices(notices_.View());
    (void)caches_->HandleNotices(notices_.View());
    connection_->DeliverResults(notices_.View());
    render::TextureStreamingSettings settings = render::TextureStreamingSettingsFromCVars();
    // 편집하는 텍스처가 저절로 흐려지면 안 된다(Docs/Design/TextureStreaming 5.7.5절).
    constexpr render::TextureStreamingSettings Defaults;
    settings.mipBias = Defaults.mipBias;
    settings.groupQualityLevel = Defaults.groupQualityLevel;
    settings.groupMaxQualityLevel = Defaults.groupMaxQualityLevel;
    settings.groupMemoryTier = Defaults.groupMemoryTier;
    settings.limitToVram = Defaults.limitToVram;
    (void)textures_->Streamer().ApplySettings(settings);
    TextureStreamerInput streaming;
    streaming.viewpoints = connection_->TextureViewpoints();
    (void)textures_->Update(streaming);
    caches_->Update();
    connection_->Update();

    // mip이 바뀌어도 텍스처 handle은 그대로라 packet에는 바뀐 것이 없다. Realtime이 꺼진 viewport도
    // 선명해지게 다시 그린다.
    bool haveMipsChanged = false;
    for (const StreamedTextureChange& change : textures_->Streamer().Changes()) {
        haveMipsChanged = haveMipsChanged || change.error == ErrorCode::None;
    }

    if (haveMipsChanged) {
        views_.NotifyContentChanged();
    }

    // 셰이더 컴파일은 packet의 바뀜이 아니다. 기다리는 동안 그려서 렌더 lane이 새 묶음을 채택할
    // 프레임을 주고, 끝난 프레임에 한 번 더 그려 Realtime이 꺼진 viewport도 제 머티리얼을 보인다
    // (37.16절 STD321).
    const bool waiting = connection_->IsWaitingForMaterialShaders();
    if (waiting || shadersWaiting_) {
        views_.NotifyContentChanged();
    }

    shadersWaiting_ = waiting;

    // 가상 텍스처의 페이지는 화면을 그려야 정해진다. 자리 잡을 때까지 그 view를 다시 그린다.
    unsettledViews_.Clear();
    (void)scenes_.TakeViewsToRedraw(unsettledViews_);
    for (const render::ViewId view : unsettledViews_) {
        views_.NotifyViewUnsettled(view);
    }

    // 시각화 항목(아이콘과 편집 선)도 packet의 바뀜이 아니다. 에셋을 늦게 읽어 생긴 선이 Realtime이
    // 꺼진 viewport에도 바로 나오게, 그 장면을 이번 프레임에 다시 그린다.
    for (uint32 index = 0; index < connection_->WorldCount(); ++index) {
        RenderSceneSubsystem& scene = connection_->WorldAt(index);
        if (scene.TakeVisualizersChanged()) {
            views_.NotifySceneChanged(scene.SceneId());
        }
    }
}

void ShellSceneRendering::RedrawChangedTextures() noexcept {
    // 다 올라온 프레임에는 끝난 전송도 packet의 바뀜도 없을 수 있다. 이번 프레임에 그린 view는 이미
    // 찍은 capture로 그리므로 등록부가 건너뛴다. 굽는 중의 라이트맵을 고친 것도 packet의 바뀜이
    // 아니다.
    for (uint32 index = 0; index < connection_->WorldCount(); ++index) {
        RenderSceneSubsystem& scene = connection_->WorldAt(index);
        // 둘 다 지워야 하므로 따로 묻는다.
        const bool hasWaitEnded = scene.TakeTextureWaitEnded();
        const bool isPreviewUploaded = scene.TakeLightmapPreviewUploaded();
        if (hasWaitEnded || isPreviewUploaded) {
            views_.NotifySceneChanged(scene.SceneId());
        }
    }
}

bool ShellSceneRendering::IsWaitingForShaders() const noexcept {
    return connection_ != nullptr &&
           (!connection_->IsReady() || connection_->IsWaitingForMaterialShaders());
}

bool ShellSceneRendering::HasConnectionWork() const noexcept {
    // 준비 전에는 BuildFrame이 빈 프레임이다(기본 머티리얼·셰이더 묶음 대기 — slot을 잡지 않는다).
    if (connection_ == nullptr || !connection_->IsReady()) {
        return false;
    }

    return connection_->WorldCount() != 0 || connection_->PendingReleases() != 0 ||
           committedWorlds_ != 0 || connection_->HasReadyRefresh();
}

Result<void> ShellSceneRendering::SubmitPending(bool connectionWork, bool withViews,
                                                bool adoption) noexcept {
    auto begun = scenes_.BeginFrame();
    if (!begun) {
        return Result<void>::Failure(begun.Error());
    }

    render::LaneSceneRenderer::Frame frame = Move(begun.Value());
    FrameArena& arena = frame.Arena();
    bool built = false;
    auto fail = [&](ErrorCode error) noexcept {
        scenes_.Abandon(Move(frame));
        if (built) {
            connection_->Commit(false);
        }

        views_.DiscardFrame();
        return Result<void>::Failure(error);
    };

    const render::SceneFrameSettings settings = EditorSceneFrameSettings();
    RenderSceneFrame connectionFrame;
    if (connectionWork) {
        connection_->SetVirtualTextureTileSettings(settings.system.virtualTexture.TileSettings());
        if (auto made =
                connection_->BuildFrame(arena, withViews ? &SceneViewRegistry::ViewSource : nullptr,
                                        withViews ? &views_ : nullptr, connectionFrame);
            !made) {
            // 변경은 다음 프레임에 다시 싣는다. 대기한 시험 일은 연결 packet 없이 보낸다(조용히
            // 잃지 않게).
            connection_->Commit(false);
            views_.DiscardFrame();
            connectionFrame = RenderSceneFrame{};
            ReportConnectionError(made.Error());
            if (!testFramePending_ && !testRemovePending_ && !adoption) {
                scenes_.Abandon(Move(frame));
                return Result<void>::Success();
            }
        } else {
            built = true;
            reportedConnectionError_ = ErrorCode::None;
            RedrawChangedTextures();
        }
    }

    // 편집 view의 격자 등 편집 단순 요소를 view 공급자에게서 받아 싣는다(37.14절 2).
    auto withElements = AppendViewElements(arena, connectionFrame.packets);
    if (!withElements) {
        return fail(withElements.Error());
    }

    // 편집 view의 picking 요청을 싣는다(42.9절 3 — 그 프레임 view 카메라로 판정).
    auto withPicks = AppendViewPicks(arena, withElements.Value(), frame.FrameNumber());
    if (!withPicks) {
        return fail(withPicks.Error());
    }

    auto appended = AppendTestPacket(arena, withPicks.Value());
    if (!appended) {
        return fail(appended.Error());
    }

    const Span<const render::RendererFramePacket> packets = appended.Value();
    Span<const render::RenderSceneId> removed = connectionFrame.removedScenes;
    if (testRemovePending_) {
        auto ids = arena.TryNewArray<render::RenderSceneId>(removed.Size() + 1);
        if (!ids) {
            return fail(ids.Error());
        }

        for (usize index = 0; index < removed.Size(); ++index) {
            ids.Value()[index] = removed[index];
        }

        ids.Value()[removed.Size()] = ShellTestSceneId;
        removed = Span<const render::RenderSceneId>(ids.Value().Data(), removed.Size() + 1);
    }

    // 실을 것이 없으면(그릴 view도 바뀜도 제거도 없다 — Realtime이 꺼진 viewport만 있는 World)
    // 보내지 않는다(STD202). 셰이더를 채택할 프레임은 비어 있어도 보낸다(STD391). 빈 프레임은
    // 받아들여진 것과 같다 — Commit(true)라야 텍스처 Release 대기가 lane 마커를 받는다(실은 바뀜도
    // 요청도 없어 잃는 것이 없다).
    if (!adoption && !CarriesSceneWork(packets, removed)) {
        scenes_.Abandon(Move(frame));
        if (built) {
            connection_->Commit(true);
            committedWorlds_ = connection_->WorldCount();
        }

        views_.DiscardFrame();
        return Result<void>::Success();
    }

    // 실패하면 Submit이 slot을 버린다.
    if (auto sent = scenes_.Submit(Move(frame), packets, removed, settings); !sent) {
        if (built) {
            connection_->Commit(false);
        }

        views_.DiscardFrame();
        return sent;
    }

    ++framesSubmitted_;
    lastEditorElementLines_ = pendingEditorElementLines_;
    lastEditorElementTriangles_ = pendingEditorElementTriangles_;
    editorPicksSubmitted_ += pendingEditorPicks_;
    if (built) {
        connection_->Commit(true);
        committedWorlds_ = connection_->WorldCount();
    }

    // 렌더러는 제거 뒤 packet을 적용하므로 같은 프레임에 둘이 실리면 장면은 다시 산다.
    const bool testSent = testFramePending_;
    testSceneLive_ = testSent || (testSceneLive_ && !testRemovePending_);
    if (testSent) {
        // 시험 타깃을 그리는 창도 내용이 바뀐 것을 알아야 다시 제출한다(41.18절).
        NoteTargetDrawn(testFrame_.target);
    }

    NotifyAccepted(connectionFrame.packets);
    return Result<void>::Success();
}

Result<Span<const render::RendererFramePacket>>
ShellSceneRendering::AppendTestPacket(FrameArena& arena,
                                      Span<const render::RendererFramePacket> packets) noexcept {
    using Packets = Span<const render::RendererFramePacket>;
    if (!testFramePending_) {
        return Result<Packets>::Success(packets);
    }

    // 리사이즈하면 handle이 바뀌므로 보낼 때 다시 읽는다(STD200).
    const render::RenderHandle handle = ui_.HandleOf(testFrame_.target);
    auto described = ui_.DescribeTexture(testFrame_.target);
    if (handle.IsNull() || !described) {
        return Result<Packets>::Failure(described ? ErrorCode::StaleHandle : described.Error());
    }

    auto made = arena.TryNewArray<render::RendererFramePacket>(packets.Size() + 1);
    auto views = arena.TryNewArray<render::ViewDesc>(1);
    if (!made || !views) {
        return Result<Packets>::Failure(!made ? made.Error() : views.Error());
    }

    for (usize index = 0; index < packets.Size(); ++index) {
        made.Value()[index] = packets[index];
    }

    const IntVec2 size(static_cast<int32>(described.Value().width),
                       static_cast<int32>(described.Value().height));
    render::ViewDesc& view = views.Value()[0];
    FillEditorViewSettings(view);
    view.id = render::ViewId{ShellTestViewSlot};
    view.renderSize = size;
    view.bufferSize = size;
    view.frameIndex = static_cast<uint32>(framesSubmitted_);
    // 렌더 41.6c절 시험 view 값이다(AA·AO 없음 — 프레임마다 같은 하늘 색).
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.outputTarget = render::RenderTextureRef{handle.slot};
    view.outputTargetSize = size;
    render::RendererFramePacket& packet = made.Value()[packets.Size()];
    packet = render::RendererFramePacket{};
    packet.scene = ShellTestSceneId;
    packet.views = Span<const render::ViewDesc>(views.Value().Data(), 1);
    packet.changes.fogChanged = true;
    packet.changes.fog.present = true;
    packet.changes.fog.density[0] = ShellTestFogDensity;
    packet.changes.fog.inscatteringColor = testFrame_.fogColor;
    return Result<Packets>::Success(Packets(made.Value().Data(), packets.Size() + 1));
}

Result<Span<const render::RendererFramePacket>>
ShellSceneRendering::AppendViewElements(FrameArena& arena,
                                        Span<const render::RendererFramePacket> packets) noexcept {
    using Packets = Span<const render::RendererFramePacket>;
    using Sets = Span<const render::RenderSimpleElementSet>;
    pendingEditorElementLines_ = 0;
    pendingEditorElementTriangles_ = 0;
    render::RendererFramePacket* rewritten = nullptr;
    for (usize packetIndex = 0; packetIndex < packets.Size(); ++packetIndex) {
        const render::RendererFramePacket& packet = packets[packetIndex];
        for (const render::ViewDesc& view : packet.views) {
            if (!view.editorView) {
                continue;
            }

            viewElements_.Clear();
            if (auto drawn = views_.DrawViewElements(view, viewElements_); !drawn) {
                if (drawn.Error() != reportedViewElementsError_) {
                    reportedViewElementsError_ = drawn.Error();
                    Log::Warning(LogEditorFramework,
                                 "A viewport's editor elements were left out of the scene frame "
                                 "({Error})",
                                 ErrorCodeName(drawn.Error()));
                }

                continue;
            }

            reportedViewElementsError_ = ErrorCode::None;
            if (viewElements_.IsEmpty()) {
                continue;
            }

            // 처음 선을 낸 view에서 packet 목록을 arena에 옮겨 쓴다(연결 packet은 그대로).
            if (rewritten == nullptr) {
                auto made = arena.TryNewArray<render::RendererFramePacket>(packets.Size());
                if (!made) {
                    return Result<Packets>::Failure(made.Error());
                }

                for (usize index = 0; index < packets.Size(); ++index) {
                    made.Value()[index] = packets[index];
                }

                rewritten = made.Value().Data();
            }

            render::RendererFramePacket& target = rewritten[packetIndex];
            const Sets before = target.simpleElements;
            auto sets = arena.TryNewArray<render::RenderSimpleElementSet>(
                before.Size() + SceneViewElements::MaxSets);
            if (!sets) {
                return Result<Packets>::Failure(sets.Error());
            }

            usize count = 0;
            for (const render::RenderSimpleElementSet& set : before) {
                sets.Value()[count++] = set;
            }

            render::RenderSimpleElementSet built[SceneViewElements::MaxSets];
            const usize builtCount = viewElements_.FillSets(view.id, built);
            for (usize index = 0; index < builtCount; ++index) {
                render::RenderSimpleElementSet set = built[index];
                // 목록은 view마다 다시 쓰므로 프레임 arena로 옮긴다.
                auto lines = CopyToArena(arena, set.lines);
                auto points = CopyToArena(arena, set.points);
                auto triangles = CopyToArena(arena, set.triangles);
                if (!lines || !points || !triangles) {
                    return Result<Packets>::Failure(!lines    ? lines.Error()
                                                    : !points ? points.Error()
                                                              : triangles.Error());
                }

                set.lines = lines.Value();
                set.points = points.Value();
                set.triangles = triangles.Value();
                sets.Value()[count++] = set;
                pendingEditorElementLines_ += set.lines.Size();
                pendingEditorElementTriangles_ += set.triangles.Size();
            }

            target.simpleElements = Sets(sets.Value().Data(), count);
        }
    }

    viewElements_.Clear();
    return Result<Packets>::Success(rewritten != nullptr ? Packets(rewritten, packets.Size())
                                                         : packets);
}

Result<Span<const render::RendererFramePacket>>
ShellSceneRendering::AppendViewPicks(FrameArena& arena,
                                     Span<const render::RendererFramePacket> packets,
                                     uint64 frameNumber) noexcept {
    using Packets = Span<const render::RendererFramePacket>;
    using Picks = Span<const render::EditorPickRequest>;
    pendingEditorPicks_ = 0;
    render::RendererFramePacket* rewritten = nullptr;
    for (usize packetIndex = 0; packetIndex < packets.Size(); ++packetIndex) {
        const render::RendererFramePacket& packet = packets[packetIndex];
        viewPicks_.Clear();
        for (const render::ViewDesc& view : packet.views) {
            if (!view.editorView) {
                continue;
            }

            if (auto collected = views_.CollectPicks(view, viewPicks_); !collected) {
                if (collected.Error() != reportedViewPicksError_) {
                    reportedViewPicksError_ = collected.Error();
                    Log::Warning(LogEditorFramework,
                                 "A viewport's picking requests were left out of the scene frame "
                                 "({Error})",
                                 ErrorCodeName(collected.Error()));
                }

                continue;
            }

            reportedViewPicksError_ = ErrorCode::None;
        }

        if (viewPicks_.IsEmpty()) {
            continue;
        }

        // 처음 요청이 나온 packet에서 packet 목록을 arena에 옮겨 쓴다(앞 단계 packet은 그대로).
        if (rewritten == nullptr) {
            auto made = arena.TryNewArray<render::RendererFramePacket>(packets.Size());
            if (!made) {
                return Result<Packets>::Failure(made.Error());
            }

            for (usize index = 0; index < packets.Size(); ++index) {
                made.Value()[index] = packets[index];
            }

            rewritten = made.Value().Data();
        }

        auto copied = arena.TryNewArray<render::EditorPickRequest>(viewPicks_.Size());
        if (!copied) {
            return Result<Packets>::Failure(copied.Error());
        }

        for (usize index = 0; index < viewPicks_.Size(); ++index) {
            copied.Value()[index] = viewPicks_[index];
        }

        rewritten[packetIndex].editorPicks = Picks(copied.Value().Data(), viewPicks_.Size());
        pendingEditorPicks_ += viewPicks_.Size();
        // 결과의 편집 요소 id(모양 선·billboard — Renderer 49.8절)를 컴포넌트로 되찾고, 섹션 번호가
        // 어느 LOD의 것인지 가릴 기록이다.
        if (auto noted = views_.NotePickFrame(packet.scene, frameNumber); noted) {
            reportedPickFrameError_ = ErrorCode::None;
        } else if (noted.Error() != reportedPickFrameError_) {
            reportedPickFrameError_ = noted.Error();
            Log::Warning(LogEditorFramework,
                         "The picked frame could not be noted ({Error}); shape wires, "
                         "billboards and mesh sections are not picked by this click",
                         ErrorCodeName(noted.Error()));
        }
    }

    viewPicks_.Clear();
    return Result<Packets>::Success(rewritten != nullptr ? Packets(rewritten, packets.Size())
                                                         : packets);
}

void ShellSceneRendering::DeliverPickResults() noexcept {
    for (const render::RenderNotice& notice : heldPicks_) {
        ErrorCode failure = notice.error;
        if (failure == ErrorCode::None) {
            auto blob = lane_.TakeReadback(notice.frame);
            if (!blob) {
                failure = blob.Error();
            } else if (auto decoded =
                           render::DecodeEditorPickResult(blob.Value().View(), pickResult_);
                       !decoded) {
                failure = decoded.Error();
            }
        }

        if (failure != ErrorCode::None) {
            LosePickResult(failure);
            continue;
        }

        reportedPickResultError_ = ErrorCode::None;
        ++editorPickResultsDelivered_;
        views_.DeliverPickResult(pickResult_);
    }

    heldPicks_.Clear();
}

void ShellSceneRendering::LosePickResult(ErrorCode error) noexcept {
    // 그 결과는 잃는다 — 공급자가 기다리는 요청을 버린다(42.9절 3).
    views_.NotifyPickResultLost();
    if (error == reportedPickResultError_) {
        return;
    }

    reportedPickResultError_ = error;
    Log::Warning(LogEditorFramework,
                 "A viewport picking result was lost ({Error}); the click is ignored",
                 ErrorCodeName(error));
}

void ShellSceneRendering::NotifyAccepted(Span<const render::RendererFramePacket> packets) noexcept {
    // 바뀜을 먼저 알린다 — 등록부가 이번 프레임에 그 장면을 그린 공급자는 건너뛴다(렌더러는
    // 바뀜을 적용한 뒤 view를 그린다 — 37.13절 4). 그려짐은 채운 때의 값을 옮기므로 순서와
    // 상관없이 맞다.
    // 머티리얼 내용의 바뀜은 packet 하나에만 실리지만 그것을 쓰는 모든 장면이 달라진다.
    bool shared = false;
    for (const render::RendererFramePacket& packet : packets) {
        shared = shared || render::HasSharedContentChanges(packet.changes);
    }

    for (const render::RendererFramePacket& packet : packets) {
        if (shared || render::HasSceneChanges(packet.changes)) {
            views_.NotifySceneChanged(packet.scene);
        }
    }

    views_.NotifyDrawn();
}

bool ShellSceneRendering::ContentLoading(void* user) noexcept {
    return static_cast<const ShellSceneRendering*>(user)->IsContentLoading();
}

const MaterialRenderCache* ShellSceneRendering::Materials() const noexcept {
    return caches_ != nullptr ? &caches_->Materials() : nullptr;
}

bool ShellSceneRendering::CanRender() const noexcept {
    return connection_ != nullptr && !lane_.IsDeviceLost() &&
           !IsRenderSceneShaderFatal(connection_->ShaderReadiness());
}

Result<void> ShellSceneRendering::AcquireMaterial(AssetId material) noexcept {
    return caches_ != nullptr ? caches_->Materials().Acquire(material)
                              : Result<void>::Failure(ErrorCode::NotReady);
}

void ShellSceneRendering::ReleaseMaterial(AssetId material) noexcept {
    if (caches_ == nullptr || caches_->Materials().IsShutDown()) {
        return;
    }

    if (auto released = caches_->Materials().Release(material); !released) {
        Log::Error(LogEditorFramework, "A previewed material could not be released ({Error})",
                   ErrorCodeName(released.Error()));
    }
}

Result<void>
ShellSceneRendering::SetDraftDefaults(AssetId owner,
                                      Span<const MaterialDraftDefault> drafts) noexcept {
    return caches_ != nullptr ? caches_->Materials().SetDraftDefaults(owner, drafts)
                              : Result<void>::Failure(ErrorCode::NotReady);
}

void ShellSceneRendering::ReleaseDraftDefaults(AssetId owner) noexcept {
    if (caches_ != nullptr) {
        caches_->Materials().ReleaseDraftDefaults(owner);
    }
}

bool ShellSceneRendering::IsContentLoading() const noexcept {
    return connection_ != nullptr && (SceneLoadsInFlight(*connection_, *caches_, *textures_) ||
                                      connection_->IsWaitingForMaterialShaders());
}

uint32 ShellSceneRendering::SettlingTextures() const noexcept {
    return connection_ != nullptr ? textures_->Streamer().SettlingTextures() : 0;
}

bool ShellSceneRendering::AreTexturesSettled() const noexcept {
    if (connection_ == nullptr) {
        return true;
    }

    // 아이콘은 스트리밍하지 않으므로 streamer가 모른다. 쉬면 다 올라온 뒤 다시 그리지 못한다.
    for (uint32 index = 0; index < connection_->WorldCount(); ++index) {
        if (connection_->WorldAt(index).IsWaitingForVisualizerTextures()) {
            return false;
        }
    }

    return textures_->Streamer().IsSettled();
}

uint64 ShellSceneRendering::PendingContentCount() const noexcept {
    if (connection_ == nullptr) {
        return 0;
    }

    uint64 count = SceneLoadCount(*connection_, *caches_, *textures_);
    count += connection_->IsReady() ? 0 : 1;
    count += connection_->IsWaitingForMaterialShaders() ? 1 : 0;
    count += Content() == ShellSceneContent::Updating ? 1 : 0;
    return count;
}

void ShellSceneRendering::ReportConnectionError(ErrorCode error) noexcept {
    if (error == reportedConnectionError_) {
        return;
    }

    reportedConnectionError_ = error;
    Log::Error(LogEditorFramework,
               "The editor scene packets could not be built ({Error}); the changes are sent "
               "again next frame",
               ErrorCodeName(error));
}

} // namespace rocks::editor
