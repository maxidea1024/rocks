#pragma once

#include "../../../Runtime/Font/Tests/FontManagerRig.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <TargetProfiles/TargetProfile.h>

// 글꼴 쿠킹 처리기 시험의 환경이다(Docs/Design/Font 14.11절).
namespace rocks::font_cook_test {

inline constexpr const char* RobotoPath =
    "Engine/Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/"
    "Roboto-Regular.ttf";
inline constexpr const char* CollectionPath =
    "Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/Roboto-NotoNaskhArabic.ttc";

// 쿠킹 한 번의 결과다. asset은 FontManagerRig가 그대로 로드한다.
struct CookOutput {
    explicit CookOutput(Allocator& allocator) noexcept : asset(allocator) {
    }

    ErrorCode error = ErrorCode::None;
    AssetDiagnostic failure;
    font_test::CookedAsset asset;
};

struct CookChoices {
    // null이면 메모리에 쓴다.
    PackageSink* sink = nullptr;
    // 거짓이면 sidecar 출력이 없다.
    bool sidecar = true;
    // null이면 rig의 할당기다.
    Allocator* allocator = nullptr;
};

// FontAssetScene의 face와 글꼴을 쿠킹 처리기로 쿠킹한다. 프로파일은 화면이 있는 Windows다.
struct FontCookRig {
    FontCookRig() noexcept;

    // face에 path의 글꼴 파일과 하위 face 수를 넣는다.
    bool SetFile(const char* path, int32 subFaceCount) noexcept;
    bool SetBytes(Span<const uint8> bytes, int32 subFaceCount) noexcept;
    // 화면이 없는 서버 프로파일로 바꾼다.
    void UseServerProfile() noexcept;

    CookOutput Cook(const CookProcessor& processor, uint64 id, ObjectHandle package,
                    const CookChoices& choices = {}) noexcept;
    CookOutput CookFace(const CookChoices& choices = {}) noexcept;
    CookOutput CookFont(const CookChoices& choices = {}) noexcept;

    font_test::FontAssetScene scene;
    MemoryBulkSource bulk;
    // face에 넣은 글꼴 파일이다.
    Array<uint8> file;
    TargetProfile profile;
    AssetIndexEntry entry;
    bool ready = false;
};

// 사는 동안 FontTools의 Error와 Warning 로그를 따로 센다.
class FontCookLogs {
public:
    FontCookLogs() noexcept;

    // 처음부터 지금까지 센 Error의 수다.
    uint32 Count() noexcept;
    // 처음부터 지금까지 센 Warning의 수다.
    uint32 Warnings() noexcept;

private:
    class Counter final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override;

        uint32 count = 0;
        uint32 warnings = 0;
    };

    static LogSystemConfig Config() noexcept;

    Counter counter_;
    SystemAllocator allocator_;
    LogSystem logs_;
    LogInstallScope installed_;
};

} // namespace rocks::font_cook_test
