#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <TestSupport/Test.h>

// 클래스 기본값 지문 golden이다(Docs/Design/RuntimeClassMetadata.ko.md 'A5c 지문 연결' 대조 1):
// 시험 fixture 모듈(ReflectionTestFixtures)의 구체 클래스마다 `<TypeId> present <editor 지문>
// <cooked 지문>`·`<TypeId> without <이유>`·`<TypeId> failed <이유>` 줄을 만들어 아래 표와 비교한다.
// 같은 표를 Windows·macOS·Debug·Release 체인이 함께 보므로 플랫폼·구성 사이 지문 차이(생성자
// 값·codec wire·지문 공식)가 여기서 드러난다. 에디터 데이터가 없는 빌드(FoundationModular —
// ROCKS_WITH_EDITOR_DATA=0)는 EditorOnly 필드가 없어 editor 지문이 다르므로 그 칸을 `-`로 두고
// 비교한다. cooked 지문은 같아야 한다(쿠커와 런타임이 같은 기본값을 본다). fixture 타입·생성자·지문
// 공식을 바꾸면 표를 새로 만든다(시험 실패 메시지의 실제 줄을 그대로 옮긴다).
using namespace rocks;
namespace class_defaults_golden_tests_file {

namespace {

// 기대 줄이다(TypeId 순 — 2026-11-25 첫 빌드 출력으로 채웠고, 2026-11-28 graph 형식 3으로 지문을
// 다시 고정했다, 2026-11-29 GetterWidget·GetterWidgetChild 추가, 2026-12-01 EditTarget·
// EditTargetChild·EditHider 추가, 2026-12-02 콘텐츠 해시 BLAKE3 전환으로 다시 고정, 같은 날
// ScoreKeeper·ScoreKeeperChild 추가, 2026-12-04 ResultTarget·SoftTarget·MathTarget·StructTarget·
// OptionalTarget·LinkTarget·ContainerTarget 추가, 2026-12-07 SkipHolder 추가 — Prefab PF2b,
// 2026-12-11 CaptionTarget 추가, 2026-12-12 클래스 migrate fixture 셋 추가 — Prefab PF7g0,
// 2026-12-16 NativeEditHolder·NativeEditHolderChild 추가 — Strata NP1, 같은 날
// EditCompanionTarget·EditCompanionChild 추가 — Strata EF1, CookedLevelHolder·
// CookedLevelHolderChild·CookedLevelHolderGrandchild·CookedLevelPlain 추가 — LevelPackage TNR13b1,
// PropertyBagHolder 추가 — 리플렉션 B9n, 2026-12-17 PropertyBagHolder locked·ValidHolder
// wrapperByKey 필드 — 리플렉션 B9n3a, 2026-12-18 ScriptOverrideMute·ScriptOverrideShapes·
// ScriptScoreHolder·ScriptObjectProbe 추가 — Sparks EI10d·EI10e·S1–S3, 같은 날 ScriptNodeSpec
// 추가 — Sparks EI10f, 2026-12-24 ReplicatedReferences 추가·ReplicatedLinks 필드 추가 —
// NetReplication NW6c, 2026-12-26 ReplicatedPlace·ReplicatedLinksChild 추가 — NetReplication
// NW6d5, 2026-12-28 EditorButtonTarget·EditorButtonChild 추가 — Sparks EI13b,
// 2026-12-30 RpcModel·RpcModelChild·RpcCommands·RpcEvents·ReplicatedBulk 추가 — NetReplication
// NW7, 2027-01-01 SubobjectSoftOwner·SubobjectSoftPart 추가 — AssetSystem 5.8절).
constexpr const char* GoldenLines[] = {
    "030270f0-1ebf-46a8-8fe9-b961b318b41b present "
    "6cf3a0dccaaa56dbb293b53edbfee752d2c550892e06609eef2c4cdfe2fadbe7 "
    "a04d0368513302bfc0501e42e1880a2529eeae1bb91a161997560ba9ed32ef40",
    "031dc88c-68e2-400c-8e0d-3ec8e6271063 present "
    "001e52dbf1bde1672b108398abda06b4ec582167d7557c12daa8ae30e246eefc "
    "ece45e3f2b4362b823d28f6c65f7708b27a02c451eab1b83f43d1cd8d7c98836",
    "035bcd17-08d9-4e50-9471-0441c4751d3e present "
    "f6f0eebb89f48cd1da2c59edbdd47db2e03f16f2a17a46bb5b0b00b04c1d46b1 "
    "5d15624f987847fc73d20cb9943a023ce8ff2f2baac2246f7d3a51d4b17b900c",
    "04ebe20e-3113-4787-9536-2049910b38e7 present "
    "fc5c4a243e0b3911b81e065be50462a0cd766ce137de5c4c0020e4ec0c51d4d7 "
    "8d9a76ff19d088b7464b76ccdae66d56180dcd38f72ac80290bfdba1752db7ab",
    "050927ca-f1e9-4fb9-af5b-643d19485ae7 present "
    "b91080ea889816f6322bd564ebb8a135c2cbc7d2817da0882e1cac279d334a11 "
    "80624d28c78cbd1974dbfba50a2a541c3d94a01f86e2db6e1c260463d76b66da",
    "05900657-10ff-44b5-9f3b-d2525bdcf007 present "
    "f807b73d756e8a9e80977df02710c6701672cab993006d0dfdf4a254f2daf0ae "
    "0ed833b494613e29df7fc6f269beda571ad28421f2b0022e43821a815f7fce93",
    "06706831-22b3-42f2-8186-50242bb3caa8 present "
    "96f1351c96f323eeafe0f22fecb615796190e7ef35c93daeb673df3395e78903 "
    "db3bed9ba6b7689265d126ebd09af69df1222ff206333f62e9acac0271a7a00e",
    "09aca3b1-4d94-4c01-8cf9-7e5657f77e06 present "
    "67e0bb980d1183b8850fb72ed237ef5b0e2779a56ce069185515f11b9942beb9 "
    "d88cda3f69baeceb2ccbb1640149f5840c2c12ee52c0ab3eb457638f43264c65",
    "0b70a169-16b6-4a7d-a162-9a1029bb28c4 present "
    "e7ef75421b056084eb99a10cd1b154c4cc815c86b247dece5ac39ca37e198fda "
    "a79da8e3450347e6f188c967f49df4c75aa90709ac8b7738d071b4daed181763",
    "0c2129d6-ce47-4e6c-ae65-abb545d9b712 present "
    "0017c6b50413634d8dfb53362876fd3f9af279bc1ea16e886f5700254d9486d2 "
    "45a258035de1682f9c27e4f440bffff4bbca914248ad37b70072792487f744dc",
    "0c6e22fa-b751-4451-b5d5-e44037d39b00 present "
    "ac19150d66fe42a2687d94a0d076158e64b16c5a9ccc083fc432e097285dc21d "
    "a6b4fca5276db9084324754c863934605ab66e3c0cdad9a274fc05ed0ab9bb2b",
    "0e504ba7-8437-4a0c-86e6-3596bd83cfdd present "
    "203b53a8a6d4b0f0a9c6e8a25ae6c2b91965067211b03bf290bd49429c5fb72d "
    "fd0f705c7a8b97ec07f6b689d8cd0c3eab9d80cb9307b93043fdb83c00fab83c",
    "123bfc9c-2186-480b-ae6d-69e3754f7e67 present "
    "5c89adebc894bed10dbbb585979cb87f5be99f11fbd3f53259bae9c40140490b "
    "d505b0ec6606514a1e6c971c47c62ac8b94cace6ab86be76b1476d6a061a48a9",
    "132e0676-5e90-44d2-9f05-8747614c356f present "
    "5e283bc41ecbd38a1897f999261d1f09b746cafdf9f7e5380a174ab3bf79677a "
    "eb62189be2d9c963177eaca5ec6a3f4d01a910389bd60c40924a2854c264a92b",
    "1570b1af-02b8-444d-8039-83d15d74ca6e present "
    "23ebbd83ac5fe3578e0c8a50af0149e3b2f19e9cdec1bbb0f53d3ff768df83a7 "
    "debbb41c46878b7721f91157b85906e7e021ed81a6edfdcceb811111e288a7ae",
    "1941a8a6-313f-4afc-aa67-6750565fbfc7 present "
    "ac94771e52ac0913d67a5510b8d5805a44185dfeacfbdc85b8923074f5217751 "
    "a226ff3f9b32d09d8857a0cbda0642cb1c986dfcc7c38e72aef71d8a50f7577b",
    "1aedb687-4a02-454b-bcfe-48217df89585 present "
    "adeb82cd1746e286326859e593d1aefac9af276d980386668bef018ca49f99ca "
    "8592958e639a8c79849029521875e37b385e5053f3c9a3667dbee1a5bef560aa",
    "1c46e350-c3d4-4b02-9b13-1b768611462c present "
    "643cfafce408ee31bf7d15b1b9a5d4b782e92531a403ef86217f6c579fefc940 "
    "3ea3fb47754805845dbf87c7c26cb50e321a64ab229ca8cdcc4e44b1ee171479",
    "1cbce664-be60-4b55-b9f0-3a96be02c996 present "
    "9eba7808f339d4d6ea2894154ad9e978b4d6beb5563456dffeaf029f1a840f96 "
    "4a680f0c68d99527eebf6a94b0d6f4639a246ead111239acb06cc1d63d895611",
    "1d9cdbff-89e7-4feb-b842-1900a26120ad present "
    "c848038c364291f3c5735398d52a3dc102c434e0135575ead37ec6c3a77fe3d0 "
    "1d89c353862e67cc4055b8dcac96522032279d47d8be0e64cb0145bab6f076f3",
    "209dfe8a-3e96-45bc-a40c-8168145b608b present "
    "94c4fb1d7f957a3f2aed2ab04e1316de91f5718d0bcdcebbeb75aec5a4c583e1 "
    "342a992871ab06a9866483d3fa9b2da99d98d3d01a67db113163a5a7642d7a9a",
    "20bf5f23-07f6-4425-907e-1c70b0eec12a present "
    "d237a2e88aeac3d7affcbeddde5d0f5d4def2f96b410fd5044472ce43613a9c7 "
    "464073fa4b9357a395bf634b8906ef497872e45f87cd76647ae255b33b12e426",
    "21620c66-be0f-42dc-88b1-a744cc1242ec present "
    "4be5c9ca8bd42d7cbd4b0e6e96afeed5172f5f0a22c3aba6d1696ee14dab315e "
    "6dfffc9241e8d6212aa147e50d33f7e6e5e2546b62536d35640d57d0a0fd430a",
    "2172e1df-7497-4c36-9ddf-ea60cc0bcc70 present "
    "da4dd578d59982703f65dbe652f0c5b4df7604e5ea06272e294e0458b82244ce "
    "0affebec5057306bb3cab15eb4bf017ec7845ed39545060b98136da41c36fac4",
    "21cbfbf8-2bd1-4516-a3a7-5670e3f66ebb failed EncodeFailed",
    "21cfc71f-30ef-4d88-bf27-fe507f6f0b54 present "
    "fadab843868c15baa4940b54bc1f806cd1306e93c6481f38fce3c2c885fc522b "
    "c59291bddaa571873a68d80f9e49204f0f2ea7b3946db40580156cea6936dd28",
    "2685ab6e-98c3-4b7e-9f62-6f14e212c3ba present "
    "d12dd540a7c5908c8f78335921f9434eee0d4797dd58a273acb4c72b79e780a9 "
    "8f8dea9b9f2c9bc267569e36756b94a48a97de028670834c43beeb80da5ad443",
    "281c0f99-2282-41d9-ad88-447f4a6abc6c present "
    "7e88116fe62bf5ee3917ae0abe67b980ec13c16cc93ff7472b61a6449c69072f "
    "ab06294df4aa124afe9c46b9d391df21a02034128b0c80e416cc0ff932fec111",
    "2952d629-a49c-43a3-ab7a-c38ae7d3585b present "
    "551e8075b79a0f68a7fc69930f9c3ac914fc05d5ec3e836d54304bece3bf4f24 "
    "62ed4225c8f5648da023b6c7c4ec56aa0264f93883e52957b02456df57cdb3ca",
    "2a1a26e5-9b19-4c01-abf0-8534bd87d47b present "
    "6320908f5e762fc170f628cc74945f287c34fbb8a0dc62d480f8b9a925cbb708 "
    "dc3ba98f2e387564d8546086439589a1531995287084d97361bcbb0a9c8f784d",
    "2a57318a-d0a6-4f0d-a745-8e7b1545328a present "
    "8ea823bdc234b1f7dc279214590f90b3f9ae5ef7d5612efc38302f40979e2321 "
    "ccf9e417c9acf74e2b384382ee498fdefe989963461aa7c6f8099d2840c39c61",
    "2bce07a9-b8e1-4f43-af99-0a76577f7bb8 present "
    "53f52dac45a20b3c646eccaae63f557c391f1bb3a6862d579c7409d1b540f2b6 "
    "978e62da97dafc1248971bbe2c385ba7acf45f1121b07e9d5a43a9d53bb878ad",
    "2c9b8bcb-f065-4051-a68f-77de6f7161c8 present "
    "20936136f13aead9be6d2d52afddb6ceeb65c70852b88319618953bc6728281b "
    "ce37897fe6db6395a0216f4d9233533c42368ecfbbbbff9710e08a751bd28b0c",
    "2d51430d-44ec-41c4-bad7-9f53b28beb49 present "
    "1c828614809ec36d8bbd4ab392c06a3fb0652bf81d984633d67c4baaf9954e70 "
    "57a1741b2201bba509c100062a1603047d16bdf09eea410f031fd156961f9de7",
    "2f71f771-0206-4222-96d3-312e460baab0 present "
    "4934c078a91ee13706e57d56e583bd39e1affd3f2fa9a11f68ec5a79ea6f935d "
    "4f9b14cd149c796f43e124424b9437d63c147aa4de96915e47fd62cbafacfed2",
    "2fdb8510-94d1-413c-a9bf-a35e7745a878 present "
    "ef8bcf28207c80538dcd3eb35ae7df1a922ab703a008ad81c5d46a1337d01821 "
    "d37f51650c14e457c7c2f22259c1f9b2a41ebe9c64c52dd2cc7f8f9f9f4d82ea",
    "325f7375-f4eb-4524-8e3a-38f84ba7735a present "
    "43d4f21c460e2a729fda149b0db079817397a9a6b89e867bb6e7bd5bf1c0b4aa "
    "4d73d4dbba21fde94f4d873e54b4252ae0f67645471fc5e32dbeb47944260882",
    "36030e17-bde7-4902-bf08-e0222023b9da present "
    "eb66cd10b1f415cc4fa8048fd1552f885e40d2a1cd3053ee5bf5073ab0a7c931 "
    "23f2b0708ff3800033eef812508ce49849db599f27ce7bf5e19a2ca1281530e9",
    "3676c773-be0e-4f8a-9a9c-5944a379cd66 present "
    "b795d5225872bc2b03a0327f50354a8c04d71d50f69c28e91207eeaee0da28c2 "
    "f00377927caf5d59920dc5098063008f93f34df1441d37bc9be851e861c5596b",
    "36cba160-4314-4952-ae95-c205cb841009 present "
    "828f67b3d0ab5be6fb9dbc918dd73246dacb313d0e810bcf79f2fd166d3b64a7 "
    "c24959d2670e92c919aa4d7106d40c4b7478e0a2927ba6f3ec526dd5e1ffd2b1",
    "36eeaaa0-8bcd-42d7-a93c-5177bd2d89ba present "
    "c6afb0c849e0f14e130d3d8f36e06d4768e42e80c2a1d9977b1ac9305281b682 "
    "982a0e14a2b438c43d54d439585b0fa7cec180826f9d09cd94241f7228143269",
    "38f0c060-bc95-48fb-bd83-df3c7ed7c220 present "
    "171ae29982c521c638346d04397a947adf67269f08688b5880907723df404b6a "
    "cd4fdef06e2039b70582860315cbd14f8c947ef276d6208f17e754208bdd4702",
    "3a5824cb-f8f4-4956-9529-a895433e27c1 present "
    "4e07c96428dd01f9b1c84946e6028e27d2c7de05394e15dbbd4ac216f211ab76 "
    "13c584bbf2f98d6a83c75420de2963eb90618ec21a5db34498aeb002c6eae96f",
    "3b3fc68b-012e-4528-95a1-cb0f316feb04 present "
    "9d5b0b709dfcb98bb172f1f02a06caf121c087e922204204ac75213448e1982d "
    "40711f4c0248825ff8b020bf3a6a26585043a9546bc4f3ba74bd5da5760a7c9e",
    "3c20eb80-8945-4c9b-a02a-c0054b9b61c8 present "
    "3708926563bf1590ae19dde31f287c698f6122a3454ee544a02b17bfac0e29cc "
    "3256f2fe9b24eb48e193aad11a240c6ddd3eee3c98f581aca75408b2acd41bc6",
    "3c36025d-00aa-441e-9958-15407d194ef5 present "
    "8d644feeef5695780d0c181f4db5af2f80118da707bcae110e7932c8799df315 "
    "935e04adb0c0bc7511a04def969093bab10d05c32f106b2dc7b5eb6c23172ccc",
    "3e857728-824c-4dcb-9755-fb9a9370fa16 present "
    "f520bf9a19d8614ee07b4a14bca765d88f08f6e87eb0b340d38037f04e2194ea "
    "925fd4e9ff44795bb398e5a14346b70dce82905194ca461b8b4f2006c55767a4",
    "3faff9b6-79ec-43a1-91cb-74b8f988296e present "
    "a7a4cad5bd6ef77cfda305745a5e52bc110af0d353d87512cf43649cc5d065a1 "
    "8ed394ac8502d6338e84c15664b1be8b2f7e0e783abbd56f0257171fe0e58a8c",
    "406ef022-1799-42c5-96fc-ded247ee920d present "
    "2410d801c5cdac9aa273e9f0e233e8b8ad37b8ae4a6dfbf61441ff9ba2b36fbf "
    "979a67e9a1888b2ba23f834f6dcf0c988240f77d71d03703f0dbb831ddd4d7b7",
    "41b30a39-560a-4477-a41e-b7ad6347332b present "
    "064ed01dc60910a1ea599653571fadba76774a2a8acaf4f88e1036215e3468fa "
    "088272fd9de59eb3e5b7428ecf34a59e8331005386c5e505382d692c44500636",
    "4369f316-e862-428d-b71c-d6b4c156a4c9 present "
    "0e3d04e62ffda7145d457d563bffd1a2013f94264891faa658f9e138ae2f6a84 "
    "59f902ebe033236734b228a23184b02122be8238637eb9836cb0cb3c9d30d02c",
    "46c08343-50ce-4563-b15f-c617e05b4f40 present "
    "c666a2f50d0bf0f8961336d5c96423fa5265036d1af7a05b31e42936fc7aacab "
    "fa47903d36c581030f248524662104539c3e5eb35234f6885bb74199f3870d39",
    "475f75dd-036d-4668-a8ea-a7338e142cbb present "
    "7291b535ee067d88372cd1581e7ab5dead48a59bc6a7f05a319d6f4a4d09bb0e "
    "d138d93bda9826288ac2a5cbc72056604b357186701f619137e98a9d81d6adf0",
    "47c49b62-c1f2-4eea-8b90-5c44b86c10e3 present "
    "06966e8e318ffb296cd81f03fc900d55c5e7b62049fe5003de5386d6e73a4011 "
    "89d85ebbe9a38de1e10163fa61ec73ffbe56b3d2f70b97bd6d4526efa81bcbbe",
    "4c3c47c0-801c-473c-9f02-ef870bd63048 present "
    "3c9b33d350f2671ac69bab235a8e9696c702239690fe7e7d033348aca7031c40 "
    "7b4420fea0e1f4a3783913be295a40b3a348f708b10dbc8a19b8dda8833d2ea0",
    "4eaefb00-4408-464f-93e2-681eca617499 present "
    "9b943f983555ef1d0deae266a6937e9436ecc0a57a9a98aab44bbed78e29d1e4 "
    "61d943f9a062c23ea8f8885c21edd0f65ac353c1ae8b4d4c52f3874aab2f77ba",
    "4f044773-20eb-4280-a73b-a9445b927ace present "
    "b6d76af2f388813f1033dd617fc2bf00a6c45cfa488df4c274083fb6425e97f3 "
    "30c20ace0c2b22b76fa04c0be918c324a96e7b1b88000df53c04502956e649c3",
    "53be0c66-244c-4ac4-bd82-b14948b0d2bb present "
    "bafa47c5661dc502c6f0f3f5a19618ae32ff76e813a93dfa6784b0625bdb957b "
    "c9068ed71b531ad7f47b731aa9cf21f5c09bb4f8ff0edcd3efa9178aa1dab783",
    "5426736c-ac7f-4886-9d13-5f5e315d3b02 present "
    "947f4defc6ffef8f0ab5cf2a0c22883a2ab887cc7fe700e70ac909e8bdf96abb "
    "f7f6482620d8b556e322a3a9a017237dcf38feae0ab29e9ad15363fc1b218ba7",
    "5498a1ba-3145-4b3f-927c-a772124eae7d present "
    "47fd095212ef6ef779d26cd7ecbdd37242117a6ecd43a4f95385727120338351 "
    "40434ce3660a1c8e68a73085e8ea28b584f11eb2563133fcbb76a85461a1339c",
    "553f7b55-a3fd-4efd-8aac-388d5d046667 present "
    "e297aad58b34a4736ae43e71bc380a2ac148194f5fdd0f71b96eb5535e98d06e "
    "0b3a98e1fdc218cada179b1e3e43ded7aabf9eaae799f6c0cecfa6417692ec7e",
    "562a44c0-5270-464c-9ce4-7b4bb7f34364 present "
    "6efdf72286b99a60fd5c649468ca464a1b418d43663475dbf8a0c59c5dc66d4f "
    "f00f1e92a185193a02323a6aa74f89f9640b9db5b7083b60fb35db337eabec61",
    "5684c85c-fd7a-4de2-94e2-0815ca8eb3f7 present "
    "d55005a564c463a3cbfbdb07d141cb0522e4da50646b13e57c0bf1a524c2e505 "
    "2f2f119e1e4c08a03a2789010cd967e8f63df88fbecee5d4aadee2214644fed2",
    "57123110-4792-4aa0-9d08-182ebc75ce05 present "
    "7bc9894f626f0af8aa0389a7f3518abb119583ed7b42147c5f619ca5a8058905 "
    "a48fd7396dc8278e1c610194b4e8dbff856fcdcf91b7f507fa3966f66be25b5b",
    "5b99793c-eef9-47f5-a148-61cda661a2b0 present "
    "e89562c98ee14451a4c0a1e1bca803adefc1991181433f306a4e14809f94a6eb "
    "f9b1d3608496d3fc2acad4aac9c41348ba664865ff92f3a1026b26566db721b5",
    "5cdb0571-c442-4422-a43d-90f12f64acd0 present "
    "f105f9e55f4a05008fd3136b841c3f38856da2cbd6c5dc28db66c61ba42db68b "
    "ba048e40f56b9d2dce8df7f50f8416daed01f00b43460dc9fb9cf616aa9ecdf8",
    "60485121-2e18-440b-807f-5c74e20ebd8b present "
    "80e52cedea1bacd5ec84d59a71fb1867e3d72eae811037c8af5a7ca645a6951f "
    "47a396fe8be368b3821a1918fc320c6842034c8f5a5055452c91c276f9c9f488",
    "6083ab16-df53-4700-8549-3ebf443b15b7 present "
    "5316f6d6da4357bfaf2cce0b96211f63f86559f470d597f8c1c6860beedfc4bd "
    "4b6f0dc21beb3d5cd5521335c74dacff8196a4747fbbf9cff2208d5941c0a6da",
    "61e67d06-010b-43ec-a31e-06f00203a284 present "
    "d2e472e059e2029a770e02f07ce3877a5badd11f881c9b42b2cea956cb01067b "
    "89ac37d787fe917725e255e366a77fe1a4ffcd36b47a8f4a08b425e4e5a11a19",
    "6220af7f-de0f-48ee-9383-a9dfc79c240c present "
    "97a865ad68f8f63b7c1e89da9ae3c35e46ed0b66d55944a90a94b55b7c33934d "
    "bb17ac7120fb34d60a1dacce5e7ff5d5b47bc74a0204fe14fea5f3124ddd97c9",
    "631ab19c-da11-4f21-8d17-2484c6614222 present "
    "4ab092a99d26e482e593d29929cd0e6d38b1912445042c7c8574dbb8bbe1f83e "
    "2eb45840678f831712e9fb5ccf3ad24b5b6be7f5afc1e39dd3b3821473d97cd6",
    "65dd4474-384c-4f20-818c-da460efd0cdd present "
    "d2220bd7c62b6479e78ae2a87a23eda72469ca463f367adea0dcc85ee9a3017c "
    "8ddbeaa00e09c2284736607a52f230dfeb0e37211dd5d2806aaad0f21496432a",
    "6c47768d-9c7e-45c8-a839-dc5f425ce08d present "
    "b26eb763f209e1dda00343f176cbf2ed31e98cdeac59026cbaa62b2521f154ea "
    "b35e4215eb1168427e914788c7df6ebca5b33529175d3a171410ec280556481c",
    "6cafbaba-4f12-42f2-8406-76209bbf285e present "
    "1d78cde9d76ae566ff052c5242730d430e8746bfaf92931ebf7280805b7b8ff7 "
    "e6f7811b1620d24aac2fb2d5c50ba19abcd1352eca2dedf5208f71532ecfb285",
    "6f5f43f4-ba17-4f7d-80f7-0ccd630f723b present "
    "d5d82f3f8f3a8a3519856fbbd0f280f0053b9a9ab5d7fe90f209a0466097fc81 "
    "807861f953728301b3d88634e96bd92cd5fb02c3fc45f9c7ffcdb1fa113884b9",
    "7083e353-8635-409b-b8b5-49b484dccf58 present "
    "7c088183f3bb906c3ff37a191a7ae7a728ed8616926201d9ba5ec0e832db5f64 "
    "b3e4831a7dddc1e881a74b574ef98afda757ea8ba68ca47e666bdd1d88477888",
    "7157d5af-48dc-4a40-a3ba-07e0289bb920 present "
    "4a30c6182e4273ff51c7efd0db3d3f72c8a9dfbd0d3e5c213a4ba97ebf6578a0 "
    "d14694c92e9e9d6c36164425e528d9b44289638e16c215d473f3b288fd21d60d",
    "74f9bf88-20ee-405a-8e20-e77a0efb7aa6 present "
    "a8aa407abeea5e14d859146e067113fc98aa63f8bcb35928ede3b0f7685f3c51 "
    "d76b6f1a4d913cc44bd6ec35b1bdf3240950f546442084032f52d524a7921b69",
    "75d1044f-467a-408b-98b5-285618277117 present "
    "9ebeedaeb658f2d5995d2be83cd4482f8c12f430861ed3b175fac4b77a9e3a23 "
    "3f679a434e6303024ee7c3045a2f435197db05dce83946a441285cad1f8beb32",
    "790bd7d9-6cdb-4661-823a-05970a419dfd present "
    "7984d05ad1b75d3730de6084e69eb52c961c76a14da7c8263e97ff8f1fca2ca7 "
    "0b96f53333171f10ebcc64bbf51a604485661ac47e2cdb75d0d8e2416c156664",
    "797b0cf3-9593-4924-b652-0054e7e1cc74 present "
    "07468c5d71d323a282fa266d558f7466f183209c8b851617203ab0ad3f6916d5 "
    "3dd58fdc239bc8634c8515b2eec2b32d3a9959145d8dde6d623b7bc5ae8a01f2",
    "79959d1a-938c-4ff5-99c8-6ab1fc5505a9 present "
    "0a5a71a89c00d339596b590f9392c1af4e68be16d87bcd689f96dce2ec2f1093 "
    "436469d4cf0fd34aa2ecda2d471b51db14ae9a98fc0f3e22b892755df75ec1f1",
    "7ab1fdd6-2738-464b-ad6d-b900ba915a1d present "
    "22276256297d6ceda2fb8e6ec3278899e8502599aeb0f2086ff9386cef326d9b "
    "86f31b1d7a384796281ce3eb22ac28335682a4a73e72ec49cda1e7fbb7de493b",
    "7c2323a8-6560-4b78-a3d9-871987d14b23 present "
    "ff5aa39cda6092c3c17086d5d22c39e5c3f41c6d1f01c8948a9d68c27637d939 "
    "47e523435eebe0ec46db9371c082dfd8c03242c7f68c274346c5a3be4da99b69",
    "7c5d8afe-5dea-4fd4-b25c-b25b96bac79a present "
    "4bb304cd7f98a55a94da22fc435246384f7ddc386a7dd6d4c3261a95c43664c5 "
    "28d32800593594c7689e03b60c9eb998d8a86ac5e2638395733e1c94ecaa99b8",
    "7fdeff67-e3c6-466e-a7b7-3473f64dc434 present "
    "10e8abf52c9bff5e8abb752d27b111b27b8f0e398a1cd5a42c63515d7397c76d "
    "7367114af10d46b2e2fa54a8db920f55414680f8977594d2c76f76686893a035",
    "807393f2-2ae4-46b9-81b6-0a28f33bf7af present "
    "89fc0ab03ffcbddc1f6f752e6717ea8258379af1038084bc28e2928977f01631 "
    "0027d976f8ca5b55fd3de9058512e74ef8c3622b9e81804d118023ea7e375cd2",
    "82ac040a-ba29-443b-be3a-87e318866bbc present "
    "a5441d906bdeab6159bbffa7bfbabfd92f0451ef3e9f33bc1903d749a1118f41 "
    "45fb4a035aae12ab7749abc2cc07b89ff70b929ec743a69710044dfb69334786",
    "832b22f7-6464-45fe-8602-71cf5b4a367d present "
    "461d6732e8c3c47cf146d1439a0c7dc9995cc099ae2eef64ca7e34c530697e7d "
    "d95e82e626c4896af9a2b8ae18eca6b09b428b42dff5d5904f7fa3e525700a3c",
    "83de1b55-276e-4ac5-8d23-6f1804f5b778 present "
    "8fb0cbc4457e5346d7f54712256a78e3305e87b43d3c2e7879ecedbf62d54cfb "
    "6ddee005fd025a6919125a0715b7bdd93c29287e748066493686006f43f0ac50",
    "84783dc3-c28c-4b2e-a71b-61ed536d8ead present "
    "4c3e40bae08c1e44a150c41adff866b9cb3434d9a225f10714c4a8d0683264de "
    "4b046143c9835d6b11cfb5eca9963cf703f6b70c5f0b33efd3f04fdec410ea51",
    "8675db5b-20b2-4091-8b57-c3fd641ff3de present "
    "4c9bfe153e9b733b9d77efb7e33a718f1aed3e3c68ed31e8c152c12ded88fb1b "
    "17e69064b0e09822fbece7f93a2b39c78fff2de7458f9d0e54cfd4d39abf7b09",
    "88303327-6b0b-4dc6-a3a3-e60ccaf40672 present "
    "f46bbbc723532393f8d9535dfb0132431d1fd958579f6333c5f90b818f184dc7 "
    "e2d5ee574b0307e0ffe28638b15baf7e3fa0212a2c7cbab236b417611004858a",
    "8b12e84f-72fd-456a-b92a-ecdf51a66685 present "
    "09b290dbb88c3fbc8bbf3071d8e84337bd6699842d1a7be12de8dbe7040f250c "
    "3225c170ab8710990d8d5ced9d91ec3eb0d19cea23a83630138b03dce51d222a",
    "8c79a226-f2a4-4edb-9e82-10325aa9b47d present "
    "d5292a4446656c912c75fcae8d1b40d81e19bd0c03612a7658f12e39cb04616f "
    "dff2023e3e77772bd25f59a2c1c36a71e2c803a32c800a3bdb2401edb9ffe0d3",
    "8f4b03e3-eafe-4c19-911a-1f68c285359c present "
    "deba56af8e8889b193f6b0f4e067d595ab9f4a62be12784d7018cd657e39a025 "
    "12710da76b5f53f17a49ea5f0b24dc54c231d06302fcf1034da4cc492d155490",
    "8f64fcbf-756f-452f-9d74-69c923d1347b present "
    "c3e9e9da453d6afcbfda8a598d81a8bcdeced4fa4ae9ac7e039f621249d5b354 "
    "0c23c271cebbfeee80d2f8fb0c7cd9f831f7fee251787ec29dcb058a1bccd83c",
    "8f85ae95-83c9-49bf-8bf9-8c3f8dd4119b present "
    "dc8833eca5dcf5e7d00dff295141d10effe84480a843f674e07983c776de03c2 "
    "3f6c443caf921ee1ed10783f1a1d3f99b840b649ba2193e787dfdb67ed02cc51",
    "8fe2a28f-f0ad-41bb-b100-5318161f8d73 present "
    "f5b8fe563decc5f92110cd1d196a5f79df34c9d8c727b729958dc4b0a054ca54 "
    "9b14de9e2d091e98ec15e031fa72c84b8a636ee8e52a693c16ffdd011d5fe8da",
    "8fe9a370-f66a-41af-b79a-7f43450fcd13 present "
    "9921093273915c904cb38dc8fddb379b97d1ccb52da5d373cb59a5d2fa6d7996 "
    "a0996536e8257f2c93722cd03f1b24c63bf062a46c05ffc18d0a1848090123a7",
    "91ac9c4e-7fe3-4dbf-8c51-71daad6370e6 present "
    "7b0facf8d99ef267c504cfef4cc22acc05c0321b7abb05863eb9c49c033e115c "
    "238fe36b9d0f617f63cf51a88521a1bcdc1d6b9880436004c71ee0870ad7ce5c",
    "92302da4-449f-4981-a015-fab6958fe0a4 present "
    "02d22b648878e4a8a3d9a9fb1b5c4bd1f03cef7143f3bcb7d76c8b4f3efbd41f "
    "ba6a9f2cdcbde30286f2e8b7b729b00e4a4369a2a521c285c50e68ebecb96789",
    "9305e83c-707c-4928-9b86-bf8d5d4287d9 present "
    "51924d8bb7a9ae57ff00f24cfab456a1cf020b92c2a66e1e4cf4cdc2a6dd9be2 "
    "51365a4c1d25d2ed96dd371708106affa17232fb196fd52a6994d35883110205",
    "949ff402-32ca-4249-a301-5efe5e92edbb present "
    "176dd169bc1bbc0052f84ad12a10dd7d94168e654e6e4ac149f51ff1312493d8 "
    "d43dae115ad40fe1310e785c55e0f82cfe6c2517d57755cb57e84fe711bee19d",
    "96433d51-c804-41fc-b18c-132619c46e5f present "
    "4460f7a32b96f0d8af64886ae0c8d9be3c03af500a2fe21c3445f88c2bcb5c8b "
    "472e5a23c8fc15c7b88cf8c04d5ba67224f0008734282df70858d5797ddef06c",
    "968115b4-d014-4340-92a3-4c3ef6508bd0 present "
    "754e0c63d7917b301e258b01ba2161cf283d3cebcabab83d07ea875e1014da6e "
    "5cf4ed5cb788f509d418b97abc35e0637a9ab1bbdb7a2f6bc4e7fbc4e0bafbc7",
    "97117de9-4ac0-40af-8d5a-472dea595c23 present "
    "2f17606b5def451660b3af9964de0f7ba15867d1823a2ab8ad5543d720f425ec "
    "ac80086b6303f01da6ce9b3a3806b1731e00aadc902b20df19f5f85242a14770",
    "985c5e8e-9a94-4f27-a4e1-fd9ea4f18cbf present "
    "977c675c1d7ed4161d1d89c8a4ec542339844c11bdeb78d1e209d0fce78faab3 "
    "28ece2af21e1d6cff830af602c4b11ade36e7ca58f9827847def32e49fc53869",
    "991480cb-b2fc-4a17-8670-a85a070f11ac present "
    "149195f74104198b1a72dd209b4cd8a463fb45cb0ac766cd82d6a186a9075f28 "
    "5d6296413fae4eb07b2dd4d95677c15b921712655054f2b61d7c6bc5cdd099e2",
    "9a793a1b-959f-49cd-b976-9321c5965632 present "
    "f6cc2c9727dcb49593a0b4dec2cc14867f2b7a56f4fd1026016931f647c4cbd5 "
    "006df82d67aae4911427614f051b9480af379e9a6879e03bbd5df2d91669213b",
    "9e377ab0-83aa-4ed3-8a64-9140a305bbe0 present "
    "0c990ff843ee9b11f6c2e54ed35f9a705e721f04fcb688f7cc0dacbe2068f75f "
    "4799e7b07cc0c6c2b755ee8b240a530843e1d2a9129c53ce8a38977cfc8833be",
    "9e67ba05-9ba1-4097-8830-e4fb90f88740 present "
    "ec245d6d8471c954bfbe7569b8bd677634331ac053221aa899206dae58c837b2 "
    "e603305b0cd275733a9fcbdec663786a72e86a803f16caa5af7d276e450912fe",
    "9f534398-10fd-4da1-9a8b-fd7e3cf1f0df present "
    "4f826929ff44093c54dad5c5d55f739ee37518341f4d4f3bcfdf108fb2d69fe3 "
    "3b03a45dd9806eb9647d76b71c2130aae1944b6dc70a21347ba2eafb0786837f",
    "9fa52a95-a67c-44bd-aa5e-1daf12711f75 present "
    "69807066ce10135e0898be61c84efcbe3ce2ed14c91d45f5f5940a14e9c43665 "
    "e65406a95ad539afc78c423c1fcf425d0f85808c9deedc39c0920393a7bc9d97",
    "a13e3a93-88fb-4722-ad99-5254266ae33c present "
    "2b19c72f86ec7f86a9bdc38827ca9404cc84ad2e121d69241bf293c0ef2c3498 "
    "e471ed1735b09f6fc99ee90e9a0ec779b25f2fe8fb8b9af569940ee2541d7fe7",
    "a54cc6d7-b518-4346-aca1-6f963dfdb32d present "
    "d70a960df9842b2a9c5c1230fba5693ee749045f6dc540b2a51c4d2e4b6efe83 "
    "3aac55a3c527baf838d45683fe6f870f0f44ae79413b3cba455bd67f2089427d",
    "a55947ab-02cd-44ff-b9d0-e30acf9b9dd6 present "
    "fce32f18ff3a46bf7ec2a0cb218ba14b40358f9898226afb0cec31c6b33e9763 "
    "808290308717e8028431fc251585672ca7081ae80e47e617d4d334688202428d",
    "aa240d44-2807-4029-8004-f8f9bf56631d present "
    "21759028d828ed6c78e733dd0bc99119601caf091ada1460e425a79df7afadab "
    "f0474da7e87857f7e792ef73f395e9e2fd64cd2b3771c978ee99471f617d740d",
    "ab0b783f-1219-476c-a8d8-10ff978e5cef present "
    "4aa21363f29d0e23da58e632a1a4691eebe268a23a4c5224102c187cd68e5fad "
    "a647adffca6fd32319fd21b3fa8189ed0ce52bd4b9e8c8728fed3302a7fecfc1",
    "ac1a57aa-181e-4656-ba97-86977c70aabe present "
    "2fc99d0dbadb7d2e8bde894749d1cd70becf4bb44ccd01c8bf2429eaace379e2 "
    "b6756ef6453e917736f164df190e7b80790c702bd611f4cb13643d7b2908ba67",
    "ad100000-0000-0000-0000-000000000001 present "
    "fa8888b15ffb4fe73ddcfa42b70e54652aabe327a83c42712776013f56ba737a "
    "11513abea3531124bc8ab4f32db2f7c5cf9d1a692f2a78bf3d5ec38dfdcc93d2",
    "ad100000-0000-0000-0000-000000000002 present "
    "4c0257802e25e47b5899dd2a8272ea8d551b9920258b7b1c36ce74197597345c "
    "6f7471ac96e7284dc8b7047909b0f764e32bb1f151240193e977b24590266ab3",
    "ad100000-0000-0000-0000-000000000004 present "
    "05a02987d92d24299a073a78b2f70754b3d4cf860525141f32985e6b89e72eb5 "
    "f22ff92364b12e9934186d88b4672e85d783288ba04026061f1596f45eed0b28",
    "ad100000-0000-0000-0000-000000000006 present "
    "784424e10255fc42aeab1b35a0feb374213c931042bad0fb6647f7ed3e2bbd78 "
    "0d961c4a61d12ad69dbfbcea862a41fa43a4e27df05c2c1ddc9959414fa4dd77",
    "b0d97961-1ad2-43b2-8a14-a19f123e2833 present "
    "c1805083f3ba5ccbeaeddc67fec796ed80405df26488275175d878a181989cc3 "
    "1a9bc355a1726d4762146b9cd5295ddc351e1774e49d72068cedbfd67edba237",
    "b2a7a554-9504-4596-a9e8-b7e037245f2e present "
    "4e15a991d97279ad1394c8946acd464ff34982e58f9155b479ff428c0e57b038 "
    "ce268a7443336a2c51774c5b7986ec6001220c88d491e16957532bc3a25ac39c",
    "b2c1154b-ea50-48a5-a178-91f750dd452d present "
    "28416e5c3d4dddc79fe232917da62f42b16a7e6f65a167ec1a05d632fa749799 "
    "8f1bc004fc8df0aad8426bbb2d1d6d877ceab1178dbc3d23270cc4b0aa0bc922",
    "b31e77f6-21d3-48f2-a666-32c78778676a present "
    "a3b8e4a6f0d72c935bc3af1646da473fae491499f59b8909f0433e2baef22053 "
    "74a309449e9486ee25ea66f88274d907df5a4ad1a86b4fac1a63afa57d41f403",
    "b38ae976-5a58-4241-b314-c6c626ecf2dd present "
    "4520c7a332aeaa7b7831d687e4308786e64f63addc74aa632f42abb635f5af7a "
    "20875eed6673f4b7b0be7f12ce1994578ea9fa93df58ddb75eb45009549b1209",
    "b766a47b-31f5-4861-a420-1d157186e0e6 present "
    "ec46be67bf0d77ed293866f526561e751d4d2afed2b114fd7166eeb56984f511 "
    "ae86f273246d8874a137eec1e77e524c969bf0f08e8f17437e763ef62372f206",
    "b8b2f3ce-679c-4cdc-8c93-33796caca19e present "
    "b852478bedb87cb4a628d9e13417cb0b9ca553c267d6d52c184c858547694feb "
    "a94b03b9216533be7526869dc42b61b1ca00dfff699cd0d92f834bdef3509005",
    "ba58fb1b-9c4b-4499-9d67-8afc1705f99e present "
    "df6878413b512af5851916b44d8a7ceb23f4bbddb9ef4e5874024a81630b1d3d "
    "570a6fdb9469e8f4d0a3dd7e53c63d070a8a6915900c7316949f37a62322a221",
    "ba6bd701-6b0a-4430-99a0-d67bebbbfb72 present "
    "1332cf87ea7591c574a53f40d4fcfd7b46d26b998cd6fdc8ba251ce656a92aa4 "
    "2955ae63cbc7f0aa9d188cc1c2a22f5e5c3f224800a1d43c8bc1e26357a9b7a9",
    "be2f1ca4-81b4-4af2-9274-58fc1bd8e94e present "
    "0c0b6e34d6f9f5675f9fcd13ee1fc92139230c1098453aeccb2a37e28638b9ad "
    "32918efc1d994b280cf742eef71e24e3f318b3ba22eb46e9b592a9df61f5c544",
    "bff5416d-9790-45bd-9668-50ab26514042 present "
    "8c25a09bf3efed2284659d0e19c8e9e384b02239502c5defd29d8d769d5a0d9b "
    "68dcb054dca359d08a3a3d49a3709968e95bf47e70e0a2f14b08375559e04b37",
    "c0100000-0000-0000-0000-000000000001 present "
    "021fe20f12eff0c3f501b8050931d0a2d797a60e583bf99b94c839effe394dd3 "
    "e12d2bdd3eaf24f84a80e6ec15c72fb0f1c279329e421cdb0a68797f1631f6fb",
    "c0ff35fe-b938-4482-8c09-6193be200aaf present "
    "4ae2d19f948aa6ea067145d7141c8e174ec1cc90686ace7c9921064c671c7606 "
    "c63c126b0f5e76f3031f7d7e3fd7c460e73a7ffc6e9831a56f06dc85cdb7ae21",
    "c11ad829-832a-43af-a5bd-2296b90c621d present "
    "42fb48aa609d9c644540690ced49a81106794101228f74933d282e335aa3def4 "
    "c727440866f23a5f99717d4c6048e1fe73ea62fc09dc700de9b5a951f3de5621",
    "c1f97d86-e856-4bf4-b7cd-38820891a518 present "
    "1ee639250556a8d4c49c441ad48aa976eb37a8bbb768e0fce7634a815722394b "
    "97aa8a11fdb29554cc82bf6d34a24a70b0284020884cb7148c483133b46d00ec",
    "c2ddddd7-99e3-4373-97ec-faf0bef7f698 present "
    "8a12a40b49833358a4eadb7931fc19e27094224cfbc346b3710a05a127805335 "
    "d56fc356f19deb9b44903d0c08dcc5f12bb04ab1a9c94704253e1536161ea830",
    "c6ff6992-9d92-4ef8-8b0e-92b8bb30f9e7 present "
    "2fa3ce600af490b91e66ecee1acfb8caaa92e31297260c73545b28012768fa27 "
    "0aee7b1d23734ced5d780e72aa127f99820dc4f7a926092a8ddaeb5255564228",
    "c9a6f5c3-6673-4f18-952d-67a75fe8192c present "
    "29e4097ed02fa4b059ada61277a40cc8c61ba248f45d2bb9ac5a7ddb70395998 "
    "1b8d2b16ff7a028d14f44f9914c8ff3abc7b6d50e17a0bb0edbf6755ed28798e",
    "ca876232-0e15-4ad6-a5f3-7267d3a903fe present "
    "b9acaa3150e656d1ccbfda22ab350953af151c58044d5076de3f129265dd13d3 "
    "80ce3a775cca0189977fa9da0c2d118b4170de1a5af10f3bef6501ce78a1fae8",
    "d196685d-d754-4ac8-b2a5-d83c75015674 present "
    "e2e31d72b1290fd9fbe6cec697ca2ce12851fd09524eb707944189d6941e4013 "
    "68bef69ee71873718e89912be7e19380888c5b82689844f290d6994852f58ae4",
    "d4f82027-e0d0-4ba5-ba78-ec48555a3b89 present "
    "d30bf2d1abf555be82c98348140e610012632e9c881dbfdd9ecb52f1ac3b7995 "
    "e24ad1056183f584327726c730c300f0d524765c9644fd8c5d1c51148535cf3e",
    "d7364e91-8442-46e3-bc2c-5fbc302147b7 present "
    "8299de8a353f23a8491da2ffc5871674de44f51f04c9201bb4bb8e8be3176eca "
    "4f113d8edd45f35d052d89e06663e3a9199c57aab3b2fbb4d4a3046a233ff0cc",
    "d778fdaa-4d04-47b4-ae1b-b05defec5518 present "
    "ca8bc8474d9bd38670f8b6c329a839f774f163c154cd8047d5ed83ab8c9fc4a5 "
    "706f211969a925645654950c459b5a3eb548657bc079029c628b3f4578c66b3a",
    "d80c1331-4cc1-4445-bdf3-5acf709f49d2 present "
    "bace8b2f9ff9a00e241d7c1f97df9a85ba39e1f7a27794d6396e6b8d5bf4b6ad "
    "dd9daca08e2a84eeb820c819ffd97438dfe2546f3facc6efc1d5a846185d9bf7",
    "d8642116-5777-4ca5-b6e6-3994d3ff2e89 present "
    "2d6dc99ade8ad1777d533698b1db2a2ce76ebc45a8d1e65768136c99e3e35bf0 "
    "0fb97f281d99b264d10ac6dbde6e63d09f2ebb3658dfa17340c9fc656220e3af",
    "db8ee814-9e4d-4c81-85c0-276bb29f8e5f present "
    "96ac881b9d6aea32f7cfd05d4a1279d808d4f6e8e7732c921b40ba9c0534a053 "
    "7fc298b9dd76998fe5fc42addd71c940f87a7a847a68ce3e5ffe3c1744fbcd1b",
    "dc6791d9-efa2-4bdb-b9a3-5f759d6e9377 present "
    "78f32784e06a8b75c654663d3626ee9042dec04f7f52c07d632baa0d9bd0de75 "
    "d7c8b394f938505ed44acbc17b3a35409ea494c940f777e6af9c94cc47ca0171",
    "dc90b8d3-bf1a-43db-9a83-f75ff3747a69 failed NonDeterministic",
    "dd2f1fa9-e1d6-443b-9311-7b49080f87dd present "
    "889c1c2dc53ef8fca5e0d85941aff7cfe965f3d80ceb705f4cd3e52de1cf8aec "
    "52db602424bb738920c923cb4871a75124f1e77a78544ce831a09c117a5ad79e",
    "de5b79f2-6616-4df6-8868-2e2ba3e503c2 present "
    "d027ca67230443413cda2495f93fcae44c1e2c29cfa2bb486a68b93c5f635b24 "
    "ba20faebe6f3961ca7e4426db2300f73d80095af3c2125943f3b7cd6b7ce5026",
    "def46cc9-deab-4697-9bde-f739425aac9c present "
    "316338e42cafbbdef0221a852a62518f08e60b0a3182b203d69a4406a0cbbc3b "
    "13e931b9a405ad8c264dc0420bc938ef1c3008251a2052d03057fe25042fe552",
    "e0f881ae-145f-4fe1-acfa-b84dc0a1b37e present "
    "de00884b219528567b3266c93c84c805ff35243e583005ed9a3382fd060dcd16 "
    "80cdd3da0309c5c1de81b229c05790eb8326ce1f5938d1245b761847545fb661",
    "e352fe29-615f-4bb2-b476-bd12f235475e present "
    "de07bea26675b277b5bc6277938e1e9408117b59ef92f8ec5b0c8940d1c7da8e "
    "d96bd16c5603a274f25196eec285279d34a689d667e393f62bb2c95d588d5e80",
    "e42cd2ab-3ac9-4426-a908-5883a492a601 present "
    "7bc53b0baba9243f92c13745e331f609f0c3cf7a1ed53560a23628ede841c721 "
    "005b4dfade98bcb974cc4bfee111b84f75bf01b88c215bc1d0256ff7065d245e",
    "e695fedc-040e-45a0-8cbf-8f68a53cac60 present "
    "9f6e414683a952ea088fc594bbc18927561c355b3c6a74aba93c37f1f3b1c34b "
    "4bf5c99e0fab8d602f1520a5d1da3f11b382ba52be022bc6d3cd1c2fca4c6ea3",
    "e7932f1d-4d8d-46ec-bd51-587753b4367e present "
    "5418161b34d14a1651b6aff23dc2260d924aca489c5b4dd580c93f505cbea836 "
    "78b227df5c5c9d2b04e86bffd74e68f6611b9ba69556e28a0ef3468942069ac9",
    "e8c66d47-8fd8-4a4d-a588-53a2920d7187 present "
    "0f6845f232af0e47475747639e01357c79c0976dea8db36b2c5488f4e8fab627 "
    "b6b793f22318a1b16ff705ae394a24eab8447b33187640b450004572200d243c",
    "eaebb41c-f48d-42d8-8cea-62952cf7b8bb present "
    "df53d85f6c36240ed7e20d5521a58eb87b002f4d4d2aeb1d569c2785cf289b78 "
    "cabd85a440279258c8132bceea5541b5d24f138a0029df933496493681f62c9c",
    "ee3a89e6-f29d-47bd-99d9-3ef9fa2f4982 present "
    "7a8e6b7eb3d704a7e5dd2b5f11a2b9f212065e1b235bff13249b57f1a5b13200 "
    "9b7e9ce0ed1bb50df9a4acc9619d464ce54654598e6919aea6d83c6d7f844e3d",
    "ee9d068c-b62c-4f93-85ff-8e6561e3f4eb present "
    "2f120ae1654f73775611f5e642a5570a112a8e462779d6cbe57a0049402d95f2 "
    "819e790650e50cf00eb737bedec855256f20ab49d3de046d7a36721deca2f64d",
    "eedb6d97-e979-4c75-af59-b608c2437d2f present "
    "8f24521090105babf2646356aed9dd4e0e18818ee93432dff5f23ccbc78e452b "
    "538c937aa68efffead53d5267c50a87ec764fdd9a334d4f2b125da8ca1df5760",
    "f19ab7c5-aa5b-4552-9260-859ddb3b2a2b present "
    "caa680196bf64dfec046808d2de6e495b1dbd31d2062f43ef84ccb4d07b82e9f "
    "964e380e993359eff6f369d61c58b42e51b30ba159bae7f072a2e209928b36bc",
    "f51103ef-6007-4fa4-9ebc-af462cc6d8a3 present "
    "bbf100119fa73fb19667e3b65e91bdecbd3f5e1d8f8c948cbc5cbe53f9dfc082 "
    "1a6ed79c9af09fd939163b43169f0037aecba1ce161f6038a3f0bb8de93092a2",
    "f55c1044-8eab-443d-a8e3-3de191e3e24f present "
    "8d7cc49c7626c8ee05ac825dff7eeefe6ec259c743689b58452e5dfe3fe5b09d "
    "559b632c0027bba484bf3ec74a41cb8cd561b37d471bc707f860ee80f63c4762",
    "f7419fd9-8b7e-4c3b-a6d6-0cb3064b97bf present "
    "0d7825d4674300426302976d2ebe6bff374ff75e1fd63915cb999952d1d4a6a2 "
    "b02c5fbc517b51d53c30404cd9fc652527f41db757b8b1f4fa8b3fd9cc94ed8e",
    "f78cbec5-3aa3-470d-b1b9-78254c8d39b1 present "
    "6e306e7a9239c2555efd92a2e8e8ae1003c363fd6fc50e1952ce7546bb07d4ff "
    "e955c007194d3d33354bed117129a76d48f8edf3b5c1fdaeb1d3ff04e87a1dd6",
    "f84efdb1-9e97-4c0a-a334-ba161c400144 present "
    "cf1a485fd32c8487abe85ee10134dd703768b107e67181ce40b6f694a19c8d82 "
    "7823464d693abc7a7751a0f8ff7aca083fcefd6d737c76689d3ecb50fa5d6c56",
    "f8e4961f-4ef0-4681-a4ea-0a57ffeee565 present "
    "f1928836e3a54b520a7d6d5eb408b535a24852b0dce9c3e18007f00ead08fb31 "
    "5e2b2894e92a3cef8d2aba8a880ac822f79d580a279bbf6ea863f27e1b22fb3d",
    "f8e7eef7-b188-45f9-a629-a67025bd01b2 present "
    "f165b9295bd95c8d8dba435f1a5f86e8754a3921c6a3a07b20bdc9f6c6c81e66 "
    "f5a5906f5a8ec81f721bed91e7394275fa56d870dcb44c62119a42ebffd7f72e",
    "fa56cb13-8bff-42e3-a21c-d940aa268446 present "
    "df5c7e09d85f1f62a70df4a807ee1c5aa4e868bdac827f0f4b1ca0640624e007 "
    "8d8b0e0a89b3f7bf68d29af804bfa75e7b5eb96971210e66fe1ffc328d641a89",
    "fc1bf068-0143-4b0b-96b3-bba657d193a3 present "
    "63fe14f4712c69a1d4348c02f05ded820fb4890d23cac77f3d780eac0670fcd5 "
    "c1d47f2b6abee3fcd6036402fccb011e996a478c5b987c8eeb2b7b3c6fd98eac",
    "fc97575b-785a-4949-a70a-5372232ea094 present "
    "d808e815958d1f0ae32460fab38a1ec613b461e39f005d611416cdd59e3c0a2c "
    "a9454e68d2cad4bfc9b9e77a2ab5cff0dc1040ae1ae0b9c55832ecc49cac5f15",
    "fcc9ea71-5938-4282-8dfa-a66732a9f225 present "
    "f629785c0aae72e4032067a6853e41060adb01bb1b77fed2ff7992f9d8a9299f "
    "b08405de3d0f936ffc2efe8034eb809e7921e1fb74a25b9382457dd17d0fc435",
    "fd9fde40-4bf2-4b93-8871-9f7c94f29c49 present "
    "d3b67a8b1b8de764ffe8b2499b9ca11a4eb5e6eea98e5ef0e17f26ff79a11841 "
    "c0dbb523c24b63fab3600fc31f0187010252a22d27e035c2b78a35316fe959f9",
};

struct Collected {
    explicit Collected(Allocator& allocator) noexcept : text(allocator) {
    }

