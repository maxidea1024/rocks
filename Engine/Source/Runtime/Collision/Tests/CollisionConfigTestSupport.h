#pragma once

#include <Base/InitializerList.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionSettings.h>
#include <Collision/CollisionTypes.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 충돌 설정을 읽은 설정 문맥이다. 엔진이 싣는 profile로 World를 시험할 때도 쓴다.
//
// 사용 예:
//   CollisionConfig config;
//   StringBuilder<> text(allocator);
//   REQUIRE(ExtractCollisionSection(allocator, text) && config.AddEngineLayer(text.View()) &&
//           config.Context().Sync());
//   worldDesc.settings = &config.Context();
namespace rocks::test::collision {

inline constexpr const char* EngineConfigPath = "Engine/Config/Engine.json5";

inline bool ReadFile(const char* path, Array<uint8>& out) noexcept {
    platform::File file;
    if (!file.Open(path, platform::FileOpenMode::ReadExisting)) {
        return false;
    }

    uint64 size = 0;
    bool ok = static_cast<bool>(file.Size(size)) &&
              static_cast<bool>(out.TryResize(static_cast<usize>(size)));
    if (ok && size != 0) {
        ok = static_cast<bool>(file.ReadExact(out.Data(), static_cast<usize>(size)).status);
    }

    const bool closed = static_cast<bool>(file.Close());
    return ok && closed;
}

// Engine/Config/Engine.json5에서 "Collision" 섹션만 떼어 `{ "Collision": … }` 문서로 쓴다. 다른
// 섹션의 설정 struct를 이 시험에 등록하지 않아도 되게 한다.
inline bool ExtractCollisionSection(Allocator& allocator, StringBuilderBase& out) noexcept {
    Array<uint8> bytes(allocator);
    if (!ReadFile(EngineConfigPath, bytes)) {
        return false;
    }

    JsonDocument document(allocator);
    JsonReadOptions options;
    options.allowLineComments = true;
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    if (!document.Parse(text, options).Succeeded()) {
        return false;
    }

    const JsonValue section = document.Root().Find("Collision");
    if (!section.IsObject()) {
        return false;
    }

    JsonWriter writer(out);
    return writer.BeginObject().IsOk() && writer.Key("Collision").IsOk() &&
           writer.Value(section).IsOk() && writer.EndObject().IsOk() && writer.Finish().IsOk();
}

// Collision 타입과 충돌 설정을 등록한 설정 fixture다.
struct CollisionConfig {
    config::ConfigFixture fixture;

    CollisionConfig() noexcept {
        REQUIRE(RegisterCollisionTypes(fixture.registration));
        REQUIRE(fixture.Context().RegisterSettings<CollisionSettings>());
    }

    rocks::config::ConfigContext& Context() noexcept {
        return fixture.Context();
    }

    bool AddEngineLayer(StringView text) noexcept {
        return Context()
            .AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5", "Engine", "<engine>",
                          text)
            .IsOk();
    }

    bool AddProjectLayer(StringView text) noexcept {
        return Context()
            .AddLayerText(rocks::config::ConfigLayer::Project, "Engine.json5", "Engine",
                          "<project>", text)
            .IsOk();
    }

    const CollisionSettings& Settings() noexcept {
        return Context().Get<CollisionSettings>();
    }
};

} // namespace rocks::test::collision
