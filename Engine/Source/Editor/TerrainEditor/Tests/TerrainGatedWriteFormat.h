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
#include <TerrainTools/Files/TerrainHeightFileFormat.h>
#include <TestSupport/Test.h>
#include <TestSupport/TestGate.h>

namespace rocks::test::terrain_editor::import_support {

// 쓰기를 멈춰 둘 수 있는 높이 형식이다(확장자 "held", 읽지는 못한다). 이름이 "Slow.held"로 끝나면
// proceed가 열릴 때까지 기다리고, "Bad.held"면 실패한다. 파일은 높이를 그대로 이은 byte다.
class GatedWriteFormat final : public TerrainHeightFileFormat {
public:
    static constexpr StringView Extension{"held"};
    static constexpr StringView Problem{"The test format refuses this file."};

    GatedWriteFormat(TestGate& arrived, TestGate& proceed) noexcept
        : arrived_(arrived), proceed_(proceed) {
    }

    Text Description() const noexcept override {
        return Text::FromValue("Held");
    }

    Span<const StringView> Extensions() const noexcept override {
        return Span<const StringView>(&Extension, 1);
    }

    TerrainFileReport ReadSizes(platform::FileSystem&, StringView,
                                Array<TerrainFileSize>& sizes) const noexcept override {
        sizes.Clear();
        return TerrainFileReport::Error(ErrorCode::Unsupported, Text::FromValue(Problem));
    }

    TerrainFileReport ReadHeights(platform::FileSystem&, StringView, const TerrainFileSize&,
                                  Array<uint16>& heights) const noexcept override {
        heights.Clear();
        return TerrainFileReport::Error(ErrorCode::Unsupported, Text::FromValue(Problem));
    }

    bool CanWrite() const noexcept override {
        return true;
    }

    TerrainFileReport EncodeHeights(StringView path, const TerrainFileSize&,
                                    Span<const uint16> heights,
                                    Array<TerrainEncodedFile>& encoded) const noexcept override {
        encoded.Clear();
        if (path.EndsWith("Slow.held")) {
            arrived_.Open();
            proceed_.Wait();
        }

        if (path.EndsWith("Bad.held")) {
            return TerrainFileReport::Error(ErrorCode::Unsupported, Text::FromValue(Problem));
        }

        const Span<const uint8> bytes(reinterpret_cast<const uint8*>(heights.Data()),
                                      heights.Size() * sizeof(uint16));
        TerrainEncodedFile file;
        CHECK(file.path.TryAssign(path) && file.bytes.TryAppend(bytes));
        CHECK(encoded.TryPushBack(Move(file)));
        return {};
    }

private:
    TestGate& arrived_;
    TestGate& proceed_;
};

// 시험이 중간에 끝나도 멈춘 쓰기를 보내 준다. 쓰는 쪽보다 뒤에 만들어 먼저 부서지게 한다.
struct OpenWriteGateOnExit {
    ~OpenWriteGateOnExit() {
        gate.Open();
    }

    TestGate& gate;
};

} // namespace rocks::test::terrain_editor::import_support

#endif // ROCKS_WITH_EDITOR_DATA
