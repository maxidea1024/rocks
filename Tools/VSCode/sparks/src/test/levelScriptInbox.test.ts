import * as assert from "assert/strict";
import * as fs from "fs/promises";
import * as os from "os";
import * as path from "path";
import { afterEach, beforeEach, test } from "node:test";
import { LevelScriptInbox, LevelScriptRequest, RequestLifetimeMilliseconds } from "../levelScriptInbox";

let directory: string;
let inboxes: LevelScriptInbox[];
let clock: number;

const Game = path.resolve("Game");
const Other = path.resolve("Other");

interface Window {
    readonly inbox: LevelScriptInbox;
    readonly received: string[];
    readonly logged: string[];
    // 요청을 하나 받으면 끝난다.
    readonly arrival: Promise<void>;
}

beforeEach(async () => {
    directory = path.join(await fs.mkdtemp(path.join(os.tmpdir(), "sparks-inbox-")), "requests");
    inboxes = [];
    clock = 1_000_000;
});

afterEach(async () => {
    inboxes.forEach((inbox) => inbox.dispose());
    await fs.rm(path.dirname(directory), { recursive: true, force: true });
});

function open(folder: string | undefined): Window {
    const received: string[] = [];
    const logged: string[] = [];
    let arrive = (): void => {};
    const arrival = new Promise<void>((resolve) => (arrive = resolve));
    const receive = (request: LevelScriptRequest): void => {
        received.push(`${request.path}?${request.query}`);
        arrive();
    };
    const inbox = new LevelScriptInbox({ directory, folder: () => folder, receive, log: (message) => logged.push(message), now: () => clock });
    inboxes.push(inbox);
    return { inbox, received, logged, arrival };
}

function request(folder: string, query: string): LevelScriptRequest {
    return { folder, path: "/command", query };
}

test("a window that starts later takes the requests of its folder in order", async () => {
    const sender = open(undefined);
    for (const query of ["1", "2", "3"]) {
        await sender.inbox.post(request(Game, query));
        ++clock;
    }

    const other = open(Other);
    await other.inbox.start();
    assert.deepEqual(other.received, []);
    const game = open(Game);
    await game.inbox.start();
    assert.deepEqual(game.received, ["/command?1", "/command?2", "/command?3"]);
    assert.deepEqual(await fs.readdir(directory), []);
});

test("a window that is already open is told", async () => {
    const game = open(Game);
    await game.inbox.start();
    await open(undefined).inbox.post(request(Game, "1"));
    await game.arrival;
    assert.deepEqual(game.received, ["/command?1"]);
});

test("one window takes a request", async () => {
    await open(undefined).inbox.post(request(Game, "1"));
    const windows = [open(Game), open(Game), open(Game), open(Game)];
    await Promise.all(windows.map((window) => window.inbox.start()));
    assert.deepEqual(windows.flatMap((window) => window.received), ["/command?1"]);
    assert.deepEqual(windows.flatMap((window) => window.logged), []);
});

test("a withdrawn request is not taken", async () => {
    const withdraw = await open(undefined).inbox.post(request(Game, "1"));
    await withdraw();
    const game = open(Game);
    await game.inbox.start();
    assert.deepEqual(game.received, []);
});

test("an expired request is dropped with a reason", async () => {
    await open(undefined).inbox.post(request(Game, "1"));
    clock += RequestLifetimeMilliseconds;
    const other = open(Other);
    await other.inbox.start();
    assert.equal((await fs.readdir(directory)).length, 1);

    ++clock;
    await other.inbox.scan();
    assert.equal(other.logged.length, 1);
    assert.match(other.logged[0], /was dropped because no window of/);
    const game = open(Game);
    await game.inbox.start();
    assert.deepEqual(game.received, []);
    assert.deepEqual(await fs.readdir(directory), []);
});

test("damaged and abandoned files are removed", async () => {
    await fs.mkdir(directory, { recursive: true });
    await fs.writeFile(path.join(directory, "a.json"), "{");
    await fs.writeFile(path.join(directory, "b.json"), "null");
    await fs.writeFile(path.join(directory, "c.json"), JSON.stringify({ folder: Game, path: "/command", posted: clock }));
    await fs.writeFile(path.join(directory, "d.tmp"), "{");
    await fs.writeFile(path.join(directory, "e.claimed"), "{");
    clock = Date.now();
    const game = open(Game);
    await game.inbox.start();
    assert.deepEqual(game.received, []);
    assert.equal(game.logged.length, 3);
    assert.deepEqual((await fs.readdir(directory)).sort(), ["d.tmp", "e.claimed"]);

    clock += 2 * RequestLifetimeMilliseconds;
    await game.inbox.scan();
    assert.deepEqual(await fs.readdir(directory), []);
});

test("a closed window takes nothing", async () => {
    await open(undefined).inbox.post(request(Game, "1"));
    const game = open(Game);
    game.inbox.dispose();
    await game.inbox.start();
    await game.inbox.scan();
    assert.deepEqual(game.received, []);
});
