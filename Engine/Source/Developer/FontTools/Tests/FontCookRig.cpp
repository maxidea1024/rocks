#include "FontCookRig.h"
#include "../../../Runtime/TextLayoutBackend/Tests/TextLibrariesTestSupport.h"

#include <FontTools/FontCook.h>
#include <FontTools/FontFaceCook.h>
#include <TestSupport/Test.h>

namespace rocks::font_cook_test {

FontCookRig::FontCookRig() noexcept
    : bulk(scene.env.allocator), file(scene.env.allocator), profile(scene.env.allocator),
      entry(scene.env.allocator) {
    String backend(scene.env.allocator);
    ready = scene.ready && profile.id.TryAssign("Windows") && backend.TryAssign("D3D12") &&
            profile.graphicsBackends.TryPushBack(Move(backend)) &&
            entry.path.TryAssign("/Game/Fonts/Test");
}

bool FontCookRig::SetFile(const char* path, int32 subFaceCount) noexcept {
    Array<uint8> bytes(scene.env.allocator);
    return textlayouttest::ReadTestFile(path, bytes) && SetBytes(bytes.View(), subFaceCount);
}

bool FontCookRig::SetBytes(Span<const uint8> bytes, int32 subFaceCount) noexcept {
    Array<uint8> copy(scene.env.allocator);
    if (!copy.TryAppend(bytes)) {
        return false;
    }

    auto added = bulk.AddCopy(bytes);
    if (!added) {
        return false;
    }

    file = Move(copy);
    scene.EditFace().sourceData = added.Value();
    scene.EditFace().subFaceCount = subFaceCount;
    return true;
}

void FontCookRig::UseServerProfile() noexcept {
    profile.graphicsBackends.Clear();
}

CookOutput FontCookRig::Cook(const CookProcessor& processor, uint64 id, ObjectHandle package,
                             const CookChoices& choices) noexcept {
    Allocator& allocator = scene.env.allocator;
    // 로더 시험의 매니페스트가 이 값들로 패키지를 확인한다.
    const PackageWriteOptions expected = asset_test::CookedOptions();
    MemoryPackageSink sink(allocator);
    MemoryPackageSink sidecar(allocator);
    CookOutput out(allocator);
    out.asset.id = id;
    entry.id = asset_test::FixedId(id);
    CookContext context;
    context.allocator = choices.allocator != nullptr ? choices.allocator : &allocator;
    context.registry = &scene.Registry();
    context.access = scene.Registry().OwnerAccess();
    context.package = package;
    context.entry = &entry;
    context.profile = &profile;
    context.profileSettings = expected.profileSettings;
    context.cookerVersion = expected.cookerVersion;
    context.bulkSource = &bulk;
    context.sink = choices.sink != nullptr ? choices.sink : &sink;
    context.sidecar = choices.sidecar ? &sidecar : nullptr;
    context.failure = &out.failure;
    const Result<void> cooked = processor.Cook(context);
    out.error = cooked ? ErrorCode::None : cooked.Error();
    if (cooked) {
        out.asset.package = sink.Take();
        out.asset.sidecar = sidecar.Take();
    }

    return out;
}

CookOutput FontCookRig::CookFace(const CookChoices& choices) noexcept {
    return Cook(FontFaceCookProcessor(), font_test::FontAssetScene::FacePackage,
                scene.packages[0].Handle(), choices);
}

CookOutput FontCookRig::CookFont(const CookChoices& choices) noexcept {
    return Cook(FontCookProcessor(), font_test::FontAssetScene::FontPackage,
                scene.packages[2].Handle(), choices);
}

FontCookLogs::FontCookLogs() noexcept : logs_(allocator_, Config()), installed_(logs_) {
    CHECK(logs_.Start().IsOk() && logs_.AddSink(counter_).IsOk());
}

uint32 FontCookLogs::Count() noexcept {
    (void)logs_.Pump();
    return counter_.count;
}

uint32 FontCookLogs::Warnings() noexcept {
    (void)logs_.Pump();
    return counter_.warnings;
}

LogSystemConfig FontCookLogs::Config() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    return config;
}

Result<void> FontCookLogs::Counter::Write(const LogEvent& event) noexcept {
    if (event.category == "FontTools") {
        count += event.level == LogLevel::Error ? 1u : 0u;
        warnings += event.level == LogLevel::Warning ? 1u : 0u;
    }

    return Result<void>::Success();
}

} // namespace rocks::font_cook_test
