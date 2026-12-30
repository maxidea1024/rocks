#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/World.h>
#include <World/WorldSubsystemCatalog.h>

// Subsystem catalog 시험이다(Docs/Design/EngineRuntime 40장 ERD135): 모듈 등록 순서대로
// 모으기·빼기, 모르는 token·남은 등록 경고, 키 중복 거부(다른 등록 AlreadyExists·같은 Span
// InvalidArgument), SubsystemCatalogOffer의 올리기·빼기와 catalog 없음 NotFound.
using namespace rocks;
namespace world_subsystem_catalog_tests_file {

namespace {

class CatalogAlpha final : public WorldSubsystem {};

class CatalogBeta final : public WorldSubsystem {};

class CatalogGamma final : public WorldSubsystem {};

// catalog 범주의 수준별 로그 수를 센다. 다른 범주(설치 때 앞선 시험이 버린 기록 수를 알리는 Log
// 범주 Warning 등)는 세지 않는다 — 실행 순서와 무관하게 같은 수가 나와야 한다.
class CatalogLogCapture final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != StringView(LogSubsystemCatalog.Name())) {
            return Result<void>::Success();
        }

        if (event.level == LogLevel::Warning) {
            ++warnings;
        } else if (event.level == LogLevel::Error) {
            ++errors;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
    uint32 errors = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다.
struct CatalogLogs {
    CatalogLogs() noexcept : logs(allocator, MakeConfig()) {
        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return capture.warnings;
    }

    uint32 Errors() noexcept {
        (void)logs.Pump();
        return capture.errors;
    }

    SystemAllocator allocator;
    CatalogLogCapture capture;
    LogSystem logs;
};

bool NamesAre(const Array<WorldSubsystemType>& types, Span<const StringView> expected) noexcept {
    if (types.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < types.Size(); ++index) {
        if (StringView(types[index].name) != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// 두 owner의 Add 순서대로 Collect하고, Remove 뒤에는 빠지며 남은 순서는 그대로다. 모르는 token
// Remove는 Warning이고 목록은 그대로다. 소멸 때 남은 owner는 Warning이다. Offer 도우미는 소멸 때
// 스스로 뺀다.
TEST(SubsystemCatalog_AddRemoveCollect) {
    CatalogLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    static const WorldSubsystemType first[] = {
        MakeSubsystemType<WorldSubsystem, CatalogAlpha>("Alpha"),
        MakeSubsystemType<WorldSubsystem, CatalogBeta>("Beta")};
    static const WorldSubsystemType second[] = {
        MakeSubsystemType<WorldSubsystem, CatalogGamma>("Gamma")};
    {
        WorldSubsystemCatalog catalog(allocator);
        CHECK(StringView(catalog.Kind()) == StringView("World"));
        auto a = catalog.Add("ModuleA", Span<const WorldSubsystemType>(first));
        auto b = catalog.Add("ModuleB", Span<const WorldSubsystemType>(second));
        REQUIRE(a && b && a.Value().IsValid() && b.Value().value != a.Value().value);
        CHECK(catalog.OfferCount() == 2);
        CHECK(catalog.OwnerOf(SubsystemKeyOf<CatalogBeta>()) == StringView("ModuleA"));
        CHECK(catalog.OwnerOf(SubsystemKeyOf<CatalogGamma>()) == StringView("ModuleB"));

        Array<WorldSubsystemType> collected(allocator);
        REQUIRE(catalog.Collect(collected));
        const StringView all[] = {"Alpha", "Beta", "Gamma"};
        CHECK(NamesAre(collected, Span<const StringView>(all)));

        catalog.Remove(a.Value());
        collected.Clear();
        REQUIRE(catalog.Collect(collected));
        const StringView rest[] = {"Gamma"};
        CHECK(NamesAre(collected, Span<const StringView>(rest)));
        CHECK(catalog.OwnerOf(SubsystemKeyOf<CatalogAlpha>()).IsEmpty());

        // 모르는 token(이미 뺀 것)은 Warning이고 목록은 그대로다.
        const uint32 before = logs.Warnings();
        catalog.Remove(a.Value());
        CHECK(logs.Warnings() == before + 1);
        CHECK(catalog.OfferCount() == 1);

        // Offer 도우미: 올리고, 소멸 때 뺀다.
        {
            SubsystemCatalogOffer<WorldSubsystemCatalog> offer;
            REQUIRE(offer.Offer(&catalog, "ModuleC", Span<const WorldSubsystemType>(first)));
            CHECK(catalog.OfferCount() == 2);
            CHECK(offer.Offer(&catalog, "ModuleC", Span<const WorldSubsystemType>(first)).Error() ==
                  ErrorCode::InvalidArgument);
        }

        CHECK(catalog.OfferCount() == 1);
    }

    // 소멸 때 남은 ModuleB가 Warning 하나다. Error는 두 번째 Offer 하나다.
    CHECK(logs.Warnings() == 2);
    CHECK(logs.Errors() == 1);
}

// 다른 등록이 같은 키를 올리면 AlreadyExists이고 첫 등록이 남는다. 같은 Span 안 중복·create 없는
// 항목은 InvalidArgument이고 아무것도 오르지 않는다. catalog가 없으면 Offer가 NotFound다. 모두
// Error 로그를 남긴다.
TEST(SubsystemCatalog_DuplicateKeyRejected) {
    CatalogLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    WorldSubsystemCatalog catalog(allocator);
    static const WorldSubsystemType first[] = {
        MakeSubsystemType<WorldSubsystem, CatalogAlpha>("Alpha")};
    static const WorldSubsystemType clash[] = {
        MakeSubsystemType<WorldSubsystem, CatalogBeta>("Beta"),
        MakeSubsystemType<WorldSubsystem, CatalogAlpha>("AlphaAgain")};
    static const WorldSubsystemType twice[] = {
        MakeSubsystemType<WorldSubsystem, CatalogGamma>("Gamma"),
        MakeSubsystemType<WorldSubsystem, CatalogGamma>("GammaAgain")};
    WorldSubsystemType noCreate[] = {MakeSubsystemType<WorldSubsystem, CatalogGamma>("Gamma")};
    noCreate[0].create = nullptr;

    auto a = catalog.Add("ModuleA", Span<const WorldSubsystemType>(first));
    REQUIRE(a);
    CHECK(catalog.Add("ModuleB", Span<const WorldSubsystemType>(clash)).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(catalog.Add("ModuleA", Span<const WorldSubsystemType>(first)).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(catalog.Add("ModuleC", Span<const WorldSubsystemType>(twice)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(catalog.Add("ModuleD", Span<const WorldSubsystemType>(noCreate, 1)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 4);
    CHECK(catalog.OfferCount() == 1);
    CHECK(catalog.OwnerOf(SubsystemKeyOf<CatalogAlpha>()) == StringView("ModuleA"));
    CHECK(catalog.OwnerOf(SubsystemKeyOf<CatalogBeta>()).IsEmpty());

    SubsystemCatalogOffer<WorldSubsystemCatalog> missing;
    CHECK(missing.Offer(nullptr, "ModuleE", Span<const WorldSubsystemType>(first)).Error() ==
          ErrorCode::NotFound);
    CHECK(logs.Errors() == 5);
    catalog.Remove(a.Value());
}

} // namespace world_subsystem_catalog_tests_file
