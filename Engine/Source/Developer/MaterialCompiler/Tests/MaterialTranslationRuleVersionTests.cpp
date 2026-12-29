#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Array.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialTranslationRuleVersion.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// 번역 결과를 정하는 표가 바뀌면 번역 규칙 버전도 오르는지 본다(Docs/Design/MaterialSystem 6.8절).
using namespace rocks;
using namespace rocks::material;
namespace material_translation_rule_version_tests_file {

namespace {

void WriteText(ByteWriter& writer, StringView text) noexcept {
    writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

// 표의 모든 칸을 섞은 값이다.
uint32 SignatureOfContextValues() noexcept {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    ByteWriter writer(bytes);
    for (const MaterialContextValue& value : MaterialContextValues()) {
        WriteText(writer, value.name);
        WriteText(writer, value.unrealName);
        WriteText(writer, value.substituteDefine);
        WriteText(writer, value.substituteName);
        writer.WriteU8(static_cast<uint8>(value.type));
        writer.WriteU8(static_cast<uint8>(value.form));
        writer.WriteU8(value.argumentCount);
        writer.WriteU8(static_cast<uint8>(value.feature));
        writer.WriteU8(value.domains);
        writer.WriteU8(value.stages);
        writer.WriteU8(static_cast<uint8>(value.minimumTier));
        writer.WriteU8(static_cast<uint8>(value.derivative));
        writer.WriteU8(value.hasPrevious ? 1 : 0);
        writer.WriteU8(value.alwaysSupplied ? 1 : 0);
        writer.WriteI8(value.defaultArgument);
        for (const float component : value.defaultValue.values) {
            writer.WriteF32LE(component);
        }
    }

    CHECK(!writer.Failed());
    return LoadLittleEndian<uint32>(ContentHasher::Hash(bytes.View()).bytes);
}

} // namespace

// 캐시한 번역의 키에는 표의 내용이 없고 규칙 버전만 있다. 표를 바꾸고 버전을 그대로 두면 옛 번역이
// 적중한다. 이 시험이 실패하면 MaterialTranslationRuleVersion을 올리고 두 값을 새로 적는다. 새 행을
// 더하기만 했으면 전에 성공한 번역의 결과가 그대로이므로 서명만 새로 적는다.
TEST(MaterialTranslationRuleVersion_FollowsTheContextValueTable) {
    constexpr uint32 KnownVersion = 13;
    constexpr uint32 KnownSignature = 0x90a56b2cu;
    const uint32 signature = SignatureOfContextValues();
    if (signature != KnownSignature) {
        printf("  the context value table has signature 0x%08x\n", signature);
    }

    CHECK(MaterialTranslationRuleVersion == KnownVersion);
    CHECK(signature == KnownSignature);
}

} // namespace material_translation_rule_version_tests_file
