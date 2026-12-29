#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeCurveUeLuts.h"
#include "PlumeModuleBench.h"

#include <Core/Guid.h>
#include <Platform/Memory.h>
#include <Plume/ColorCurvePort.generated.h>
#include <Plume/CurvePort.generated.h>
#include <Plume/PlumeCurveLutBake.h>
#include <Plume/PlumeEngineScriptIds.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/Vector2CurvePort.generated.h>
#include <Plume/Vector4CurvePort.generated.h>
#include <Plume/VectorCurvePort.generated.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU8e3 UE 저장 LUT 대조다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.9절·
// 9.11.12절): 엔진 원본을 가져와 생긴 포트 기본값(판 holder 객체)마다 LUT를 구워, 생성 헤더
// PlumeCurveUeLuts.h에 기록한 UE 에디터 패키지 저장 LUT(ShaderLUT·LUT 칸 넷)와 float 비트로
// 비교한다.
namespace rocks::plume_cook_test {

namespace {

// 생성 헤더의 원소 수다(다섯 스크립트의 커브 Input 노드 — 9.11.10절).
constexpr usize UeLutCount = 7;
static_assert(sizeof(CurveUeLuts) / sizeof(CurveUeLuts[0]) == UeLutCount);
// 엔진 원본 경로를 논리 패키지 경로로 바꾸는 머리다.
constexpr StringView UeLutPackageRoot = "/Engine/Plume/";

// UE 저장 LUT와 float 반올림 한 단위만큼 다른 기록이다(9.11.9절 규칙으로 가린 원인 — 개정 157).
// - 셋 모두 가중치 없는 Cubic 구간만 가진 커브다. Linear 키만 가진 나머지 넷은 비트가 같다.
// - UE 5.8 식(BuildLUT·EvalForTwoKeys·BezierInterp, /fp:precise·FMA 없음)으로 구운 값이 구운
//   쪽이고, 저장 LUT는 그 패키지를 마지막으로 저장한 빌드의 값이다. 그 빌드의 식은 재현하지
//   못했다(FMA 축약·double 중간값·Hermite·시간 식 변형 모두 불일치 — 9.11.12절 개정 157).
// - UE 5.8 에디터는 패키지를 읽을 때 LUT를 키에서 다시 굽고(NiagaraDataInterfaceCurveBase.cpp
//   Serialize 216 UpdateLUT(true)), 쿠킹은 그 값을 쓴다. 그래서 기준은 다시 구운 값이다.
// 시험은 이 기록들의 LUT 칸 넷·원소 수가 같고, 값마다 절대 차이가 UeLutRebakeMaxError 이하이며,
// 다른 값이 하나 이상인지 본다(생성 헤더를 새로 만들어 같아지면 이 테이블에서 뺀다).
struct UeLutRebake {
    StringView script;
    StringView input;
};

constexpr UeLutRebake UeLutRebakes[] = {
    {.script = "Modules/Spawn/Location/V2/ShapeLocation", .input = "LatheCurve"},
    {.script = "Modules/Update/SubUV/V2/SubUVAnimation", .input = "DefaultCurve"},
    {.script = "Modules/Update/SubUV/V2/SubUVAnimation", .input = "DefaultScaleCurve"},
};

// 다시 구운 값과 저장 값의 허용 절대 차이다: 2^-23(크기 1 근처 De Casteljau 중간값의 float 반올림
// 한 단위). 비트 거리로 재면 0 근처 값에서 32 ulp까지 커지므로 절대 차이로 잰다(개정 157).
constexpr float UeLutRebakeMaxError = 1.0f / 8388608.0f;

// record.script의 고정 id 표 줄이다(없으면 null).
const PlumeEngineScriptEntry* UeLutEntry(const PlumeCurveUeLut& record) noexcept {
    for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
        const StringView path = entry.packagePath;
        if (!path.StartsWith(UeLutPackageRoot)) {
            continue;
        }

        auto rest = path.TryMidBytes(UeLutPackageRoot.ByteCount());
        if (rest && rest.Value() == record.script) {
            return &entry;
        }
    }

