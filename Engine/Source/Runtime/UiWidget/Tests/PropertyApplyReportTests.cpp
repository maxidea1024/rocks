#include "WarningCapture.h"

#include <Core/Memory/SystemAllocator.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Effects/BackgroundBlur.h>
#include <UiWidget/Core/PropertyApplyReport.h>
#include <UiWidget/Effects/BackgroundBlurWidget.generated.h>
#include <UiWidget/Effects/OffscreenLayerWidget.generated.h>

// 적용 보고 시험이다(Docs/Design/UiToolkit 46.7절 — WM6): setter를 거치지 않은 값(경로 쓰기로
// 흉내 낸 Details 편집·손으로 고친 애셋)을 Element가 거부하면 위젯마다 Warning 한 번이고, 바로잡힌
// 뒤 다시 잘못되면 다시 알린다.

namespace rocks::ui {

namespace {

// 시험 화면 크기다.
constexpr Vec2 ApplyScreenSize{320, 240};
// 경로 쓰기로 넣는 범위 밖 고정 흐림 반경이다.
constexpr int32 OutOfRangeBlurKernel = MaxBlurKernelSize + 45;

struct ApplyBench {
    ApplyBench() noexcept
        : types(allocator), modules(types, allocator), registered(RegisterWidgetTypes(modules)),
          objects(allocator, types, {0x415050, 1}), access(objects.OwnerAccess()) {
    }

    bool Write(ObjectHandle handle, StringView field, const FieldValue& value) noexcept {
        PropertyPathBuffer path;
        if (!ParsePropertyPath(objects, access, handle, field, path)) {
            return false;
        }

        return static_cast<bool>(PathWrite(objects, access, handle, path.View(), value));
    }

    bool WriteBool(ObjectHandle handle, StringView field, bool flag) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Bool;
        value.boolean = flag;
        return Write(handle, field, value);
    }

    bool WriteUInt(ObjectHandle handle, StringView field, uint32 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::UInt32;
        value.unsignedInteger = number;
        return Write(handle, field, value);
    }