    StringBuilder<4096> text;
};

Result<void> AppendLine(void* user, TypeId type, const ClassDefaults* defaults,
                        const ClassDefaultsDiagnostic& diagnostic) noexcept {
    auto& out = *static_cast<Collected*>(user);
    if (defaults != nullptr) {
        char editor[ContentHash::HexBytes + 1] = "-";
        char cooked[ContentHash::HexBytes + 1];
#if ROCKS_WITH_EDITOR_DATA
        defaults->Fingerprint(ClassDefaultsConfiguration::Editor).ToHex(editor);
#endif
        defaults->Fingerprint(ClassDefaultsConfiguration::Cooked).ToHex(cooked);
        return out.text.TryAppendFormat("{} present {} {}\n", type, StringView(editor),
                                        StringView(cooked));
    }

    return out.text.TryAppendFormat(
        "{} {} {}\n", type,
        StringView(IsClassWithoutDefaults(diagnostic.reason) ? "without" : "failed"),
        StringView(ClassDefaultsReasonName(diagnostic.reason)));
}

// 실제 줄을 하나씩 실패 메시지로 남긴다(표를 새로 만들 때 그대로 옮긴다).
void ReportActualLines(StringView text) noexcept {
    constexpr usize MaxLineBytes = 256;
    char line[MaxLineBytes];
    usize length = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char c = text.Data()[index];
        if (c == '\n' || length + 1 == MaxLineBytes) {
            line[length] = 0;
            test::RecordFailure(line, __FILE__, __LINE__);
            length = 0;
            if (c == '\n') {
                continue;
            }
        }

        line[length++] = c;
    }
}

} // namespace