    return nullptr;
}

// version 테이블에서 node 원소의 포트 객체 handle이다(없으면 null).
ObjectHandle UeLutPort(const PlumeScriptVersion& version, Guid node) noexcept {
    for (usize index = 0; index < version.portDefaults.Size(); ++index) {
        if (version.portDefaults[index].node == node) {
            return version.portDefaults[index].port.Handle();
        }
    }

    return ObjectHandle{};
}

// 포트 객체(class 이름 portClass)를 CurvePortBase로 읽어 fn(port)를 부른다. 모르는 class나 읽기
// 실패는 거짓이다.
template <class Fn>
bool UeLutWithPort(ModuleBench& bench, ObjectHandle handle, StringView portClass,
                   Fn&& fn) noexcept {
    ObjectRegistry& registry = bench.env.objects;
    const ObjectAccessContext access = registry.OwnerAccess();
    const auto read = [&]<class T>(T*) noexcept {
        auto borrowed = registry.Resolve<T>(access, handle);
        if (!borrowed) {
            return false;
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return false;
        }

        fn(static_cast<const CurvePortBase&>(*pointer.Value()));
        return true;
    };

    if (portClass == "CurvePort") {
        return read(static_cast<CurvePort*>(nullptr));
    }

    if (portClass == "Vector2CurvePort") {
        return read(static_cast<Vector2CurvePort*>(nullptr));
    }

    if (portClass == "VectorCurvePort") {
        return read(static_cast<VectorCurvePort*>(nullptr));
    }

    if (portClass == "Vector4CurvePort") {
        return read(static_cast<Vector4CurvePort*>(nullptr));
    }

    if (portClass == "ColorCurvePort") {
        return read(static_cast<ColorCurvePort*>(nullptr));
    }

    return false;
}

// handle이 커브 포트 class(UeLutWithPort가 읽는 다섯) 객체다 — 메시 포트 같은 다른 기본 포트
// 객체는 거짓이다.
bool UeLutIsCurvePort(ModuleBench& bench, ObjectHandle handle) noexcept {
    for (StringView portClass :
         {StringView("CurvePort"), StringView("Vector2CurvePort"), StringView("VectorCurvePort"),
          StringView("Vector4CurvePort"), StringView("ColorCurvePort")}) {
        if (UeLutWithPort(bench, handle, portClass, [](const CurvePortBase&) noexcept {})) {
            return true;
        }
    }

    return false;
}

// value의 IEEE 754 비트다(UE 기록과 비트로 비교).
uint32 UeLutBits(float value) noexcept {
    return plume_compiler_test::FloatBits(value);
}

// record가 UeLutRebakes에 있는가.
bool UeLutRebaked(const PlumeCurveUeLut& record) noexcept {
    for (const UeLutRebake& rebake : UeLutRebakes) {
        if (rebake.script == record.script && rebake.input == record.input) {
            return true;
        }
    }

    return false;
}

// 두 float의 절대 차이다.
float UeLutError(float left, float right) noexcept {
    return left > right ? left - right : right - left;
}

// 구운 lut가 record와 비트로 같은가(UeLutRebakes 기록은 값마다 절대 차이가 UeLutRebakeMaxError
// 이하이고 다른 값이 하나 이상). 어긋나면 첫 차이를 stderr에 찍는다.
bool UeLutSame(const PlumeCurveUeLut& record, const PlumeCurveLut& lut) noexcept {
    const uint32 fields[] = {UeLutBits(lut.minTime), UeLutBits(lut.maxTime),
                             UeLutBits(lut.invTimeRange), UeLutBits(lut.samplesMinusOne)};
    const uint32 expected[] = {record.minTime, record.maxTime, record.invTimeRange,
                               record.samplesMinusOne};
    for (usize index = 0; index < sizeof(fields) / sizeof(fields[0]); ++index) {
        if (fields[index] != expected[index]) {
            fprintf(stderr, "%.*s %.*s: LUT field %u is 0x%08X, UE stored 0x%08X\n",
                    static_cast<int>(record.script.ByteCount()), record.script.Data(),
                    static_cast<int>(record.input.ByteCount()), record.input.Data(),
                    static_cast<uint32>(index), fields[index], expected[index]);
            return false;
        }
    }

    if (lut.values.Size() != record.valueCount) {
        fprintf(stderr, "%.*s %.*s: LUT has %u values, UE stored %u\n",
                static_cast<int>(record.script.ByteCount()), record.script.Data(),
                static_cast<int>(record.input.ByteCount()), record.input.Data(),
                static_cast<uint32>(lut.values.Size()), static_cast<uint32>(record.valueCount));
        return false;
    }

    const bool rebaked = UeLutRebaked(record);
    usize differing = 0;
    for (usize index = 0; index < record.valueCount; ++index) {
        const uint32 bits = UeLutBits(lut.values[index]);
        if (bits == record.values[index]) {
            continue;
        }

        ++differing;
        const float stored = platform::BitCast<float>(record.values[index]);
        if (!rebaked || UeLutError(lut.values[index], stored) > UeLutRebakeMaxError) {
            fprintf(stderr, "%.*s %.*s: LUT value %u is 0x%08X, UE stored 0x%08X\n",
                    static_cast<int>(record.script.ByteCount()), record.script.Data(),
                    static_cast<int>(record.input.ByteCount()), record.input.Data(),
                    static_cast<uint32>(index), bits, record.values[index]);
            return false;
        }
    }

    if (rebaked && differing == 0) {
        fprintf(stderr, "%.*s %.*s: LUT now equals UE stored values, remove it from UeLutRebakes\n",
                static_cast<int>(record.script.ByteCount()), record.script.Data(),
                static_cast<int>(record.input.ByteCount()), record.input.Data());
        return false;
    }

    return true;
}

} // namespace

