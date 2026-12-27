#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <TerrainTools/Files/TerrainEncodedFile.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/Files/TerrainSampleFormat.h>
#include <TestSupport/Test.h>
#include <TestSupport/TestGate.h>

namespace rocks::test::terrain_editor::import_support {

// 값 읽기를 멈춰 둘 수 있는 weight 형식이다(확장자 "hold"). 크기를 여는 것은 기다리지 않는다.
// 이름이 "Slow.hold"로 끝나면 값을 읽을 때 proceed가 열릴 때까지 기다리고, "Bad.hold"면 쓰기와 값
// 읽기가 실패한다. 크기는 size 하나이고 값은 모두 value다.
class GatedWeightFormat final : public TerrainWeightFileFormat {
public:
    static constexpr StringView Extension{"hold"};
    static constexpr StringView Problem{"The test weight format refuses this file."};

    GatedWeightFormat(TestGate& arrived, TestGate& proceed, const TerrainFileSize& size,
                      uint8 value) noexcept
        : arrived_(arrived), proceed_(proceed), size_(size), value_(value) {
    }

    Text Description() const noexcept override {
        return Text::FromValue("Hold");
    }

    Span<const StringView> Extensions() const noexcept override {
        return Span<const StringView>(&Extension, 1);
    }

    TerrainFileReport ReadSizes(platform::FileSystem&, StringView,
                                Array<TerrainFileSize>& sizes) const noexcept override {
        sizes.Clear();
        CHECK(sizes.TryPushBack(size_));
        return {};
    }

    TerrainFileReport Read(platform::FileSystem&, StringView path, const TerrainFileSize& size,
                           Array<uint8>& values) const noexcept override {
        values.Clear();
        if (path.EndsWith("Slow.hold")) {
            arrived_.Open();
            proceed_.Wait();
        }

        if (path.EndsWith("Bad.hold")) {
            return TerrainFileReport::Error(ErrorCode::Unsupported, Text::FromValue(Problem));
        }

        CHECK(values.TryResize(size.Count()));
        for (uint8& value : values) {
            value = value_;
        }

        return {};
    }

    bool CanWrite() const noexcept override {
        return true;
    }

    TerrainFileReport Encode(StringView path, const TerrainFileSize&, Span<const uint8> values,
                             Array<TerrainEncodedFile>& encoded) const noexcept override {
        encoded.Clear();
        if (path.EndsWith("Bad.hold")) {
            return TerrainFileReport::Error(ErrorCode::Unsupported, Text::FromValue(Problem));
        }

        TerrainEncodedFile file;
        CHECK(file.path.TryAssign(path) && file.bytes.TryAppend(values));
        CHECK(encoded.TryPushBack(Move(file)));
        return {};
    }

private:
    TestGate& arrived_;
    TestGate& proceed_;
    TerrainFileSize size_;
    uint8 value_;
};

// 시험이 중간에 끝나도 멈춘 읽기를 보내 준다. 읽는 쪽보다 뒤에 만들어 먼저 부서지게 한다.
struct OpenWeightGateOnExit {
    ~OpenWeightGateOnExit() {
        gate.Open();
    }

    TestGate& gate;
};

} // namespace rocks::test::terrain_editor::import_support

#endif // ROCKS_WITH_EDITOR_DATA
