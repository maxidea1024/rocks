#include "../MiniaudioCapturePermission.h"

#include <Platform/Atomics.h>

#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>

// macOS·iOS 마이크 권한이다(Docs/Design/AudioSystem 3.57.45.7절 — 수동 참조 계수 Objective-C++).
// - query: AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio다. NotDetermined는
//   요청 중이면 Pending, 아니면 NotDetermined다. Authorized는 Granted, Denied·Restricted는
//   Denied다.
// - request: requestAccessForMediaType:completionHandler:다. 완료 블록이 요청 중 표지를 내린다(그
//   뒤 query는 OS 상태를 본다).
// - 번들(.app)인데 Info.plist에 NSMicrophoneUsageDescription이 없으면 TCC가 프로세스를 끝낸다.
//   그래서 요청하지 않고 Denied와 Warning이다. 번들이 아닌 실행 파일은 TCC가 부모 앱에 묻는다.
namespace rocks::audio::miniaudio_support {

namespace {

platform::Atomic<uint32> requesting;
platform::Atomic<uint32> usageDescriptionMissing;

// 번들 실행인데 마이크 사용 설명 키가 없는지다.
bool BundleLacksUsageDescription() noexcept {
    @autoreleasepool {
        NSBundle* bundle = [NSBundle mainBundle];
        if (bundle == nil || ![[bundle bundlePath] hasSuffix:@".app"]) {
            return false;
        }

        return [bundle objectForInfoDictionaryKey:@"NSMicrophoneUsageDescription"] == nil;
    }
}

// 게임 스레드에서도 불리므로 AVFoundation의 autorelease 객체가 쌓이지 않게 pool로 감싼다.
AudioCapturePermission QueryAppleMicrophone(void*) noexcept {
    if (usageDescriptionMissing.Load<platform::MemoryOrder::Acquire>() != 0) {
        return AudioCapturePermission::Denied;
    }

    AVAuthorizationStatus status = AVAuthorizationStatusNotDetermined;
    @autoreleasepool {
        status = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
    }

    switch (status) {
    case AVAuthorizationStatusAuthorized:
        return AudioCapturePermission::Granted;
    case AVAuthorizationStatusDenied:
    case AVAuthorizationStatusRestricted:
        return AudioCapturePermission::Denied;
    case AVAuthorizationStatusNotDetermined:
        break;
    }

    return requesting.Load<platform::MemoryOrder::Acquire>() != 0
               ? AudioCapturePermission::Pending
               : AudioCapturePermission::NotDetermined;
}

Result<void> RequestAppleMicrophone(void* user) noexcept {
    const AudioCapturePermission current = QueryAppleMicrophone(user);
    if (current == AudioCapturePermission::Granted || current == AudioCapturePermission::Pending) {
        return Result<void>::Success();
    }

    if (BundleLacksUsageDescription()) {
        usageDescriptionMissing.Store<platform::MemoryOrder::Release>(1);
        Log::Warning(LogMiniaudioCapture,
                     "NSMicrophoneUsageDescription is missing from Info.plist; set "
                     "IosPackage.MicrophoneUsageDescription (the app would be terminated by the "
                     "system if it asked for the microphone)");
        return Result<void>::Success();
    }

    // 거부된 상태에서 다시 부르면 OS는 창 없이 곧바로 완료 블록을 부른다(상태는 Denied 그대로).
    requesting.Store<platform::MemoryOrder::Release>(1);
    @autoreleasepool {
        [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio
                                 completionHandler:^(BOOL) {
                                   requesting.Store<platform::MemoryOrder::Release>(0);
                                 }];
    }
    return Result<void>::Success();
}

} // namespace

AudioCapturePermissionApi PlatformCapturePermission() noexcept {
    AudioCapturePermissionApi api;
    api.query = &QueryAppleMicrophone;
    api.request = &RequestAppleMicrophone;
    api.runtimePrompt = true;
    return api;
}

void NoteCaptureOpenResult(ErrorCode result) noexcept {
    (void)result;
}

} // namespace rocks::audio::miniaudio_support