// 원소마다: 고정 id 표의 스크립트를 찾고, 그 판 테이블의 노드 원소가 기록한 class의 객체이며,
// 그 객체를 구운 LUT(UE 5.8 식 — PUD273)가 UE 저장 값과 비트가 같다(UeLutRebakes 기록은 절대
// 차이 2^-23 이내 — 개정 157).
TEST(PlumeCurvePort_UeStoredLuts) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    usize rebaked = 0;
    for (const PlumeCurveUeLut& record : CurveUeLuts) {
        rebaked += UeLutRebaked(record) ? 1 : 0;
        const PlumeEngineScriptEntry* entry = UeLutEntry(record);
        REQUIRE(entry != nullptr);
        auto node = TryParseGuid(record.node);
        REQUIRE(node);
        const ObjectHandle port = UeLutPort(bench.VersionOf(entry->id), node.Value());
        REQUIRE(!port.IsNull());
        bool same = false;
        const bool read =
            UeLutWithPort(bench, port, record.portClass, [&](const CurvePortBase& value) noexcept {
                const TangentCurve* curves[PlumeCurveMaxComponents] = {};
                const uint32 count = value.Curves(curves);
                auto lut = PlumeBakeCurveLut(Span<const TangentCurve* const>(curves, count),
                                             value.LutSettings());
                REQUIRE(lut);
                same = UeLutSame(record, lut.Value());
            });
        CHECK(read);
        CHECK(same);
    }

    // UeLutRebakes의 줄마다 기록이 하나다(오래된 줄이 남지 않음).
    CHECK(rebaked == sizeof(UeLutRebakes) / sizeof(UeLutRebakes[0]));
}

// 엔진 스크립트마다 판 테이블의 커브 포트 원소 수가 그 스크립트의 기록 수와 같다 — 커브 Input이
// 없는 스크립트에는 커브 원소가 없고, 합은 기록 수다(9.11.12절 PU8e3 — 다섯 스크립트 1·1·1·2·2).
// 메시 포트 같은 다른 기본 포트 객체(PU8g4f 메시 라이브러리)는 세지 않는다.
TEST(PlumeCurvePort_UeStoredLutsCoverPortDefaults) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    usize total = 0;
    for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
        usize records = 0;
        for (const PlumeCurveUeLut& record : CurveUeLuts) {
            records += UeLutEntry(record) == &entry ? 1 : 0;
        }

        const PlumeScriptVersion& version = bench.VersionOf(entry.id);
        usize defaults = 0;
        for (usize index = 0; index < version.portDefaults.Size(); ++index) {
            defaults += UeLutIsCurvePort(bench, version.portDefaults[index].port.Handle()) ? 1 : 0;
        }
        if (defaults != records) {
            fprintf(stderr, "%.*s: %zu curve port defaults, %zu UE LUT records\n",
                    static_cast<int>(entry.sourcePath.ByteCount()), entry.sourcePath.Data(),
                    defaults, records);
        }

        CHECK(defaults == records);
        total += defaults;
    }

    CHECK(total == UeLutCount);
}

} // namespace rocks::plume_cook_test

#endif
