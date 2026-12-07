/* Rocks glue for miniaudio on iOS (Docs/Design/IosPlatform.ko.md section 6). The iOS backend of
   miniaudio uses AVAudioSession from AVFoundation, which is an Objective-C API, so the single-file
   implementation is compiled as Objective-C here instead of MiniaudioGlue.c. The configuration
   defines are the same (ThirdParty.json). Miniaudio.Build.cs picks this unit for iOS only. */
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
