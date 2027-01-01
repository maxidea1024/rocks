#pragma once

#include "../../Font/Tests/FontManagerRig.h"
#include "../../WorldIntegration/Tests/RenderSceneTestSupport.h"

#include <Core/Text/StringView.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Localization/TextContext.h>
#include <WorldText/TextRenderComponent.generated.h>
#include <WorldText/TextRenderComponent.h>
#include <WorldText/TextRenderSubsystem.h>
#include <WorldText/WorldTextModule.h>

// 쿠킹한 글꼴을 읽어 그리는 월드 글자 시험의 환경이다(Docs/Design/Font 18.11절). 읽는 순서와
// 프레임은 모두 시험이 정한다.
namespace rocks::text_render_test {

using namespace rocks::test::render_scene_test_support;

// 시험 글꼴 넷과 페이지 둘이 든 에디터 패키지들이다. 글자는 다음과 같다(화소).
//   'A' 폭 9, 칸 8 × 10, 페이지 0      'C' 폭 9, 칸 8 × 10, 페이지 0(다른 자리)
//   'B' 폭 7, 칸 6 × 10, 페이지 1      ' ' 폭 4, 칸 없음
//   그 밖 폭 6, 칸 5 × 5, 페이지 0
struct TestFonts : font_test::FontAssetScene {
    // 높이 16화소다(FontAssetScene의 font).
    static constexpr uint64 Plain = FontPackage;
    static constexpr uint64 SecondPage = 0x0f04;
    // 글자는 Plain과 같고 높이가 32화소다.
    static constexpr uint64 Tall = 0x0f05;
    static constexpr uint64 OnDemand = 0x0f06;
    // ValidateFont가 거부한다(없는 페이지를 가리키는 문자).
    static constexpr uint64 Broken = 0x0f07;

    // heightScale은 Plain의 높이에 곱한다(다시 저장한 판).
    explicit TestFonts(float heightScale = 1.0f) noexcept;

    // 에디터 패키지에 든 글꼴이다. 없는 id면 null이다.
    ObjectHandle FontObject(uint64 id) const noexcept;
    // 쿠킹한 패키지들이다. 실패하면 비어 있다.
    Array<font_test::CookedAsset> Cook() noexcept;

private:
    struct Extra {
        uint64 id = 0;
        RootRef<Object> package;
        ObjectHandle asset;
    };

    void Fill(ObjectHandle target, float height, ObjectHandle otherPage) noexcept;

    Extra extras_[4];
};

// 시험이 문맥을 바꾸는 공급자다.
class SwitchingTextProvider final : public TextContextProvider {
public:
    TextContextSnapshot Acquire() const noexcept override {
        return context;
    }

    MulticastDelegate<void(uint64)>& OnTextRevisionChanged() noexcept override {
        return changed_;
    }

    // 원문의 글자를 바꾸고 늘이는 언어다.
    bool UsePseudo() noexcept;

    TextContextSnapshot context = TextContextSnapshot::Source();

private:
    SystemAllocator allocator_;
    MulticastDelegate<void(uint64)> changed_{allocator_};
};

// 살아 있는 동안 WorldText 기록의 Warning과 Error를 센다.
class ProblemLogs final : RuntimeLogSink {
public:
    ProblemLogs() noexcept;
    ~ProblemLogs() override;

    // 앞서 부른 뒤에 남은 수다.
    uint32 Take() noexcept;

    bool ready = false;

private:
    Result<void> Write(const LogEvent& event) noexcept override;

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    SystemAllocator allocator_;
    LogSystem logs_;
    LogInstallScope installed_;
    uint32 count_ = 0;
};

struct TextBenchOptions {
    WorldKind kind = WorldKind::Game;
    // 거짓이면 렌더러가 없다(전용 서버).
    bool drawn = true;
    // 거짓이면 TextRenderSubsystem이 없다.
    bool withSubsystem = true;
    bool refreshable = false;
};

// 렌더 장면이 있는 World와 원점의 글자 컴포넌트 하나다. 글은 "AB"다.
//
// 사용 예:
//   TextBench bench;
//   REQUIRE(bench.Begin() && bench.SetFont(TestFonts::Plain) && bench.Settle());
//   CHECK(bench.Size() == Vec3d(0.0, 26.0, 26.0));
class TextBench {
public:
    TextBench() noexcept : cooked(fonts.Cook()) {
    }
    ~TextBench();
    TextBench(const TextBench&) = delete;
    TextBench& operator=(const TextBench&) = delete;

    bool Begin(const TextBenchOptions& options = {}) noexcept;

    // id가 0이면 비운다.
    bool SetFont(uint64 id) noexcept;
    bool SetText(StringView text) noexcept;
    // 부탁한 글꼴을 모두 읽고 한 프레임을 돈다.
    bool Settle() noexcept;
    // 한 프레임을 만들고 렌더러가 받아들인다. 바뀐 것은 changes에 남는다.
    bool Frame() noexcept;

    template <class Body>
    bool Do(Body&& body) noexcept {
        return rig.world->With<TextRenderComponent>(component, body).IsOk();
    }

    Vec3d Size() noexcept;
    ComponentBounds Bounds() noexcept;
    SharedPtr<SceneMesh> Drawn() noexcept;

    // fonts와 cooked는 AssetManager보다 오래 산다.
    TestFonts fonts;
    Array<font_test::CookedAsset> cooked;
    font_test::FontManagerRig assets;
    SceneRig rig;
    ObjectHandle actor;
    ObjectHandle component;
    RenderSceneFrame frame;
    const render::SceneChangeList* changes = nullptr;

private:
    bool BuildFrame() noexcept;

    static constexpr usize ExtraSubsystemCount = 2;

    WorldSubsystemType subsystems_[SceneRigSubsystemCount + ExtraSubsystemCount];
    bool drawn_ = true;
};

} // namespace rocks::text_render_test
