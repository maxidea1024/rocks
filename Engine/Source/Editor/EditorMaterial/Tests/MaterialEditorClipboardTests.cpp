#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>

// 머티리얼 편집기 클립보드 시험이다(Docs/Design/MaterialEditor 5.8절 ME1c2b 세부 7, 5.10절
// ME1c2b2): 결과 노드는 정의에 복제·삭제 능력이 없고(UE 결과 노드 CanDuplicateNode·
// CanUserDeleteNode 거짓) 문서당 하나다. 그래서 캔버스 Copy가 빼고 붙여넣기가 거부한다(그 동작은
// GraphView 시험이 본다). 다른 엔진 노드는 복제할 수 있다. 실제 창의 복사·붙여넣기는 Strata
// self-check가 본다.
namespace material_editor_clipboard_tests_file {

using namespace rocks;
using nodegraph::HasCapability;
using nodegraph::NodeCapabilities;

struct ClipboardBench {
    // schema가 생성 때 이름을 intern하므로 pool을 먼저 초기화한다(멤버 선언 순서).
    ClipboardBench() noexcept
        : names(allocator), namesReady(static_cast<bool>(names.Initialize())),
          catalog(allocator, names) {
    }

    // material 도메인의 type 종류 등록이다(없으면 null).
    const nodegraph::RegisteredNodeType* Find(StringView type) const noexcept {
        auto domain = names.TryFind(material::MaterialDomainName);
        auto name = names.TryFind(type);
        if (!domain || !name) {
            return nullptr;
        }

        return catalog.Registry().FindNodeType(domain.Value(), name.Value());
    }

    SystemAllocator allocator;
    NamePool names;
    bool namesReady = false;
    MaterialCookCatalog catalog;
};

TEST(MaterialEditor_ResultNodeIsNotDuplicable) {
    ClipboardBench bench;
    REQUIRE(bench.namesReady);
    REQUIRE(bench.catalog.Initialize());

    const nodegraph::RegisteredNodeType* output = bench.Find(material::MaterialOutputNodeTypeName);
    REQUIRE(output != nullptr);
    const NodeCapabilities capabilities = output->descriptor.capabilities;
    CHECK(!HasCapability(capabilities, NodeCapabilities::CanDuplicate));
    CHECK(!HasCapability(capabilities, NodeCapabilities::CanDelete));
    CHECK(HasCapability(capabilities, NodeCapabilities::SinglePerDocument));

    // 다른 엔진 노드는 복제·삭제할 수 있다(복사 조각에 들어간다).
    constexpr StringView ordinary[] = {"Material.Constant3", "Material.Multiply"};
    for (const StringView type : ordinary) {
        const nodegraph::RegisteredNodeType* node = bench.Find(type);
        REQUIRE(node != nullptr);
        CHECK(HasCapability(node->descriptor.capabilities, NodeCapabilities::CanDuplicate));
        CHECK(HasCapability(node->descriptor.capabilities, NodeCapabilities::CanDelete));
        CHECK(!HasCapability(node->descriptor.capabilities, NodeCapabilities::SinglePerDocument));
    }
}

} // namespace material_editor_clipboard_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
