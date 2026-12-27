import * as assert from "assert/strict";
import fs = require("fs/promises");
import * as os from "os";
import * as path from "path";
import { after, before, test } from "node:test";
import { pathToFileURL } from "url";
import { isSamePath, isSparksSource, readTarget } from "../levelScriptTarget";

let root: string;

before(async () => {
    root = await fs.mkdtemp(path.join(os.tmpdir(), "sparks-target-"));
});

after(() => fs.rm(root, { recursive: true, force: true }));

function uri(...parts: string[]): string {
    return pathToFileURL(path.join(root, ...parts)).toString();
}

test("a file in the folder is a target", () => {
    const target = readTarget(uri("Game", "Levels", "Stage.spark"), uri("Game"));
    assert.equal(target.file, path.join(root, "Game", "Levels", "Stage.spark"));
    assert.equal(target.folder, path.join(root, "Game"));
    assert.deepEqual(target.servers, []);
});

test("values that are not files in the folder are refused", () => {
    const folder = uri("Game");
    assert.throws(() => readTarget(undefined, folder), /has no 'uri'/);
    assert.throws(() => readTarget(uri("Game", "A.spark"), 3), /has no 'folder'/);
    assert.throws(() => readTarget("https://example.com/A.spark", folder), /'uri' of the request is not a file URI/);
    assert.throws(() => readTarget(uri("Game", "A.spark"), "Game"), /'folder' of the request is not a file URI/);
    assert.throws(() => readTarget(uri("Game", "A.txt"), folder), /does not name a '.spark' file/);
    assert.throws(() => readTarget(uri("Other", "A.spark"), folder), /is not in its folder/);
    assert.throws(() => readTarget(uri("GameTwo", "A.spark"), folder), /is not in its folder/);
    assert.throws(() => readTarget(`${folder}/../Other/A.spark`, folder), /is not in its folder/);
    assert.throws(() => readTarget(`${folder}/%2e%2e/Other/A.spark`, folder), /is not in its folder/);
    assert.throws(() => readTarget(`${folder}/..%2FOther/A.spark`, folder), /not a file URI/);
    assert.throws(() => readTarget(`${folder}/A%00.spark`, folder), /not a file URI/);
});

test("a name that starts with two dots is inside the folder", () => {
    assert.equal(readTarget(uri("Game", "..Levels", "A.spark"), uri("Game")).file, path.join(root, "Game", "..Levels", "A.spark"));
});

test("network paths name their server and devices are refused", { skip: process.platform !== "win32" }, () => {
    const target = readTarget("file://server/share/Game/A.spark", "file://server/share/Game");
    assert.deepEqual(target.servers, ["server"]);
    assert.throws(() => readTarget("file://server/share/A.spark", uri("Game")), /is not in its folder/);
    assert.throws(() => readTarget("file://./pipe/A.spark", "file://./pipe"), /not a file URI/);
});

test("a file that cannot be looked at gives the reason", async (context) => {
    const folder = path.join(root, "Game");
    const target = { file: path.join(folder, "A.spark"), folder, servers: [] };
    let code = "EACCES";
    context.mock.method(fs, "stat", () => Promise.reject(Object.assign(new Error(code), { code })));
    await assert.rejects(isSparksSource(target), /EACCES/);
    code = "ENOTDIR";
    assert.ok(!(await isSparksSource(target)));
    // VS Code의 확장 프로세스가 설정에 없는 네트워크 서버에 내는 오류다. 보통의 node에는 없다.
    code = "ERR_UNC_HOST_NOT_ALLOWED";
    await assert.rejects(isSparksSource({ ...target, folder: "\\\\server\\share" }), /'server'.*'security.allowedUNCHosts'/);
});

test("Windows ignores the case of a path", { skip: process.platform !== "win32" }, () => {
    assert.ok(isSamePath("C:\\Work\\Game", "c:\\work\\game\\"));
    assert.ok(!isSamePath("C:\\Work\\Game", "C:\\Work"));
});

test("the file must be in a Sparks package of the folder", async () => {
    await fs.mkdir(path.join(root, "Real", "Content", "Levels"), { recursive: true });
    await fs.writeFile(path.join(root, "Real", "Content", "Levels", "Stage.spark"), "");
    const target = readTarget(uri("Real", "Content", "Levels", "Stage.spark"), uri("Real"));
    assert.ok(!(await isSparksSource(target)));

    // 폴더 밖의 패키지는 세지 않는다.
    await fs.writeFile(path.join(root, "SparksPackage.json5"), "{}");
    assert.ok(!(await isSparksSource(target)));

    await fs.writeFile(path.join(root, "Real", "Content", "SparksPackage.json5"), "{}");
    assert.ok(await isSparksSource(target));
    assert.ok(!(await isSparksSource({ ...target, file: path.join(root, "Real", "Content", "Missing.spark") })));
    assert.ok(!(await isSparksSource({ ...target, file: path.join(root, "Real", "Content", "Levels") })));
});
