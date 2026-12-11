#include "UserWidgetAnimationSet.h"
#include <Core/Diagnostics/Log.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetAnimation{"UiWidget.Animation"};

// brush에서 파라미터 slot을 찾고 종류를 검사한다(Scalar 채널은 Scalar, Vector 채널은 Vector).
Result<uint32> FindMaterialSlot(const MaterialBrush& brush, Name parameter, bool vector) noexcept {
    auto slot = brush.FindSlot(parameter);
    if (!slot) {
        return slot;
    }

    auto type = brush.Instance().SlotType(slot.Value());
    if (!type) {
        return Result<uint32>::Failure(type.Error());
    }

    const auto expected =
        vector ? material::MaterialParameterType::Vector : material::MaterialParameterType::Scalar;
    if (type.Value() != expected) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    return slot;
}

float& Component(WidgetTransform& transform, float& opacity,
                 WidgetAnimationChannel channel) noexcept {
    switch (channel) {
    case WidgetAnimationChannel::TranslationX:
        return transform.translation.x;
    case WidgetAnimationChannel::TranslationY:
        return transform.translation.y;
    case WidgetAnimationChannel::ScaleX:
        return transform.scale.x;
    case WidgetAnimationChannel::ScaleY:
        return transform.scale.y;
    case WidgetAnimationChannel::ShearX:
        return transform.shear.x;
    case WidgetAnimationChannel::ShearY:
        return transform.shear.y;
    case WidgetAnimationChannel::Angle:
        return transform.angle;
    case WidgetAnimationChannel::Opacity:
        return opacity;
    // 머티리얼 채널은 변환 칸이 없다(부르는 쪽이 IsMaterialChannel로 거른다).
    case WidgetAnimationChannel::MaterialScalar:
    case WidgetAnimationChannel::MaterialVectorR:
    case WidgetAnimationChannel::MaterialVectorG:
    case WidgetAnimationChannel::MaterialVectorB:
    case WidgetAnimationChannel::MaterialVectorA:
        return opacity;
    }

    return opacity;
}

} // namespace

UserWidgetAnimation::UserWidgetAnimation(Allocator& allocator) noexcept
    : targets_(allocator), channels_(allocator), materials_(allocator) {
}

Result<void> UserWidgetAnimation::Bind(ObjectRegistry& objects, Application& app, UserWidget& owner,
                                       const WidgetAnimation& clip,
                                       WidgetAnimationPlayback&& options,
                                       const SharedPtr<UserWidgetAnimation>& self) noexcept {
    if (clip.Tracks().IsEmpty() || !math::IsFinite(clip.Duration()) || clip.Duration() <= 0 ||
        !math::IsFinite(options.startAt) || options.startAt < 0 ||
        options.startAt > clip.Duration() || !math::IsFinite(options.speed) || options.speed <= 0 ||
        options.mode > WidgetAnimationMode::PingPong) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto access = objects.OwnerAccess();
    auto tree = objects.Resolve<WidgetTree>(access, owner.Tree());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    auto index = tree.Value().Get().Value()->IndexWidgets(objects);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    // 트랙 검사·중복·Scalar/Vector 혼합은 템플릿 검사와 같은 규칙이다(41.13절 3항).
    if (auto valid = ValidateWidgetAnimationTracks(clip.Tracks()); !valid) {
        return valid;
    }

    for (const auto& track : clip.Tracks()) {
        ObjectHandle handle = owner.Handle();
        if (track.target != Guid{}) {
            const auto* target = index.Value().Find(track.target);
            if (!target) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            handle = *target;
        }

        usize targetIndex = 0;
        while (targetIndex < targets_.Size() && targets_[targetIndex].handle != handle) {
            ++targetIndex;
        }

        if (targetIndex == targets_.Size()) {
            auto widget = objects.Resolve<Widget>(access, handle);
            if (!widget) {
                return Result<void>::Failure(widget.Error());
            }

            Target target;
            target.handle = handle;
            auto added = targets_.TryPushBack(target);
            if (!added) {
                return added;
            }
        }

        const auto property = static_cast<WidgetAnimationChannel>(track.channel);
        usize materialIndex = 0;
        if (IsMaterialChannel(property)) {
            auto bound = BindMaterial(objects, targetIndex, track);
            if (!bound) {
                Log::Error(LogWidgetAnimation,
                           "Widget animation material channel {Channel} could not bind ({Error})",
                           static_cast<uint8>(track.channel), ErrorCodeName(bound.Error()));
                return Result<void>::Failure(bound.Error());
            }

            materialIndex = bound.Value();
        } else {
            // 변환 채널만 mask를 쓴다(값 0–7 — 검사가 범위를 먼저 막았다). 다른 Guid가 같은 위젯이
            // 되는 경우도 막는다.
            const auto flag = static_cast<uint8>(1u << static_cast<uint8>(track.channel));
            if ((targets_[targetIndex].mask & flag) != 0) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }

            targets_[targetIndex].mask |= flag;
        }

        auto added = channels_.TryEmplaceBack(channels_.GetAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->target = targetIndex;
        added.Value()->material = materialIndex;
        added.Value()->property = static_cast<WidgetAnimationChannel>(track.channel);
        auto copied = added.Value()->curve.TryCopyFrom(track.curve);
        if (!copied) {
            return copied;
        }
    }

    auto context = app.WeakContext();
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    objects_ = &objects;
    app_ = Move(context.Value());
    root_ = WeakPtr<Element>(owner.CachedElement());
    self_ = WeakPtr<UserWidgetAnimation>(self);
    options_ = Move(options);
    duration_ = clip.Duration();
    reversed_ = options_.mode == WidgetAnimationMode::Reverse;
    time_ = reversed_ ? duration_ - options_.startAt : options_.startAt;
    remainingLegs_ = static_cast<uint64>(options_.loops) *
                     (options_.mode == WidgetAnimationMode::PingPong ? 2u : 1u);
    return Result<void>::Success();
}

