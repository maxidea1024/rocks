#include "UserWidgetAnimationSet.h"
#include "WidgetAnimationEventFunctions.h"
#include "WidgetAnimationProperties.h"
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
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
    // 머티리얼·속성·보이기 채널은 변환 칸이 없다(부르는 쪽이 채널 종류로 거른다).
    case WidgetAnimationChannel::MaterialScalar:
    case WidgetAnimationChannel::MaterialVectorR:
    case WidgetAnimationChannel::MaterialVectorG:
    case WidgetAnimationChannel::MaterialVectorB:
    case WidgetAnimationChannel::MaterialVectorA:
    case WidgetAnimationChannel::MarginLeft:
    case WidgetAnimationChannel::MarginTop:
    case WidgetAnimationChannel::MarginRight:
    case WidgetAnimationChannel::MarginBottom:
    case WidgetAnimationChannel::ColorR:
    case WidgetAnimationChannel::ColorG:
    case WidgetAnimationChannel::ColorB:
    case WidgetAnimationChannel::ColorA:
    case WidgetAnimationChannel::Visibility:
        return opacity;
    }

    return opacity;
}

// 보이기 평가 값의 반올림 보정과 마지막 값이다(WidgetVisibility 정수 — 53.6.2절 3항).
constexpr float AnimationVisibilityRound = 0.5f;
constexpr float AnimationVisibilityLast =
    static_cast<float>(static_cast<uint8>(WidgetVisibility::SelfHitTestInvisible));

} // namespace

// record가 애니메이션하는 칸은 values, 나머지 칸은 current다.
Vec4 UserWidgetAnimation::MergedPropertyValue(const PropertyTarget& record, Vec4 current,
                                              const float (&values)[PropertyComponents]) noexcept {
    float merged[PropertyComponents];
    for (uint32 component = 0; component < PropertyComponents; ++component) {
        merged[component] =
            (record.mask & (1u << component)) != 0 ? values[component] : current[component];
    }

    return {merged[0], merged[1], merged[2], merged[3]};
}

UserWidgetAnimation::UserWidgetAnimation(Allocator& allocator) noexcept
    : targets_(allocator), channels_(allocator), materials_(allocator), properties_(allocator),
      events_(allocator) {
}

