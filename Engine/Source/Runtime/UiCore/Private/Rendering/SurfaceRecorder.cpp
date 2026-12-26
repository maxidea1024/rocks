#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/UiSceneExtract.h>
#include <UiCore/Rendering/ViewportSource.h>

namespace rocks::ui {

namespace {

// 보관 표면은 투명 바탕에 그린다(합성 셰이더가 미리 곱한 알파로 읽는다).
constexpr LinearColor RetainedSurfaceClear{0, 0, 0, 0};

// 버려진 대상을 다시 그린 뒤 결과를 기다리는 호출 수다. 렌더 lane은 몇 프레임 늦게 알리므로
// 처음부터 그보다 길게 두고, 그 사이 또 버려졌으면 상한까지 배로 늘린다.
constexpr uint32 DroppedTargetFirstHold = 4;
constexpr uint32 DroppedTargetLastHold = 64;

} // namespace

// post buffer 채널 묶음이다. 같은 pass(대상 또는 감싸는 보관 표면)의 같은 채널은 한 타깃을
// 공유한다.
struct SurfaceRecorder::PostBufferGroup {
    UiTextureId targets[PostBufferChannelCount]{};
    uint32 widths[PostBufferChannelCount]{};
    uint32 heights[PostBufferChannelCount]{};
};

struct SurfaceRecorder::Entry {
    Entry(Allocator& allocator, UiRenderer& owner, const SharedPtr<Element>& node) noexcept
        : renderer(owner), widget(node), list(allocator), batch(allocator) {
    }

    ~Entry() noexcept {
        if (auto node = widget.Lock()) {
            if (auto* source = node->GetWidgetSurface()) {
                for (uint32 i = 0; i < PostBufferChannelCount; ++i) {
                    if (!channels[i].IsNull() && source->GetPostBuffer(i) == channels[i]) {
                        source->SetPostBuffer(i, {});
                    }
                }

                if (!Managed().IsNull() && source->ManagedSurface() == Managed()) {
                    source->SetManagedSurface({});
                }
            }
        }

        if (!target.IsNull()) {
            renderer.ReleaseTexture(target);
        }

        if (!blurred.IsNull()) {
            renderer.ReleaseTexture(blurred);
        }

        for (UiTextureId group : postBuffers.targets) {
            if (!group.IsNull()) {
                renderer.ReleaseTexture(group);
            }
        }
    }

    UiRenderer& renderer;
    WeakPtr<Element> widget;
    WeakPtr<Element> enclosing;
    // 이 표면을 마스크에 담는 가장 가까운 조상 마스크 표면이다. 이 표면이 pass를 쌓으면 그 마스크도
    // 다시 캡처한다(마스크는 이 표면 handle을 복사해 그리므로 요소 기록만으로는 바뀜을 모른다).
    WeakPtr<Element> maskOwner;
    PaintList list;
    DrawBatch batch;
    // 이 표면이 감싸는 post buffer 묶음이다(보관 표면일 때만 쓴다).
    PostBufferGroup postBuffers;
    UiTextureId channels[PostBufferChannelCount]{};
    UiTextureId target{};
    // 흐린 결과 타깃이다(SurfaceBlurSigma가 흐림 하한보다 클 때만 — 45.6절 5항). 있으면 이것이
    // 요소에 넘기는 관리 표면이고 target은 흐리기 전 내용이다.
    UiTextureId blurred{};
    uint32 width = 0;
    uint32 height = 0;
    bool found = false;
    // NeedsCapture와 상관없이 다음 Update에서 보관 내용을 다시 캡처한다(안쪽 표면 갱신·버린 pass).
    bool forceCapture = false;