Result<void> UserWidgetAnimation::Schedule() noexcept {
    auto root = root_.Lock();
    auto self = self_.Lock();
    auto app = app_.Lock();
    if (!root || !self || !app || !*app) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto timer = (*app)->StartFrameTimer(
        root, Delegate<void(double)>::CreateWeak(self, &UserWidgetAnimation::OnFrame));
    if (!timer) {
        return Result<void>::Failure(timer.Error());
    }

    timer_ = Move(timer.Value());
    return Result<void>::Success();
}

Result<void> UserWidgetAnimation::Apply(bool restore) noexcept {
    applying_ = true;
    auto result = Sample(restore);
    applying_ = false;
    if (stopRequested_ && status_ != WidgetAnimationStatus::Ended) {
        stopRequested_ = false;
        End(WidgetAnimationEnd::Stopped);
    }

    return result;
}

Result<usize> UserWidgetAnimation::BindMaterial(ObjectRegistry& objects, usize targetIndex,
                                                const WidgetAnimationTrack& track) noexcept {
    const auto channel = static_cast<WidgetAnimationChannel>(track.channel);
    const bool vector = channel != WidgetAnimationChannel::MaterialScalar;
    const auto bit = static_cast<uint8>(1u << MaterialChannelComponent(channel));
    for (usize index = 0; index < materials_.Size(); ++index) {
        MaterialTarget& record = materials_[index];
        if (record.target == targetIndex && record.parameter == track.parameter) {
            if (record.vector != vector) {
                return Result<usize>::Failure(ErrorCode::TypeMismatch);
            }

            if ((record.mask & bit) != 0) {
                return Result<usize>::Failure(ErrorCode::AlreadyExists);
            }

            record.mask |= bit;
            return Result<usize>::Success(index);
        }
    }

    const auto access = objects.OwnerAccess();
    auto widget = objects.Resolve<Widget>(access, targets_[targetIndex].handle);
    if (!widget) {
        return Result<usize>::Failure(widget.Error());
    }

    auto brush = widget.Value().Get().Value()->AnimatedMaterial();
    if (!brush) {
        return Result<usize>::Failure(ErrorCode::NotReady);
    }

    // 렌더러가 죽은 brush는 아무것도 쓰기 전에 막는다(41.13절 4항).
    if (!brush->IsRendererAlive()) {
        return Result<usize>::Failure(ErrorCode::Destroyed);
    }

    auto slot = FindMaterialSlot(*brush, track.parameter, vector);
    if (!slot) {
        return Result<usize>::Failure(slot.Error());
    }

    MaterialTarget record;
    record.target = targetIndex;
    record.parameter = track.parameter;
    record.brush = WeakPtr<MaterialBrush>(brush);
    record.slot = slot.Value();
    record.mask = bit;
    record.vector = vector;
    if (auto added = materials_.TryPushBack(Move(record)); !added) {
        return Result<usize>::Failure(added.Error());
    }

    return Result<usize>::Success(materials_.Size() - 1);
}