    bool WriteInt(ObjectHandle handle, StringView field, int32 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        return Write(handle, field, value);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    ObjectRegistry objects;
    ObjectAccessContext access;
};

// 칠한 흐림 상자의 커널이다(칠하기 실패면 범위 밖 값).
int32 PaintedKernel(Allocator& allocator, const SharedPtr<Element>& element) noexcept {
    PaintList list(allocator);
    if (!element->Arrange(Geometry::Root(ApplyScreenSize, {})) || !element->Paint(list, 0) ||
        list.Boxes().Size() != 1) {
        return MaxBlurKernelSize + 1;
    }

    return list.Boxes()[0].blurKernel;
}

} // namespace

TEST(UiWidget_PropertyApplyReportCollectsFailures) {
    PropertyApplyReport report;
    CHECK(report.IsClean());
    report.Check("ok", Result<void>::Success());
    CHECK(report.IsClean());
    report.Check("first", Result<void>::Failure(ErrorCode::Busy));
    report.Corrected("second");
    REQUIRE(report.Entries().Size() == 2);
    CHECK(report.Entries()[0].field == StringView("first"));
    CHECK(report.Entries()[0].error == ErrorCode::Busy);
    CHECK(report.Entries()[1].field == StringView("second"));
    CHECK(report.Entries()[1].error == ErrorCode::InvalidArgument);
    CHECK(report.OverflowCount() == 0);

    // 칸을 넘친 실패는 수만 센다.
    for (usize index = 0; index < MaxApplyReportEntries + 1; ++index) {
        report.Corrected("more");
    }

    CHECK(report.Entries().Size() == MaxApplyReportEntries);
    CHECK(report.OverflowCount() == 3);
    CHECK(!report.IsClean());
}

TEST(UiWidget_OffscreenLayerDirectValueFailureWarnsOnce) {
    ApplyBench bench;
    REQUIRE(bench.registered);
    ObjectAccessScope scope(bench.access);
    auto object = bench.objects.NewObject<OffscreenLayerWidget>(
        bench.access, GeneratedType<OffscreenLayerWidget>::Id());
    REQUIRE(object);
    const ObjectHandle handle = object.Value().Handle();
    auto borrowed = bench.objects.ResolveForWrite<OffscreenLayerWidget>(bench.access, handle);
    REQUIRE(borrowed);
    auto* widget = borrowed.Value().Get().Value();
    // 만든 Element를 쥐어 둔다(위젯은 약한 참조만 가지므로 놓으면 setter가 다시 적용할 곳이 없다).
    SharedPtr<Element> live;
    const auto rebuild = [&]() noexcept {
        widget->ReleaseElements();
        live = {};
        auto element = widget->TakeElement(bench.objects);
        if (!element) {
            return false;
        }

        live = Move(element.Value());
        return true;
    };

    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    // phase는 phaseCount(1)보다 작아야 한다 — 필드 하나만 보는 경로 쓰기는 받고 Element가 거부한다.
    // 처음 만들 때 한 번, 다시 만들어도 더 알리지 않는다.
    REQUIRE(bench.WriteUInt(handle, "phase", 3));
    REQUIRE(rebuild());
    REQUIRE(rebuild());
    CHECK(warnings.UiWarnings() == 1);
    // 바로잡으면(phaseCount를 늘림) 다시 무장하고, 다시 잘못되면 또 알린다.
    REQUIRE(bench.WriteUInt(handle, "phaseCount", 4));
    REQUIRE(rebuild());
    CHECK(warnings.UiWarnings() == 1);
    REQUIRE(bench.WriteUInt(handle, "phase", 4));
    REQUIRE(rebuild());
    CHECK(warnings.UiWarnings() == 2);

    // 다시 무장은 Element 만들기 때만이다: 바로잡은 뒤 깨끗한 setter 다시 적용은 무장하지 않으므로,
    // 살아 있는 Element에 다시 잘못된 값이 들어가도 더 알리지 않고, 깨끗한 만들기 뒤에는 다시
    // 알린다.
    REQUIRE(bench.WriteUInt(handle, "phase", 1));
    REQUIRE(widget->SetEffectTint({1, 1, 1, 1}));
    REQUIRE(bench.WriteUInt(handle, "phase", 7));
    REQUIRE(widget->SetEffectTint({1, 1, 1, 0.5f}));
    CHECK(warnings.UiWarnings() == 2);
    REQUIRE(bench.WriteUInt(handle, "phase", 1));
    REQUIRE(rebuild());
    REQUIRE(bench.WriteUInt(handle, "phase", 7));
    REQUIRE(widget->SetEffectTint({1, 1, 1, 1}));
    CHECK(warnings.UiWarnings() == 3);
}

// 흐림 반경 토글·값을 경로로 쓰면(Details·애셋 경로) 다시 만든 Element가 따른다. 범위 밖 고정
// 값은 이전 커널을 남기고 한 번 알린다.
TEST(UiWidget_BackgroundBlurDirectRadiusFollowsToggle) {
    ApplyBench bench;
    REQUIRE(bench.registered);
    ObjectAccessScope scope(bench.access);
    auto object = bench.objects.NewObject<BackgroundBlurWidget>(
        bench.access, GeneratedType<BackgroundBlurWidget>::Id());
    REQUIRE(object);
    const ObjectHandle handle = object.Value().Handle();
    auto borrowed = bench.objects.ResolveForWrite<BackgroundBlurWidget>(bench.access, handle);
    REQUIRE(borrowed);
    auto* widget = borrowed.Value().Get().Value();
    REQUIRE(widget->SetStrength(4));
    const auto rebuilt = [&]() noexcept {
        widget->ReleaseElements();
        auto element = widget->TakeElement(bench.objects);
        return element ? PaintedKernel(bench.allocator, element.Value()) : MaxBlurKernelSize + 1;
    };

    test::WarningCapture warnings;
    REQUIRE(warnings.started);
    REQUIRE(bench.WriteInt(handle, "blurRadius", 9));
    CHECK(rebuilt() == AutoBlurKernelSize);
    REQUIRE(bench.WriteBool(handle, "overrideBlurRadius", true));
    CHECK(rebuilt() == 9);
    CHECK(widget->IsBlurRadiusOverridden());
    REQUIRE(bench.WriteBool(handle, "overrideBlurRadius", false));
    CHECK(rebuilt() == AutoBlurKernelSize);
    CHECK(warnings.UiWarnings() == 0);

    // 범위 밖 고정 값: 살아 있는 Element는 이전 커널(9)을 지키고 Warning 한 번이다. 새로 만든
    // Element는 반경을 받지 못해 Element 기본(자동)이고 더 알리지 않는다.
    REQUIRE(bench.WriteBool(handle, "overrideBlurRadius", true));
    widget->ReleaseElements();
    auto live = widget->TakeElement(bench.objects);
    REQUIRE(live);
    CHECK(PaintedKernel(bench.allocator, live.Value()) == 9);
    REQUIRE(bench.WriteInt(handle, "blurRadius", OutOfRangeBlurKernel));
    // 실행 중 setter가 살아 있는 Element에 모든 값을 다시 넣는다.
    REQUIRE(widget->SetStrength(5));
    CHECK(PaintedKernel(bench.allocator, live.Value()) == 9);
    CHECK(warnings.UiWarnings() == 1);
    CHECK(rebuilt() == AutoBlurKernelSize);
    CHECK(warnings.UiWarnings() == 1);
}

} // namespace rocks::ui