    // 요소에 넘기는 관리 표면이다.
    UiTextureId Managed() const noexcept {
        return blurred.IsNull() ? target : blurred;
    }
};

namespace {

// 표면의 타깃 화소 크기다(SurfaceBounds × SurfaceScale의 올림). 크기가 0 이하면 0을 넣고 참이다.
// 값이 유한하지 않거나 정수 범위를 넘으면 거짓이다.
bool SurfacePixelSize(const Element& element, const WidgetSurface& surface, uint32& width,
                      uint32& height) noexcept {
    const Box2<float> bounds = surface.SurfaceBounds(element.GetGeometry().size);
    const float scale = surface.SurfaceScale();
    const Vec2 size = (bounds.max - bounds.min) * scale;
    int32 x, y;
    if (!math::IsFinite(scale) || scale <= 0 || !math::TryTruncToInt32(math::Ceil(size.x), x) ||
        !math::TryTruncToInt32(math::Ceil(size.y), y)) {
        return false;
    }

    width = x > 0 ? static_cast<uint32>(x) : 0;
    height = y > 0 ? static_cast<uint32>(y) : 0;
    return true;
}

} // namespace

SurfaceRecorder::SurfaceRecorder(Allocator& allocator, UiRenderer& renderer,
                                 UiTargetBlendSpace blendSpace) noexcept
    : allocator_(allocator), renderer_(renderer), blendSpace_(blendSpace), entries_(allocator),
      order_(allocator), droppedTargetsSeen_(renderer.DroppedTargetCount()),
      droppedNextHold_(DroppedTargetFirstHold) {
}

SurfaceRecorder::~SurfaceRecorder() noexcept {
    entries_.Clear();
    if (postBuffers_) {
        for (UiTextureId target : postBuffers_->targets) {
            if (!target.IsNull()) {
                renderer_.ReleaseTexture(target);
            }
        }
    }
}

void SurfaceRecorder::SetVectorImages(VectorImageResolver* resolver) noexcept {
    vectorImages_ = resolver;
}

UiTextureId SurfaceRecorder::GetPostBuffer(uint32 channel) const noexcept {
    return postBuffers_ && channel < PostBufferChannelCount ? postBuffers_->targets[channel]
                                                            : UiTextureId{};
}

usize SurfaceRecorder::RenderTargetCount() const noexcept {
    usize count = 0;
    const auto countGroup = [&count](const PostBufferGroup& group) noexcept {
        for (UiTextureId target : group.targets) {
            count += target.IsNull() ? 0 : 1;
        }
    };
    if (postBuffers_) {
        countGroup(*postBuffers_);
    }

    for (const auto& entry : entries_) {
        count += entry->target.IsNull() ? 0 : 1;
        count += entry->blurred.IsNull() ? 0 : 1;
        countGroup(entry->postBuffers);
    }

    return count;
}

usize SurfaceRecorder::LastCaptureCount() const noexcept {
    return captures_;
}

void SurfaceRecorder::InvalidateCaptures() noexcept {
    for (const auto& entry : entries_) {
        entry->forceCapture = true;
    }
}

bool SurfaceRecorder::AdvanceDroppedHold() noexcept {
    if (droppedHold_ > 0) {
        --droppedHold_;
        return false;
    }

    if (!HasDroppedTargets()) {
        droppedNextHold_ = DroppedTargetFirstHold;
        return false;
    }

    return true;
}

bool SurfaceRecorder::AdvanceDroppedTargets() noexcept {
    if (!AdvanceDroppedHold()) {
        return false;
    }

    droppedTargetsSeen_ = renderer_.DroppedTargetCount();
    droppedHold_ = droppedNextHold_;
    droppedNextHold_ = math::Min(droppedNextHold_ * 2, DroppedTargetLastHold);
    return true;
}

bool SurfaceRecorder::HasDroppedTargets() const noexcept {
    return renderer_.DroppedTargetCount() != droppedTargetsSeen_;
}

void SurfaceRecorder::SkipCapture() noexcept {
    (void)AdvanceDroppedHold();
}

bool SurfaceRecorder::CaptureChangedContent(bool materialsChanged) noexcept {
    // 어느 표면의 pass가 버려졌는지 모르므로 모두 다시 캡처한다.
    const bool redraw = AdvanceDroppedTargets();
    if (redraw) {
        InvalidateCaptures();
    }

    const uint64 now = renderer_.TextureContentRevision();
    if (now == textureContentSeen_ && !materialsChanged) {
        return redraw;
    }

    for (const auto& entry : entries_) {
        const auto node = entry->widget.Lock();
        const WidgetSurface* surface = node ? node->GetWidgetSurface() : nullptr;
        if (!surface || surface->SurfaceKind() != WidgetSurfaceKind::RetainedContent ||
            (surface->ReplacesContent() && !surface->FollowsInnerSurfaces())) {
            continue;
        }

        for (const DrawCommand& command : entry->batch.Commands()) {
            if ((materialsChanged && !command.material.IsNull()) ||
                (!command.resource.IsNull() &&
                 renderer_.TextureContentRevision(command.resource) > textureContentSeen_)) {
                entry->forceCapture = true;
                break;
            }
        }
    }

    textureContentSeen_ = now;
    return redraw;
}

void SurfaceRecorder::AdvanceTextureContentSeen(uint64 beforeUpload) noexcept {
    if (textureContentSeen_ >= beforeUpload) {
        textureContentSeen_ = renderer_.TextureContentRevision();
    }
}

void SurfaceRecorder::ReleaseUnusedPostBuffers() noexcept {
    const auto release = [this](PostBufferGroup& group, const Element* owner) noexcept {
        uint32 used = 0;
        for (const Entry* entry : order_) {
            const auto node = entry->widget.Lock();
            const WidgetSurface* surface = node ? node->GetWidgetSurface() : nullptr;
            if (surface && surface->SurfaceKind() == WidgetSurfaceKind::PostBuffer &&
                entry->enclosing.Lock().Get() == owner) {
                used |= surface->RequestedPostBuffers();
            }
        }

        for (uint32 i = 0; i < PostBufferChannelCount; ++i) {
            if ((used & (1u << i)) == 0 && !group.targets[i].IsNull()) {
                renderer_.ReleaseTexture(group.targets[i]);
                group.targets[i] = {};
                group.widths[i] = 0;
                group.heights[i] = 0;
            }
        }
    };
    if (postBuffers_) {
        release(*postBuffers_, nullptr);
    }

    for (const auto& entry : entries_) {
        if (const auto node = entry->widget.Lock()) {
            release(entry->postBuffers, node.Get());
        }
    }
}

SurfaceRecorder::Entry* SurfaceRecorder::FindEntry(const Element* element) const noexcept {
    for (const auto& entry : entries_) {
        if (entry->widget.Lock().Get() == element) {
            return entry.Get();
        }
    }

    return nullptr;
}

void SurfaceRecorder::NotifyOuterSurfaces(const Entry& entry) noexcept {
    // order_는 자손이 먼저라 바깥 표면은 이 뒤에 갱신된다.
    if (const auto owner = entry.maskOwner.Lock()) {
        if (Entry* mask = FindEntry(owner.Get())) {
            mask->forceCapture = true;
        }
    }

    const auto outer = entry.enclosing.Lock();
    const WidgetSurface* surface = outer ? outer->GetWidgetSurface() : nullptr;
    if (surface && surface->FollowsInnerSurfaces()) {
        if (Entry* retainer = FindEntry(outer.Get())) {
            retainer->forceCapture = true;
        }
    }
}

Result<void> SurfaceRecorder::Discover(const SharedPtr<Element>& node,
                                       const SharedPtr<Element>& enclosingRetainer,
                                       const SharedPtr<Element>& maskOwner) noexcept {
    const auto visible = node->GetVisibility();
    if (visible == Visibility::Hidden || visible == Visibility::Collapsed) {
        return Result<void>::Success();
    }

    // 자손을 대신 보이는 보관 표면만 자손 표면을 묶는다. 모양 그림자 마스크처럼 자손이 창에 직접
    // 그려지는 표면 아래의 자손 표면은 바깥 묶음에 남는다(45.6절 2항).
    // 보관을 끈 표면(OffscreenLayer::SetRetainRendering)은 보통 컨테이너라 자손의 바깥 묶음을
    // 바꾸지 않는다. 마스크는 지금 표면을 원하지 않아도(보이지 않는 그림자) 주인으로 적는다:
    // 그림자를 켜는 것은 그리기 계획을 바꾸지 않아 여기로 다시 오지 않는다.
    auto* source = node->GetWidgetSurface();
    const bool content = source && source->SurfaceKind() == WidgetSurfaceKind::RetainedContent;
    const auto enclosing = content && source->ReplacesContent() && source->WantsManagedSurface()
                               ? node
                               : enclosingRetainer;
    const auto childMaskOwner = content && !source->ReplacesContent() ? node : maskOwner;
    for (const auto& child : node->ActiveChildren()) {
        if (auto result = Discover(child, enclosing, childMaskOwner); !result) {
            return result;
        }
    }

    if (!source) {
        return Result<void>::Success();
    }

    Entry* current = nullptr;
    for (const auto& entry : entries_) {
        if (entry->widget.Lock().Get() == node.Get()) {
            current = entry.Get();
            break;
        }
    }

    if (!current) {
        auto created = UniquePtr<Entry>::TryMake(allocator_, allocator_, renderer_, node);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        current = created.Value().Get();
        if (auto added = entries_.TryPushBack(Move(created.Value())); !added) {
            return added;
        }
    }

    current->found = true;
    current->enclosing = enclosingRetainer;
    current->maskOwner = maskOwner;
    return order_.TryPushBack(current);
}

Result<UiTextureId> SurfaceRecorder::PrepareTarget(UiTextureId current, uint32 currentWidth,
                                                   uint32 currentHeight, uint32 width,
                                                   uint32 height, UiTextureSampling sampling,
                                                   UiTargetBlendSpace blendSpace) noexcept {
    if (current.IsNull()) {
        return renderer_.CreateRenderTarget(width, height, sampling, blendSpace);
    }

    if (currentWidth != width || currentHeight != height) {
        if (auto resized = renderer_.ResizeRenderTarget(current, width, height); !resized) {
            return Result<UiTextureId>::Failure(resized.Error());
        }
    }

    return Result<UiTextureId>::Success(current);
}

bool SurfaceRecorder::EnclosingCaptures(const Entry& entry, uint64 frame) const noexcept {
    const auto outer = entry.enclosing.Lock();
    if (!outer) {
        return true;
    }

    const Entry* outerEntry = FindEntry(outer.Get());
    auto* surface = outer->GetWidgetSurface();
    if (!outerEntry || !surface || surface->FollowsInnerSurfaces() || outerEntry->forceCapture ||
        outerEntry->Managed().IsNull() || surface->ManagedSurface() != outerEntry->Managed()) {
        return true;
    }

    // 바깥 Update와 같은 크기 판정이다(크기가 바뀌면 다시 캡처한다).
    uint32 width = 0;
    uint32 height = 0;
    if (!SurfacePixelSize(*outer, *surface, width, height) || width != outerEntry->width ||
        height != outerEntry->height) {
        return true;
    }

    return surface->NeedsCapture(frame);
}

void SurfaceRecorder::ReleaseTarget(Entry& entry) noexcept {
    if (!entry.target.IsNull()) {
        renderer_.ReleaseTexture(entry.target);
        entry.target = {};
    }

    if (!entry.blurred.IsNull()) {
        renderer_.ReleaseTexture(entry.blurred);
        entry.blurred = {};
    }

    entry.width = 0;
    entry.height = 0;
}

Result<bool> SurfaceRecorder::Update(Entry& entry, uint64 frame, uint32 width, uint32 height,
                                     UiDrawBuffer& buffer) noexcept {
    auto node = entry.widget.Lock();
    if (!node) {
        return Result<bool>::Success(false);
    }

    auto& source = *node->GetWidgetSurface();
    const auto kind = source.SurfaceKind();
    const auto scene = source.GetViewportSource();
    const uint32 channelMask = source.RequestedPostBuffers();
    // 표면이 필요 없거나 장면 source 없는 viewport(외부 장면 텍스처도 없음)는 타깃을 놓는다.
    if ((!source.WantsManagedSurface() && channelMask == 0) ||
        (kind == WidgetSurfaceKind::Scene && !scene)) {
        for (uint32 i = 0; i < PostBufferChannelCount; ++i) {
            if (!entry.channels[i].IsNull() && source.GetPostBuffer(i) == entry.channels[i]) {
                source.SetPostBuffer(i, {});
            }

            entry.channels[i] = {};
        }

        const bool removed =
            !entry.Managed().IsNull() && source.ManagedSurface() == entry.Managed();
        if (removed) {
            source.SetManagedSurface({});
        }

        ReleaseTarget(entry);
        return Result<bool>::Success(removed);
    }

    // post buffer는 자신이 기록되는 pass(감싸는 보관 표면)와 같은 크기여야 한다.
    const auto renderArea = kind == WidgetSurfaceKind::PostBuffer ? entry.enclosing.Lock() : node;
    const WidgetSurface* areaSurface = renderArea ? renderArea->GetWidgetSurface() : nullptr;
    if (renderArea && areaSurface) {
        uint32 areaWidth = 0;
        uint32 areaHeight = 0;
        if (!SurfacePixelSize(*renderArea, *areaSurface, areaWidth, areaHeight)) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        if (areaWidth == 0 || areaHeight == 0) {
            return Result<bool>::Success(false);
        }

        width = areaWidth;
        height = areaHeight;
    }

    bool channelsChanged = false;
    if (kind == WidgetSurfaceKind::PostBuffer) {
        PostBufferGroup* group = nullptr;
        if (renderArea && channelMask) {
            for (const auto& candidate : entries_) {
                if (candidate->widget.Lock().Get() == renderArea.Get()) {
                    group = &candidate->postBuffers;
                    break;
                }
            }
        }

        if (!group && channelMask) {
            if (!postBuffers_) {
                auto made = UniquePtr<PostBufferGroup>::TryMake(allocator_);
                if (!made) {
                    return Result<bool>::Failure(made.Error());
                }

                postBuffers_ = Move(made.Value());
            }

            group = postBuffers_.Get();
        }

        for (uint32 i = 0; i < PostBufferChannelCount; ++i) {
            UiTextureId handle{};
            if ((channelMask & (1u << i)) != 0) {
                auto prepared =
                    PrepareTarget(group->targets[i], group->widths[i], group->heights[i], width,
                                  height, UiTextureSampling::Image, blendSpace_);
                if (!prepared) {
                    return Result<bool>::Failure(prepared.Error());
                }

                channelsChanged |= group->widths[i] != width || group->heights[i] != height;
                group->targets[i] = prepared.Value();
                group->widths[i] = width;
                group->heights[i] = height;
                handle = prepared.Value();
            }

            if (handle != source.GetPostBuffer(i)) {
                source.SetPostBuffer(i, handle);
                channelsChanged = true;
            }

            entry.channels[i] = handle;
        }

        if (!source.WantsManagedSurface()) {
            if (!entry.target.IsNull()) {
                source.SetManagedSurface({});
                renderer_.ReleaseTexture(entry.target);
                entry.target = {};
            }

            const bool resized = width != entry.width || height != entry.height;
            entry.width = width;
            entry.height = height;
            return Result<bool>::Success(channelsChanged || resized);
        }
    }

    const bool resize = entry.width != width || entry.height != height;
    if (kind == WidgetSurfaceKind::RetainedContent) {
        if (!resize && !entry.forceCapture && !entry.Managed().IsNull() &&
            source.ManagedSurface() == entry.Managed() && !source.NeedsCapture(frame)) {
            return Result<bool>::Success(false);
        }

        entry.list.Clear();
        entry.list.SetVectorImageResolver(vectorImages_);
        entry.list.SetFrameTime(time_);
        auto recorded = source.RecordContent(entry.list);
        if (recorded) {
            recorded = entry.batch.Build(entry.list);
        }

        if (!recorded) {
            return Result<bool>::Failure(recorded.Error());
        }

        const UiTextureSampling sampling = source.SurfaceSampling();
        auto target = PrepareTarget(entry.target, entry.width, entry.height, width, height,
                                    sampling, blendSpace_);
        if (!target) {
            return Result<bool>::Failure(target.Error());
        }

        entry.target = target.Value();
        auto added =
            buffer.AddRetainedPass(entry.target, width, height, RetainedSurfaceClear, entry.batch);
        if (!added) {
            return Result<bool>::Failure(added.Error());
        }

        // 흐림을 원하면 내용을 두 번째 타깃에 흐려 그것을 넘긴다(45.6절 5항). 하한 이하 σ는
        // 흐리지 않고 내용 타깃을 그대로 넘긴다.
        const float sigma = source.SurfaceBlurSigma();
        if (!math::IsFinite(sigma) || sigma < 0) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        if (sigma > MinUiBlurSigma) {
            auto blurred = PrepareTarget(entry.blurred, entry.width, entry.height, width, height,
                                         sampling, blendSpace_);
            if (!blurred) {
                return Result<bool>::Failure(blurred.Error());
            }

            entry.blurred = blurred.Value();
            if (auto blur = buffer.AddBlurPass(entry.target, entry.blurred, width, height, sigma);
                !blur) {
                return Result<bool>::Failure(blur.Error());
            }
        } else if (!entry.blurred.IsNull()) {
            // 요소는 아래 끝에서 내용 타깃을 받는다(그 사이 handle을 비우면 요소가 방금 한 캡처를
            // 버린다).
            renderer_.ReleaseTexture(entry.blurred);
            entry.blurred = {};
        }

        entry.forceCapture = false;
        ++captures_;
    } else {
        // 장면은 선형 값을 내고 장치가 부호화한다. 보관 표면이 아닌 나머지는 대상을 따른다.
        auto target = PrepareTarget(
            entry.target, entry.width, entry.height, width, height, UiTextureSampling::Image,
            kind == WidgetSurfaceKind::Scene ? UiTargetBlendSpace::Linear : blendSpace_);
        if (!target) {
            return Result<bool>::Failure(target.Error());
        }

        entry.target = target.Value();
        if (kind == WidgetSurfaceKind::Scene) {
            if (auto advanced = scene->Advance(frame, time_); !advanced) {
                return Result<bool>::Failure(advanced.Error());
            }

            // 감싸는 보관 표면이 이번에 캡처하지 않으면 장면 결과를 볼 곳이 없다. 장면 상태만
            // 진행하고 pass는 쌓지 않는다(옛 경로처럼 창을 다시 그리지 않는다). 새로 만들었거나
            // 크기를 바꾼 타깃은 내용이 없으므로 언제나 그린다.
            if (resize || EnclosingCaptures(entry, frame)) {
                auto extract =
                    buffer.AddScenePass(entry.target, width, height, scene->Background());
                if (!extract) {
                    return Result<bool>::Failure(extract.Error());
                }

                if (auto posted = scene->Extract(extract.Value(), {entry.target, width, height});
                    !posted) {
                    return Result<bool>::Failure(posted.Error());
                }
            }
        } else if (!channelsChanged && !resize && source.ManagedSurface() == entry.target) {
            return Result<bool>::Success(false);
        }
    }

    entry.width = width;
    entry.height = height;
    source.SetManagedSurface(entry.Managed());
    return Result<bool>::Success(true);
}

Result<bool> SurfaceRecorder::Record(const SharedPtr<Element>& root, uint64 frame, uint32 width,
                                     uint32 height, UiDrawBuffer& buffer) noexcept {
    if (!root || width == 0 || height == 0) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    captures_ = 0;
    // 표면 기록과 장면 진행은 루트가 놓인 UI의 프레임 시각을 쓴다(20.3절).
    time_ = root->FindFrameTime();
    if (root_.Lock().Get() != root.Get() || revision_ != root->PaintPlanRevision()) {
        root_ = {};
        order_.Clear();
        for (const auto& entry : entries_) {
            entry->found = false;
        }

        if (auto found = Discover(root, {}, {}); !found) {
            return Result<bool>::Failure(found.Error());
        }

        for (usize i = entries_.Size(); i > 0; --i) {
            if (!entries_[i - 1]->found) {
                (void)entries_.TryRemoveAtSwap(i - 1);
            }
        }

        root_ = root;
    }

    const bool regrouped = revision_ != root->PaintPlanRevision();
    bool changed = false;
    for (Entry* entry : order_) {
        const usize passesBefore = buffer.Passes().Size();
        auto updated = Update(*entry, frame, width, height, buffer);
        if (!updated) {
            // 호출자가 쌓인 pass를 버린다. 이번에 캡처했다고 기록한 표면도 다음에 다시 그린다.
            InvalidateCaptures();
            return updated;
        }

        // 안쪽 표면을 다시 그렸으면 그 handle을 복사해 그리는 마스크와, 안쪽 변화를 따르는 바깥
        // 보관 표면도 다시 캡처한다(45.6절 10항·53.10.3절 4항).
        if (buffer.Passes().Size() > passesBefore) {
            NotifyOuterSurfaces(*entry);
        }

        // 안쪽 표면만 변한 프레임에는 바깥 보관 표면이 다음 캡처를 마칠 때까지 대상을 다시 그릴
        // 필요가 없다.
        changed |= updated.Value() && !entry->enclosing.Lock();
    }

    // 묶음이 바뀌었을 수 있으면 아무도 쓰지 않는 post buffer 타깃을 놓는다(레이어 보관을 끄고 켜면
    // 채널이 레이어 묶음과 대상 묶음 사이를 옮겨 다닌다). 요소는 위에서 이미 새 handle을 받았다.
    if (regrouped) {
        ReleaseUnusedPostBuffers();
    }

    revision_ = root->PaintPlanRevision();
    return Result<bool>::Success(changed);
}

} // namespace rocks::ui