Result<void> UserWidgetAnimation::ResolveMaterial(MaterialTarget& record, Widget& widget) noexcept {
    auto current = widget.AnimatedMaterial();
    if (!current) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto previous = record.brush.Lock();
    if (previous.Get() != current.Get()) {
        // 위젯이 brush를 바꿨다 — 새 brush에서 파라미터를 다시 찾는다(실패하면 기록은 옛 brush를
        // 그대로 가리켜 되돌리기가 바꾼 값을 되돌린다).
        auto slot = FindMaterialSlot(*current, record.parameter, record.vector);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        if (options_.restoreState && record.captured && previous) {
            if (auto restored = RestoreMaterial(record, *previous); !restored) {
                Log::Error(LogWidgetAnimation,
                           "Widget animation could not restore the replaced material brush "
                           "({Error})",
                           ErrorCodeName(restored.Error()));
            }
        }

        record.brush = WeakPtr<MaterialBrush>(current);
        record.slot = slot.Value();
        record.captured = false;
    }

    if (!record.captured) {
        const auto& values = current->Instance().Parameters()[record.slot].defaults;
        for (uint32 component = 0; component < material::MaterialParameterComponents; ++component) {
            record.original[component] = values[component];
        }

        record.captured = true;
    }

    return Result<void>::Success();
}

Result<void> UserWidgetAnimation::WriteMaterial(
    const MaterialTarget& record, MaterialBrush& brush,
    const float (&values)[material::MaterialParameterComponents]) noexcept {
    if (!record.vector) {
        return brush.SetScalar(record.slot, values[0]);
    }

    // 애니메이션하지 않는 칸은 지금 값 그대로다(재생 중 코드가 바꾼 값 — 41.13절 5항).
    const auto& current = brush.Instance().Parameters()[record.slot].defaults;
    float merged[material::MaterialParameterComponents];
    for (uint32 component = 0; component < material::MaterialParameterComponents; ++component) {
        merged[component] = (record.mask & (1u << component)) != 0
                                ? values[component]
                                : static_cast<float>(current[component]);
    }

    return brush.SetVector(record.slot, LinearColor(merged[0], merged[1], merged[2], merged[3]));
}

Result<void> UserWidgetAnimation::RestoreMaterial(const MaterialTarget& record,
                                                  MaterialBrush& brush) noexcept {
    float values[material::MaterialParameterComponents];
    for (uint32 component = 0; component < material::MaterialParameterComponents; ++component) {
        values[component] = static_cast<float>(record.original[component]);
    }

    auto written = WriteMaterial(record, brush, values);
    if (!written && written.Error() == ErrorCode::Destroyed) {
        // 렌더러가 소멸했다 — 값은 인스턴스에 들어갔다(실패로 치지 않는다).
        Log::Warning(LogWidgetAnimation,
                     "Widget animation restored a material value whose renderer is gone");
        return Result<void>::Success();
    }

    return written;
}

Result<void> UserWidgetAnimation::Restore() noexcept {
    // 끝까지 간다: 대상 하나가 실패해도 나머지를 되돌리고 첫 오류를 돌려준다(41.13절 5항).
    // 순서는 변환·불투명도 먼저, 머티리얼 나중이다.
    const auto access = objects_->OwnerAccess();
    ErrorCode first = ErrorCode::None;
    const auto note = [&first](const Result<void>& result) noexcept {
        if (!result) {
            Log::Error(LogWidgetAnimation, "Widget animation could not restore a value ({Error})",
                       ErrorCodeName(result.Error()));
            first = first == ErrorCode::None ? result.Error() : first;
        }
    };

    for (usize index = 0; index < targets_.Size(); ++index) {
        Target& target = targets_[index];
        if (target.mask == 0) {
            continue;
        }

        auto widget = objects_->ResolveForWrite<Widget>(access, target.handle);
        if (!widget) {
            note(Result<void>::Failure(widget.Error()));
            continue;
        }

        auto* value = widget.Value().Get().Value();
        target.next = value->GetRenderTransform();
        target.nextOpacity = value->GetRenderOpacity();
        for (const auto& channel : channels_) {
            if (channel.target == index && !IsMaterialChannel(channel.property)) {
                Component(target.next, target.nextOpacity, channel.property) =
                    Component(target.original, target.originalOpacity, channel.property);
            }
        }

        if ((target.mask & ~1u) != 0) {
            note(value->SetRenderTransform(target.next));
        }

        if (target.mask & 1u) {
            note(value->SetRenderOpacity(target.nextOpacity));
        }
    }

    // 마지막으로 값을 넣은 brush에 되돌린다(위젯이 그 뒤 brush를 바꿨어도 바꾼 값을 되돌린다).
    for (const MaterialTarget& record : materials_) {
        auto brush = record.brush.Lock();
        if (brush && record.captured) {
            note(RestoreMaterial(record, *brush));
        }
    }

    return first == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(first);
}