TEST(ClassDefaults_FingerprintGolden) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        ModuleRegistration registration(types, allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
        Collected collected(allocator);
        REQUIRE(ForEachClassDefaults(types, allocator, &AppendLine, &collected));
        // 표가 비었거나 다르면 실제 줄을 실패 메시지로 남긴다(표를 새로 만들 때 옮긴다).
        const bool filled = GoldenLines[0] != nullptr;
        StringBuilder<4096> expected(allocator);
        for (usize index = 0; filled && index < sizeof(GoldenLines) / sizeof(GoldenLines[0]);
             ++index) {
            const StringView line(GoldenLines[index]);
#if ROCKS_WITH_EDITOR_DATA
            REQUIRE(expected.TryAppend(line));
#else
            // `<TypeId> present <editor> <cooked>`의 editor 칸을 `-`로 바꾼다.
            constexpr StringView Present = " present ";
            const usize at = line.Find(Present, StringComparison::CaseSensitive);
            if (at == StringView::NotFound) {
                REQUIRE(expected.TryAppend(line));
            } else {
                const usize editorAt = at + Present.ByteCount();
                const usize cookedAt = editorAt + ContentHash::HexBytes;
                REQUIRE(cookedAt <= line.ByteCount());
                REQUIRE(expected.TryAppend(StringView(line.Data(), editorAt)));
                REQUIRE(expected.TryAppend("-"));
                REQUIRE(expected.TryAppend(
                    StringView(line.Data() + cookedAt, line.ByteCount() - cookedAt)));
            }
#endif
            REQUIRE(expected.TryAppend("\n"));
        }

        const bool same = filled && collected.text.View() == expected.View();
        CHECK(same);
        if (!same) {
            ReportActualLines(collected.text.View());
        }

        CHECK(registration.Unregister());
    }

    CHECK(types.Shutdown());
}

} // namespace class_defaults_golden_tests_file
