#include "../MiniaudioAudioFocus.h"
#include "../MiniaudioSession.h"

#include <Core/Diagnostics/Log.h>
#include <Platform/AppLifecycle.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>

#import <AVFoundation/AVFoundation.h>
#import <UIKit/UIKit.h>

// iOS 오디오 세션이다(Docs/Design/AudioSystem 3.62.7절 — 수동 참조 계수 Objective-C++). miniaudio의
// context는 세션을 건드리지 않고(범주 none) 여기서만 바꾼다. OS 알림도 여기서만 듣는다. miniaudio의
// 알림 처리는 닫는 장치를 기다리지 않고 만지므로 끈다(ThirdParty/Miniaudio의 Rocks.patch). 알림은
// 번호만 올리고, 열린 backend가 PollDeviceEvents에서 견준다.
namespace rocks::audio::miniaudio_support {

namespace {

using platform::MemoryOrder;

constexpr LogCategory LogAudioSession{"AudioMiniaudio"};

// AVAudioSessionInterruptionReason의 값이다. 상수 하나가 폐기 예고(deprecated)라 숫자로 견준다. 이
// 까닭의 시작 알림에는 끝 알림이 오지 않는다.
constexpr NSUInteger ReasonAppWasSuspended = 1;
constexpr NSUInteger ReasonRouteDisconnected = 4;

// OS 알림이 바꾸는 값이다. 알림은 어느 스레드에서든 온다. 세션을 바꾸는 중(gate를 쥔 채)에도 올 수
// 있으므로 알림은 gate를 잡지 않는다.
platform::Atomic<uint32> interrupted;
platform::Atomic<uint32> epoch;
platform::Atomic<uint32> routeChanges;

struct SessionState {
    platform::Mutex gate;
    uint32 outputs ROCKS_GUARDED_BY(gate) = 0;
    uint32 captures ROCKS_GUARDED_BY(gate) = 0;
    // 다른 앱의 소리를 멈추게 한다(AudioFocusApi::request).
    bool interruptsOthers ROCKS_GUARDED_BY(gate) = false;
    // 마지막으로 정한 범주다. nil이면 다시 정한다.
    AVAudioSessionCategory category ROCKS_GUARDED_BY(gate) = nil;
    AVAudioSessionCategoryOptions options ROCKS_GUARDED_BY(gate) = 0;
    uint32 categoryEpoch ROCKS_GUARDED_BY(gate) = 0;
    bool observing ROCKS_GUARDED_BY(gate) = false;
    // 활성으로 하지 못한 것을 적었다. 성공하면 풀린다.
    bool activateWarned ROCKS_GUARDED_BY(gate) = false;
};

SessionState session;

// 끝 알림이 오지 않았어도 끝난 것으로 본다. 인터럽션 중이 아니면 하는 일이 없다.
void AssumeInterruptionEnded() noexcept {
    if (interrupted.Exchange<MemoryOrder::AcquireRelease>(0) != 0) {
        platform::PostAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusGained);
    }
}

void OnInterruption(NSNotification* notification) noexcept {
    NSDictionary* info = [notification userInfo];
    const NSUInteger type =
        [[info objectForKey:AVAudioSessionInterruptionTypeKey] unsignedIntegerValue];
    if (type == AVAudioSessionInterruptionTypeEnded) {
        // 통화 중에 사용자가 앱으로 돌아왔으면 이미 끝난 것으로 보았다. 장치를 열 수 있는 것은
        // 지금부터이므로 늘 알린다.
        interrupted.Store<MemoryOrder::Release>(0);
        platform::PostAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusGained);
        return;
    }

    const NSUInteger reason =
        [[info objectForKey:AVAudioSessionInterruptionReasonKey] unsignedIntegerValue];
    const bool ends = reason != ReasonAppWasSuspended && reason != ReasonRouteDisconnected;
    if (ends) {
        interrupted.Store<MemoryOrder::Release>(1);
    }

    // OS가 AudioUnit을 이미 멈췄다. miniaudio는 이 정지를 상태에 남기지 않으므로 까닭과 상관없이
    // 열린 장치를 잃은 것으로 한다. interrupted 다음에 올려야 이것을 보고 다시 여는 쪽이 인터럽션을
    // 안다.
    (void)epoch.FetchAdd<MemoryOrder::Release>(1);
    if (ends) {
        platform::PostAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusLostTransient);
    }
}

