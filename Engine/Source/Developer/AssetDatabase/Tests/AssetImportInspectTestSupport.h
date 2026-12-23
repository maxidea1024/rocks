#pragma once

#include "AssetImportTestSupport.h"

// 다른 파일을 가리키는 문서의 시험 임포터다(Docs/Design/MeshEditor 10.12절 3·5 — 서비스의 미리 보기
// 시험과 에디터 세션 임포트 시험이 같이 쓴다).
namespace rocks::import_test {

inline constexpr StringView SceneExtensions[] = {"tscene"};
inline constexpr StringView PartPrefixes[] = {"part:"};
inline constexpr uint64 SceneImporterGroup = 0x494d50540002ull;

inline AssetImporterInfo SceneInfo(bool rig) noexcept {
    AssetImporterInfo info = TestImporterInfo();
    info.id = Guid{SceneImporterGroup, rig ? 2u : 1u};
    info.name = rig ? "RigImporter" : "SceneImporter";
    info.extensions = rig ? Span<const StringView>() : Span<const StringView>(SceneExtensions);
    info.optionsType = TypeId{};
    info.rolePrefixes = PartPrefixes;
    info.inspectsSource = true;
    return info;
}

// 다른 파일을 가리키는 문서의 시험 임포터다. TestImporter의 줄에 더해:
//   rig=1              스킨 문서 대역 — RigImporter로 돌린다
//   importer=<이름>    그 이름으로 돌린다
//   parts=<경로>,…     part:<번호> 원본(경로 앞 `?`는 없어도 됨)
//   broken=<코드>      1이면 CorruptData, 2면 Unsupported로 미리 보기가 실패한다
class SceneImporter final : public AssetImporter {
public:
    explicit SceneImporter(bool rig) noexcept : inner(SceneInfo(rig)) {
    }

    const AssetImporterInfo& Info() const noexcept override {
        return inner.Info();
    }

    Result<void> Import(AssetImportContext& context) noexcept override {
        return inner.Import(context);
    }

    Result<void> Inspect(const AssetImportSource& source,
                         AssetImportInspection& out) noexcept override {
        ++inspections;
        CHECK(source.role == DefaultImportSourceRole && !source.path.IsEmpty());
        StringView value;
        if (FindLine(source.bytes, "broken", value)) {
            return Result<void>::Failure(value == "2" ? ErrorCode::Unsupported
                                                      : ErrorCode::CorruptData);
        }

        if (FindLine(source.bytes, "rig", value)) {
            out.importer = "RigImporter";
        } else if (FindLine(source.bytes, "importer", value)) {
            out.importer = value;
        }

        if (!FindLine(source.bytes, "parts", value)) {
            return Result<void>::Success();
        }

        usize start = 0;
        usize number = 0;
        for (usize index = 0; index <= value.ByteCount(); ++index) {
            if (index < value.ByteCount() && value.Data()[index] != ',') {
                continue;
            }

            StringView path = value.SliceBytes(start, index - start);
            start = index + 1;
            const bool optional = path.StartsWith("?");
            path = optional ? path.SliceBytes(1, path.ByteCount() - 1) : path;
            const char role[] = {'p', 'a', 'r', 't', ':', static_cast<char>('0' + number)};
            ++number;
            if (auto added = out.AddSource(StringView(role, sizeof(role)), path, !optional);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    TestImporter inner;
    uint32 inspections = 0;
};

} // namespace rocks::import_test