Result<void> UserWidgetAnimation::Sample(bool restore) noexcept {
    if (restore) {
        return Restore();
    }

    const auto access = objects_->OwnerAccess();
    // 한 프레임의 모든 채널을 먼저 평가·검증하고 위젯마다 한 번에 적용한다.
    for (auto& target : targets_) {
        auto widget = objects_->Resolve<Widget>(access, target.handle);
        if (!widget) {
            return Result<void>::Failure(widget.Error());
        }

        auto* value = widget.Value().Get().Value();
        target.next = value->GetRenderTransform();
        target.nextOpacity = value->GetRenderOpacity();
        if (!applied_) {
            target.original = target.next;
            target.originalOpacity = target.nextOpacity;
        }
    }

    for (MaterialTarget& record : materials_) {
        auto widget = objects_->Resolve<Widget>(access, targets_[record.target].handle);
        if (!widget) {
            return Result<void>::Failure(widget.Error());
        }

        auto resolved = ResolveMaterial(record, *widget.Value().Get().Value());
        if (!resolved) {
            Log::Error(LogWidgetAnimation,
                       "Widget animation lost its material parameter target ({Error})",
                       ErrorCodeName(resolved.Error()));
            return resolved;
        }
    }

    for (const auto& channel : channels_) {
        const float value = channel.curve.Evaluate(static_cast<float>(time_));
        if (!math::IsFinite(value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (IsMaterialChannel(channel.property)) {
            // 머티리얼 값은 clamp하지 않는다(UE와 같다).
            materials_[channel.material].next[MaterialChannelComponent(channel.property)] = value;
            continue;
        }

        auto& target = targets_[channel.target];
        Component(target.next, target.nextOpacity, channel.property) =
            channel.property == WidgetAnimationChannel::Opacity ? math::Clamp(value, 0.0f, 1.0f)
                                                                : value;
    }

    for (const auto& target : targets_) {
        auto affine = target.next.ToAffine();
        if (!affine) {
            return Result<void>::Failure(affine.Error());
        }
    }

    applied_ = true;
    for (const auto& target : targets_) {
        auto widget = objects_->ResolveForWrite<Widget>(access, target.handle);
        if (!widget) {
            return Result<void>::Failure(widget.Error());
        }

        auto* value = widget.Value().Get().Value();
        if ((target.mask & ~1u) != 0) {
            auto applied = value->SetRenderTransform(target.next);
            if (!applied) {
                return applied;
            }
        }

        if (target.mask & 1u) {
            auto applied = value->SetRenderOpacity(target.nextOpacity);
            if (!applied) {
                return applied;
            }
        }
    }

    // 머티리얼은 변환 뒤에 넣는다(설정 오류는 애니메이션 실패다 — 값은 인스턴스에 남는다).
    for (const MaterialTarget& record : materials_) {
        auto brush = record.brush.Lock();
        if (!brush) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        if (auto written = WriteMaterial(record, *brush, record.next); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

void UserWidgetAnimation::Begin() noexcept {
    started_ = true;
    status_ = WidgetAnimationStatus::Playing;
    auto callback = Move(options_.onStarted);
    callback.ExecuteIfBound();
}

void UserWidgetAnimation::End(WidgetAnimationEnd reason) noexcept {
    if (status_ == WidgetAnimationStatus::Ended) {
        return;
    }

    status_ = WidgetAnimationStatus::Ended;
    timer_.Reset();
    if (applied_ && options_.restoreState && !Apply(true)) {
        reason = WidgetAnimationEnd::Failed;
    }

    auto keepAlive = self_.Lock();
    (void)keepAlive;
    if (auto set = set_.Lock()) {
        set->Remove(this);
    }

    objects_ = nullptr;
    app_.Reset();
    channels_.Reset();
    targets_.Reset();
    materials_.Reset();
    auto callback = Move(options_.onEnded);
    callback.ExecuteIfBound(reason);
}

void UserWidgetAnimation::Stop() noexcept {
    if (applying_) {
        stopRequested_ = true;
        return;
    }

    End(WidgetAnimationEnd::Stopped);
}

WidgetAnimationStatus UserWidgetAnimation::Status() const noexcept {
    return status_;
}

float UserWidgetAnimation::CurrentTime() const noexcept {
    return static_cast<float>(time_);
}

bool UserWidgetAnimation::IsReversed() const noexcept {
    return reversed_;
}

Result<void> UserWidgetAnimation::Pause() noexcept {
    if (applying_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (status_ == WidgetAnimationStatus::Ended) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    timer_.Reset();
    status_ = WidgetAnimationStatus::Paused;
    return Result<void>::Success();
}

Result<void> UserWidgetAnimation::Resume() noexcept {
    if (applying_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (status_ == WidgetAnimationStatus::Ended) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (status_ == WidgetAnimationStatus::Paused) {
        auto ready = Schedule();
        if (!ready) {
            return ready;
        }

        status_ = started_ ? WidgetAnimationStatus::Playing : WidgetAnimationStatus::Queued;
    }

    return Result<void>::Success();
}

Result<void> UserWidgetAnimation::Reverse() noexcept {
    if (applying_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (status_ == WidgetAnimationStatus::Ended) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    reversed_ = !reversed_;
    return Result<void>::Success();
}

Result<void> UserWidgetAnimation::SetSpeed(float speed) noexcept {
    if (applying_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!math::IsFinite(speed) || speed <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (status_ == WidgetAnimationStatus::Ended) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    options_.speed = speed;
    return Result<void>::Success();
}

Result<void> UserWidgetAnimation::Seek(float seconds) noexcept {
    if (applying_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (status_ == WidgetAnimationStatus::Ended) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!math::IsFinite(seconds) || seconds < 0 || seconds > duration_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double previous = time_;
    time_ = seconds;
    if (started_) {
        auto applied = Apply(false);
        if (!applied) {
            time_ = previous;
            return applied;
        }
    }

    return Result<void>::Success();
}

void UserWidgetAnimation::OnFrame(double elapsed) noexcept {
    if (!Advance(elapsed)) {
        End(WidgetAnimationEnd::Failed);
    }
}

Result<void> UserWidgetAnimation::Advance(double delta) noexcept {
    if (applying_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!math::IsFinite(delta) || delta < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (status_ == WidgetAnimationStatus::Paused || status_ == WidgetAnimationStatus::Ended) {
        return Result<void>::Success();
    }

    if (status_ == WidgetAnimationStatus::Queued) {
        auto ready = Apply(false);
        if (!ready) {
            return ready;
        }

        if (status_ != WidgetAnimationStatus::Ended) {
            Begin();
        }

        return Result<void>::Success();
    }

    if (delta == 0) {
        return Result<void>::Success();
    }

    const double travel = delta * options_.speed;
    if (!math::IsFinite(travel)) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    const double distance = reversed_ ? time_ : duration_ - time_;
    bool finished = false;
    if (travel < distance) {
        time_ += reversed_ ? -travel : travel;
    } else {
        // 지연된 한 프레임에 여러 주기가 들어와도 반복 횟수만큼 루프를 돌지 않는다.
        const double remaining = travel - distance;
        const double legsAfter = math::Floor(remaining / duration_);
        if (options_.loops != 0 && legsAfter >= static_cast<double>(remainingLegs_ - 1)) {
            if (options_.mode == WidgetAnimationMode::PingPong && (remainingLegs_ % 2 == 0)) {
                reversed_ = !reversed_;
            }

            time_ = reversed_ ? 0 : duration_;
            finished = true;
        } else {
            if (options_.loops != 0) {
                remainingLegs_ -= static_cast<uint64>(legsAfter) + 1;
            }

            const double inPair = math::Fmod(remaining, 2 * duration_);
            if (options_.mode == WidgetAnimationMode::PingPong && inPair < duration_) {
                reversed_ = !reversed_;
            }

            const double phase = math::Fmod(remaining, duration_);
            time_ = reversed_ ? duration_ - phase : phase;
        }
    }

    auto ready = Apply(false);
    if (!ready) {
        End(WidgetAnimationEnd::Failed);
        return ready;
    }

    if (finished) {
        End(WidgetAnimationEnd::Finished);
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