bool SameOutputs(AVAudioSessionRouteDescription* left,
                 AVAudioSessionRouteDescription* right) noexcept {
    NSArray<AVAudioSessionPortDescription*>* leftPorts = [left outputs];
    NSArray<AVAudioSessionPortDescription*>* rightPorts = [right outputs];
    if ([leftPorts count] != [rightPorts count]) {
        return false;
    }

    for (NSUInteger index = 0; index < [leftPorts count]; ++index) {
        if (![[[leftPorts objectAtIndex:index] UID]
                isEqualToString:[[rightPorts objectAtIndex:index] UID]]) {
            return false;
        }
    }

    return true;
}

void OnRouteChange(NSNotification* notification) noexcept {
    NSDictionary* info = [notification userInfo];
    const NSUInteger reason =
        [[info objectForKey:AVAudioSessionRouteChangeReasonKey] unsignedIntegerValue];
    // 범주를 바꿀 때마다 오지만 나가는 길은 대개 그대로다. 장치를 다시 열지 않는다.
    if (reason == AVAudioSessionRouteChangeReasonCategoryChange &&
        SameOutputs([info objectForKey:AVAudioSessionRouteChangePreviousRouteKey],
                    [[AVAudioSession sharedInstance] currentRoute])) {
        return;
    }

    (void)routeChanges.FetchAdd<MemoryOrder::Release>(1);
}

// 관찰자는 프로세스 끝까지 둔다(iOS 프로그램은 모듈을 내리지 않는다).
void ObserveLocked() noexcept ROCKS_REQUIRES(session.gate) {
    if (session.observing) {
        return;
    }

    session.observing = true;
    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    AVAudioSession* shared = [AVAudioSession sharedInstance];
    (void)[center addObserverForName:AVAudioSessionInterruptionNotification
                              object:shared
                               queue:nil
                          usingBlock:^(NSNotification* notification) {
                            OnInterruption(notification);
                          }];
    (void)[center addObserverForName:AVAudioSessionRouteChangeNotification
                              object:shared
                               queue:nil
                          usingBlock:^(NSNotification* notification) {
                            OnRouteChange(notification);
                          }];
    (void)[center addObserverForName:AVAudioSessionMediaServicesWereResetNotification
                              object:shared
                               queue:nil
                          usingBlock:^(NSNotification*) {
                            (void)epoch.FetchAdd<MemoryOrder::Release>(1);
                            AssumeInterruptionEnded();
                          }];
    // 끝 알림은 오지 않을 수 있다(Apple 문서). 사용자가 돌아온 때 다시 해 본다.
    (void)[center addObserverForName:UIApplicationDidBecomeActiveNotification
                              object:nil
                               queue:nil
                          usingBlock:^(NSNotification*) {
                            AssumeInterruptionEnded();
                          }];
}