Result<void> UserWidgetAnimation::Bind(ObjectRegistry& objects, Application& app, UserWidget& owner,
                                       const WidgetAnimation& clip,
                                       WidgetAnimationPlayback&& options,
                                       const SharedPtr<UserWidgetAnimation>& self) noexcept {
    // 트랙 없이 이벤트 키만 있는 애니메이션도 재생한다(53.6.3절 5항).
    if ((clip.Tracks().IsEmpty() && clip.EventKeys().IsEmpty()) ||
        !math::IsFinite(clip.Duration()) || clip.Duration() <= 0 ||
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

    // 이벤트 키는 시각 규칙과 재생 위젯 형식의 함수 규칙을 본다(53.6.3절 1항·5항).
    if (!clip.EventKeys().IsEmpty()) {
        if (auto keys = ValidateWidgetAnimationEventKeys(clip.EventKeys(), clip.Duration());
            !keys) {
            return keys;
        }

        auto ownerType = objects.AcquireType(access, owner.Handle());
        if (!ownerType) {
            return Result<void>::Failure(ownerType.Error());
        }

        for (const auto& key : clip.EventKeys()) {
            auto function = FindWidgetAnimationEventFunction(
                objects.Types(), ownerType.Value().Schema().id, key.function);
            if (!function) {
                Log::Error(
                    LogWidgetAnimation,
                    "Widget animation event key at {Time}s has no callable function ({Error})",
                    key.time, ErrorCodeName(function.Error()));
                return Result<void>::Failure(function.Error());
            }
        }

        if (auto copied = events_.TryAppend(clip.EventKeys()); !copied) {
            return copied;
        }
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
        usize propertyIndex = 0;
        if (IsMaterialChannel(property)) {
            auto bound = BindMaterial(objects, targetIndex, track);
            if (!bound) {
                Log::Error(LogWidgetAnimation,
                           "Widget animation material channel {Channel} could not bind ({Error})",
                           static_cast<uint8>(track.channel), ErrorCodeName(bound.Error()));
                return Result<void>::Failure(bound.Error());
            }

            materialIndex = bound.Value();
        } else if (IsPropertyChannel(property)) {
            auto bound = BindProperty(objects, targetIndex, track);
            if (!bound) {
                Log::Error(LogWidgetAnimation,
                           "Widget animation property channel {Channel} could not bind ({Error})",
                           static_cast<uint8>(track.channel), ErrorCodeName(bound.Error()));
                return Result<void>::Failure(bound.Error());
            }

            propertyIndex = bound.Value();
        } else if (property == WidgetAnimationChannel::Visibility) {
            // 다른 Guid가 같은 위젯이 되는 경우도 막는다.
            if (targets_[targetIndex].visibility) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }

            targets_[targetIndex].visibility = true;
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
        added.Value()->propertyRecord = propertyIndex;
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

    root_ = WeakPtr<Element>(owner.CachedElement());
    if (auto clock = BindClock(clip.Clock()); !clock) {
        return clock;
    }

    animation_ = clip.StableId();
    owner_ = owner.Handle();
    eventsForward_ = clip.FiresEventsForward();
    eventsBackward_ = clip.FiresEventsBackward();
    objects_ = &objects;
    app_ = Move(context.Value());
    self_ = WeakPtr<UserWidgetAnimation>(self);
    options_ = Move(options);
    duration_ = clip.Duration();
    reversed_ = options_.mode == WidgetAnimationMode::Reverse;
    time_ = reversed_ ? duration_ - options_.startAt : options_.startAt;
    remainingLegs_ = static_cast<uint64>(options_.loops) *
                     (options_.mode == WidgetAnimationMode::PingPong ? 2u : 1u);
    return Result<void>::Success();
}

Result<void> UserWidgetAnimation::BindClock(WidgetAnimationClock clock) noexcept {
    clock_ = ToUiClock(clock);
    if (clock_ == UiClock::Real) {
        return Result<void>::Success();
    }

    // 시계 소스는 재생 위젯이 붙은 호스트 묶음에서 찾는다(53.6.1절 4항 — 조용히 Real로 바꾸지
    // 않는다).
    auto root = root_.Lock();
    const UiHostServices* host = root ? root->FindUiHostServices() : nullptr;
    SharedPtr<UiClockSource> source = host ? host->ClockSource(clock_) : SharedPtr<UiClockSource>{};
    if (!source) {
        Log::Warning(LogWidgetAnimation,
                     "A widget animation could not start: its clock {Clock} has no source",
                     static_cast<uint8>(clock_));
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    clockLast_ = source->Seconds();
    clockRead_ = true;
    clockSource_ = Move(source);
    return Result<void>::Success();
}

Result<double> UserWidgetAnimation::ClockDelta(double realDelta) noexcept {
    if (clock_ == UiClock::Real) {
        return Result<double>::Success(realDelta);
    }

    // 호스트가 소스를 바꾸면 새 소스에서 기준을 다시 잡는다. 빠지면 재생이 실패한다.
    auto root = root_.Lock();
    const UiHostServices* host = root ? root->FindUiHostServices() : nullptr;
    SharedPtr<UiClockSource> source = host ? host->ClockSource(clock_) : SharedPtr<UiClockSource>{};
    if (!source) {
        if (!root || !host) {
            // 트리 밖이면 진행하지 않는다(소스는 다시 붙을 때 찾는다).
            clockRead_ = false;
            return Result<double>::Success(0.0);
        }

        return Result<double>::Failure(ErrorCode::NotReady);
    }

    const double seconds = source->Seconds();
    if (!clockRead_ || source.Get() != clockSource_.Get()) {
        clockSource_ = Move(source);
        clockLast_ = seconds;
        clockRead_ = true;
        return Result<double>::Success(0.0);
    }

    const double delta = seconds - clockLast_;
    clockLast_ = seconds;
    if (!math::IsFinite(delta) || delta < 0) {
        if (!clockWarned_) {
            clockWarned_ = true;
            Log::Warning(LogWidgetAnimation,
                         "A widget animation clock {Clock} went backwards or is not finite; "
                         "the frame is not advanced",
                         static_cast<uint8>(clock_));
        }

        return Result<double>::Success(0.0);
    }

    return Result<double>::Success(delta);
}

bool UserWidgetAnimation::CanAdvance(const Element& appRoot) const noexcept {
    // UE는 지난 프레임에 tick했고 보이는 위젯만 진행한다(UMGSequenceTickManager.cpp 286행 — 숨은
    // 조상 아래 위젯은 tick되지 않는다). 그래서 앱 루트까지의 경로를 모두 본다.
    auto root = root_.Lock();
    for (const Element* node = root.Get(); node != nullptr; node = node->Parent()) {
        const Visibility visibility = node->GetVisibility();
        if (visibility == Visibility::Hidden || visibility == Visibility::Collapsed) {
            return false;
        }

        if (node == &appRoot) {
            return true;
        }
    }

    return false;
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

Result<usize> UserWidgetAnimation::BindProperty(ObjectRegistry& objects, usize targetIndex,
                                                const WidgetAnimationTrack& track) noexcept {
    const auto access = objects.OwnerAccess();
    ObjectHandle owner = targets_[targetIndex].handle;
    if (track.slot) {
        auto widget = objects.Resolve<Widget>(access, owner);
        if (!widget) {
            return Result<usize>::Failure(widget.Error());
        }

        owner = widget.Value().Get().Value()->Slot();
        if (owner.IsNull()) {
            return Result<usize>::Failure(ErrorCode::NotFound);
        }
    }

    NamePool* names = objects.Names();
    if (names == nullptr) {
        return Result<usize>::Failure(ErrorCode::NotReady);
    }

    auto name = names->Acquire(track.parameter);
    if (!name) {
        return Result<usize>::Failure(name.Error());
    }

    auto type = objects.AcquireType(access, owner);
    if (!type) {
        return Result<usize>::Failure(type.Error());
    }

    auto found = FindWidgetAnimationProperty(type.Value(), track.slot, name.Value().View());
    if (!found) {
        return Result<usize>::Failure(found.Error());
    }

    const auto channel = static_cast<WidgetAnimationChannel>(track.channel);
    const bool margin = found.Value().kind == WidgetAnimationPropertyKind::Margin;
    if (margin != IsMarginChannel(channel)) {
        return Result<usize>::Failure(ErrorCode::TypeMismatch);
    }

    const auto bit = static_cast<uint8>(1u << PropertyChannelComponent(channel));
    for (usize index = 0; index < properties_.Size(); ++index) {
        PropertyTarget& record = properties_[index];
        if (record.owner != owner || record.name != track.parameter) {
            continue;
        }

        // 다른 Guid가 같은 위젯이 되는 경우도 막는다.
        if ((record.mask & bit) != 0) {
            return Result<usize>::Failure(ErrorCode::AlreadyExists);
        }

        record.mask |= bit;
        return Result<usize>::Success(index);
    }

    PropertyTarget record;
    record.owner = owner;
    record.name = track.parameter;
    record.read = found.Value().read;
    record.write = found.Value().write;
    record.mask = bit;
    if (auto added = properties_.TryPushBack(record); !added) {
        return Result<usize>::Failure(added.Error());
    }

    return Result<usize>::Success(properties_.Size() - 1);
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
        if (target.mask == 0 && !target.visibility) {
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

        if (target.visibility) {
            note(value->SetVisibility(target.originalVisibility));
        }
    }

    // 속성은 애니메이션한 칸만 처음 값으로 되돌린다(나머지 칸은 지금 값 그대로).
    for (PropertyTarget& record : properties_) {
        auto current = record.read(*objects_, record.owner);
        if (!current) {
            note(Result<void>::Failure(current.Error()));
            continue;
        }

        note(record.write(*objects_, record.owner,
                          MergedPropertyValue(record, current.Value(), record.original)));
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
        target.nextVisibility = value->GetVisibility();
        if (!applied_) {
            target.original = target.next;
            target.originalOpacity = target.nextOpacity;
            target.originalVisibility = target.nextVisibility;
        }
    }

    // 속성은 처음 적용 때 지금 값을 잡는다(restoreState 기준 — 53.6.2절 2항).
    if (!applied_) {
        for (PropertyTarget& record : properties_) {
            auto current = record.read(*objects_, record.owner);
            if (!current) {
                return Result<void>::Failure(current.Error());
            }

            for (uint32 component = 0; component < PropertyComponents; ++component) {
                record.original[component] = current.Value()[component];
            }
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

        if (IsPropertyChannel(channel.property)) {
            // 속성 값도 자르지 않는다(UE와 같다 — setter가 거부하면 재생 실패다).
            properties_[channel.propertyRecord].next[PropertyChannelComponent(channel.property)] =
                value;
            continue;
        }

        if (channel.property == WidgetAnimationChannel::Visibility) {
            // 계단 키라 키 값 그대로지만 외삽·반올림 뒤 범위를 다시 본다(53.6.2절 3항).
            const float rounded = math::Floor(value + AnimationVisibilityRound);
            if (rounded < 0 || rounded > AnimationVisibilityLast) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            targets_[channel.target].nextVisibility =
                static_cast<Visibility>(static_cast<uint8>(rounded));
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

        if (target.visibility && value->GetVisibility() != target.nextVisibility) {
            auto applied = value->SetVisibility(target.nextVisibility);
            if (!applied) {
                return applied;
            }
        }
    }

    // 속성은 (값 객체, 속성)마다 한 번 쓴다(애니메이션하지 않는 칸은 지금 값 그대로).
    for (const PropertyTarget& record : properties_) {
        auto current = record.read(*objects_, record.owner);
        if (!current) {
            return Result<void>::Failure(current.Error());
        }

        const Vec4 merged = MergedPropertyValue(record, current.Value(), record.next);
        if (merged == current.Value()) {
            continue;
        }

        if (auto written = record.write(*objects_, record.owner, merged); !written) {
            return written;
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
    auto keepAlive = self_.Lock();
    (void)keepAlive;
    // Started 결합을 먼저 부른다(onStarted 안의 Stop이 Finished를 먼저 내지 않게 — 53.6.1절 5항).
    Notify(WidgetAnimationEvent::Started);
    auto callback = Move(options_.onStarted);
    callback.ExecuteIfBound();
}

bool UserWidgetAnimation::Finish(bool restore) noexcept {
    status_ = WidgetAnimationStatus::Ended;
    const bool restored = !(restore && applied_ && options_.restoreState) || Apply(true);
    if (auto set = set_.Lock()) {
        set->Remove(this);
    }

    objects_ = nullptr;
    app_.Reset();
    clockSource_.Reset();
    channels_.Reset();
    targets_.Reset();
    materials_.Reset();
    properties_.Reset();
    events_.Reset();
    windowCount_ = 0;
    return restored;
}

void UserWidgetAnimation::End(WidgetAnimationEnd reason) noexcept {
    if (status_ == WidgetAnimationStatus::Ended) {
        return;
    }

    auto keepAlive = self_.Lock();
    (void)keepAlive;
    if (!Finish(true)) {
        reason = WidgetAnimationEnd::Failed;
    }

    auto callback = Move(options_.onEnded);
    callback.ExecuteIfBound(reason);
    // 실패 끝은 Finished 결합을 부르지 않는다(53.6.1절 5항 — 실패는 로그로 남긴다).
    if (reason != WidgetAnimationEnd::Failed) {
        Notify(WidgetAnimationEvent::Finished);
    }

    set_.Reset();
}

void UserWidgetAnimation::Cancel() noexcept {
    if (status_ == WidgetAnimationStatus::Ended) {
        return;
    }

    auto keepAlive = self_.Lock();
    (void)keepAlive;
    if (!Finish(true)) {
        Log::Warning(LogWidgetAnimation,
                     "A cancelled widget animation could not restore its starting values");
    }

    // 해체 취소는 콜백을 부르지 않는다(UE TearDown — 53.6.1절 3항).
    options_.onStarted = {};
    options_.onEnded = {};
    set_.Reset();
}

void UserWidgetAnimation::Notify(WidgetAnimationEvent event) noexcept {
    if (auto set = set_.Lock()) {
        set->Notify(animation_, event, options_.userTag);
    }
}

Name UserWidgetAnimation::UserTag() const noexcept {
    return options_.userTag;
}

void UserWidgetAnimation::SetUserTag(Name tag) noexcept {
    options_.userTag = tag;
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

    status_ = WidgetAnimationStatus::Paused;
    ++control_;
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
        // 평가기 등록은 일시 정지 중에도 남아 있다(다음 프레임부터 진행한다).
        status_ = started_ ? WidgetAnimationStatus::Playing : WidgetAnimationStatus::Queued;
        ++control_;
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
    ++control_;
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

    // seek는 키를 내지 않는다. seek 위치의 키는 다음 평가가 낸다(53.6.3절 2항).
    includeNextStart_ = true;
    ++control_;
    return Result<void>::Success();
}

Result<UserWidgetAnimation::Step> UserWidgetAnimation::Progress(double delta) noexcept {
    windowCount_ = 0;
    if (status_ == WidgetAnimationStatus::Queued) {
        // 시작 전 재생은 지금 시각에서 첫 평가만 한다. 시작 시각의 키를 낸다(53.6.3절 2항).
        (void)RecordEventWindow(time_, time_, !reversed_, true, true);
        includeNextStart_ = false;
        return Result<Step>::Success(Step::First);
    }

    if (status_ != WidgetAnimationStatus::Playing || delta == 0) {
        return Result<Step>::Success(Step::Idle);
    }

    const double travel = delta * options_.speed;
    if (!math::IsFinite(travel)) {
        return Result<Step>::Failure(ErrorCode::Overflow);
    }

    const double from = time_;
    const bool forward = !reversed_;
    const bool includeStart = includeNextStart_;
    includeNextStart_ = false;
    const double distance = reversed_ ? time_ : duration_ - time_;
    if (travel < distance) {
        time_ += reversed_ ? -travel : travel;
        (void)RecordEventWindow(from, time_, forward, includeStart, true);
        return Result<Step>::Success(Step::Moved);
    }

    // 지연된 한 프레임에 여러 주기가 들어와도 반복 횟수만큼 루프를 돌지 않는다. 키도 처음
    // 구간(이번 구간 끝까지)과 마지막 구간(마지막 구간 시작부터)만 낸다. 왕복에서 바로 이은 마지막
    // 구간의 시작은 처음 구간이 낸 꺾임 시각이라 빼고(처음 구간을 방향 플래그로 기록하지 않았으면
    // 넣는다), 꺾임을 둘 이상 건넜으면 넣는다.
    const bool firstRecorded =
        RecordEventWindow(from, forward ? duration_ : 0, forward, includeStart, true);
    const bool pingPong = options_.mode == WidgetAnimationMode::PingPong;
    const double remaining = travel - distance;
    const double legsAfter = math::Floor(remaining / duration_);
    if (options_.loops != 0 && legsAfter >= static_cast<double>(remainingLegs_ - 1)) {
        if (pingPong && (remainingLegs_ % 2 == 0)) {
            reversed_ = !reversed_;
        }

        time_ = reversed_ ? 0 : duration_;
        if (remainingLegs_ > 1) {
            (void)RecordEventWindow(reversed_ ? duration_ : 0, time_, !reversed_,
                                    !(pingPong && remainingLegs_ == 2 && firstRecorded), true);
        }

        return Result<Step>::Success(Step::Finished);
    }

    if (options_.loops != 0) {
        remainingLegs_ -= static_cast<uint64>(legsAfter) + 1;
    }

    const double inPair = math::Fmod(remaining, 2 * duration_);
    if (pingPong && inPair < duration_) {
        reversed_ = !reversed_;
    }

    const double phase = math::Fmod(remaining, duration_);
    time_ = reversed_ ? duration_ - phase : phase;
    (void)RecordEventWindow(reversed_ ? duration_ : 0, time_, !reversed_,
                            !(pingPong && legsAfter == 0 && firstRecorded), true);
    return Result<Step>::Success(Step::Moved);
}

bool UserWidgetAnimation::RecordEventWindow(double from, double to, bool forward, bool includeFrom,
                                            bool includeTo) noexcept {
    if (events_.IsEmpty() || windowCount_ == MaxEventWindows ||
        (forward ? !eventsForward_ : !eventsBackward_)) {
        return false;
    }

    EventWindow& window = windows_[windowCount_++];
    window.forward = forward;
    window.low = forward ? from : to;
    window.high = forward ? to : from;
    window.lowInclusive = forward ? includeFrom : includeTo;
    window.highInclusive = forward ? includeTo : includeFrom;
    return true;
}

bool UserWidgetAnimation::FireEvents() noexcept {
    const usize count = windowCount_;
    windowCount_ = 0;
    // 시작 전 재생(다른 재생의 시작 알림이 첫 평가 뒤 멈춘 경우)은 내지 않는다 — 다시 갈 때 첫
    // 평가가 시작 시각 키를 낸다.
    if (count == 0 || objects_ == nullptr || !started_ || status_ == WidgetAnimationStatus::Ended) {
        return true;
    }

    const uint32 control = control_;

    auto keepAlive = self_.Lock();
    (void)keepAlive;
    // 키 함수가 재생을 끝내면 Finish가 objects_·키를 비우므로 먼저 잡아 둔다.
    ObjectRegistry& objects = *objects_;
    const ObjectHandle owner = owner_;
    EventWindow windows[MaxEventWindows];
    for (usize index = 0; index < count; ++index) {
        windows[index] = windows_[index];
    }

    for (usize index = 0; index < count; ++index) {
        const EventWindow& window = windows[index];
        const usize size = events_.Size();
        for (usize step = 0; step < size; ++step) {
            // 키 함수가 재생을 멈추거나 위젯을 해체하면 남은 키는 버린다(53.6.3절 2항).
            if (status_ == WidgetAnimationStatus::Ended) {
                return true;
            }

            const WidgetAnimationEventKey key = events_[window.forward ? step : size - 1 - step];
            const double time = key.time;
            const bool inside =
                (time > window.low || (window.lowInclusive && time == window.low)) &&
                (time < window.high || (window.highInclusive && time == window.high));
            if (!inside) {
                continue;
            }

            if (auto called = CallWidgetAnimationEventFunction(objects, owner, key.function);
                !called) {
                Log::Warning(LogWidgetAnimation,
                             "A widget animation event key at {Time}s failed ({Error})", key.time,
                             ErrorCodeName(called.Error()));
            }
        }
    }

    return control == control_;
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

    auto step = Progress(delta);
    if (!step) {
        return Result<void>::Failure(step.Error());
    }

    if (step.Value() == Step::Idle) {
        return Result<void>::Success();
    }

    auto ready = Apply(false);
    if (step.Value() == Step::First) {
        // 첫 평가 실패는 부르는 쪽이 정리한다(시작하지 않았으므로 onEnded는 없다).
        if (!ready) {
            return ready;
        }

        if (status_ != WidgetAnimationStatus::Ended) {
            Begin();
        }

        // 키는 Started 뒤다(53.6.3절 5항).
        (void)FireEvents();
        return Result<void>::Success();
    }

    if (!ready) {
        End(WidgetAnimationEnd::Failed);
        return ready;
    }

    // 키는 Finished 앞이다. 키 함수가 재생을 끝냈거나 제어(Seek·Reverse·Pause·Resume)를 바꿨으면
    // Finished를 내지 않는다(바꾼 상태로 다음 진행이 이어 간다).
    const bool kept = FireEvents();
    if (step.Value() == Step::Finished && kept && status_ != WidgetAnimationStatus::Ended) {
        End(WidgetAnimationEnd::Finished);
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