Result<void> ApplyCategoryLocked() noexcept ROCKS_REQUIRES(session.gate) {
    AVAudioSessionCategory category = session.interruptsOthers ? AVAudioSessionCategorySoloAmbient
                                                               : AVAudioSessionCategoryAmbient;
    AVAudioSessionCategoryOptions options = 0;
    if (session.captures != 0) {
        category = AVAudioSessionCategoryPlayAndRecord;
        options = AVAudioSessionCategoryOptionDefaultToSpeaker |
                  AVAudioSessionCategoryOptionAllowBluetoothA2DP;
        if (!session.interruptsOthers) {
            options |= AVAudioSessionCategoryOptionMixWithOthers;
        }
    }

    const uint32 now = epoch.Load<MemoryOrder::Acquire>();
    if (session.category != nil && session.categoryEpoch == now && session.options == options &&
        [session.category isEqualToString:category]) {
        return Result<void>::Success();
    }

    NSError* error = nil;
    if (![[AVAudioSession sharedInstance] setCategory:category withOptions:options error:&error]) {
        session.category = nil;
        Log::Warning(LogAudioSession, "The audio session category could not be set ({Code})",
                     static_cast<int64>([error code]));
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 범주 이름은 프로세스 끝까지 사는 상수다.
    session.category = category;
    session.options = options;
    session.categoryEpoch = now;
    return Result<void>::Success();
}

Result<void> ActivateLocked() noexcept ROCKS_REQUIRES(session.gate) {
    if (interrupted.Load<MemoryOrder::Acquire>() != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    NSError* error = nil;
    if (![[AVAudioSession sharedInstance] setActive:YES error:&error]) {
        // 통화 중처럼 다른 앱이 소리를 쥐었다. 엔진이 간격을 두고 다시 연다.
        if (!session.activateWarned) {
            session.activateWarned = true;
            Log::Warning(LogAudioSession, "The audio session could not be activated ({Code})",
                         static_cast<int64>([error code]));
        }

        return Result<void>::Failure(ErrorCode::Busy);
    }

    session.activateWarned = false;
    return Result<void>::Success();
}

Result<void> ApplyLocked() noexcept ROCKS_REQUIRES(session.gate) {
    auto applied = ApplyCategoryLocked();
    return applied ? ActivateLocked() : Move(applied);
}

void SetInterruptsOthers(bool interrupts) noexcept {
    @autoreleasepool {
        platform::LockGuard guard(session.gate);
        if (session.interruptsOthers != interrupts) {
            session.interruptsOthers = interrupts;
            // 연 장치가 없으면 다음 Acquire가 정한다. 실패는 위 함수가 적었다.
            if (session.outputs + session.captures != 0) {
                (void)ApplyLocked();
            }
        }
    }
}

// 세션을 바꾸는 호출은 오래 막힐 수 있어(Apple 문서) 게임 스레드에서 하지 않는다. 직렬 큐라 요청과
// 놓기가 부른 차례대로 이뤄진다.
dispatch_queue_t FocusQueue() noexcept {
    static dispatch_queue_t queue =
        dispatch_queue_create("com.rocks.audio.focus", DISPATCH_QUEUE_SERIAL);
    return queue;
}

void RequestIosFocus(void*) noexcept {
    dispatch_async(FocusQueue(), ^{
      SetInterruptsOthers(true);
      // 인터럽션 중이면 끝날 때 온다.
      if (interrupted.Load<MemoryOrder::Acquire>() == 0) {
          platform::PostAppLifecycleEvent(platform::AppLifecycleEvent::AudioFocusGained);
      }
    });
}

void ReleaseIosFocus(void*) noexcept {
    dispatch_async(FocusQueue(), ^{
      SetInterruptsOthers(false);
    });
}

} // namespace

Result<void> AcquireAudioSession(AudioSessionUse use) noexcept {
    @autoreleasepool {
        platform::LockGuard guard(session.gate);
        ObserveLocked();
        uint32& count = use == AudioSessionUse::Capture ? session.captures : session.outputs;
        ++count;
        auto applied = ApplyLocked();
        if (applied && use == AudioSessionUse::Capture &&
            ![[AVAudioSession sharedInstance] isInputAvailable]) {
            applied = Result<void>::Failure(ErrorCode::NotFound);
        }

        if (!applied) {
            --count;
            if (session.outputs != 0 && use == AudioSessionUse::Capture) {
                (void)ApplyCategoryLocked();
            }
        }

        return applied;
    }
}

void ReleaseAudioSession(AudioSessionUse use) noexcept {
    @autoreleasepool {
        platform::LockGuard guard(session.gate);
        uint32& count = use == AudioSessionUse::Capture ? session.captures : session.outputs;
        if (count == 0) {
            Log::Error(LogAudioSession, "The audio session was released more often than acquired");
            return;
        }

        --count;
        // 세션은 끄지 않는다. 장치 교체가 곧 다시 열고, 앱이 끝나면 OS가 끈다.
        if (use == AudioSessionUse::Capture && session.outputs + session.captures != 0) {
            (void)ApplyCategoryLocked();
        }
    }
}

Result<void> ActivateAudioSession() noexcept {
    @autoreleasepool {
        platform::LockGuard guard(session.gate);
        return ApplyLocked();
    }
}

uint32 AudioSessionEpoch() noexcept {
    return epoch.Load<MemoryOrder::Acquire>();
}

uint32 AudioSessionRouteChanges() noexcept {
    return routeChanges.Load<MemoryOrder::Acquire>();
}

bool AudioSessionOwnsInput() noexcept {
    return true;
}

AudioFocusApi PlatformAudioFocus() noexcept {
    AudioFocusApi api;
    api.request = &RequestIosFocus;
    api.release = &ReleaseIosFocus;
    api.keepInBackground = true;
    return api;
}

} // namespace rocks::audio::miniaudio_support
